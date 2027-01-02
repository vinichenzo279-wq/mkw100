using System;
using System.Collections.Generic;
using System.Diagnostics;

namespace Mkw100.Window
{
    sealed class WorkStep
    {
        public string Id, Title;
        public WorkStep(string id, string title) { Id = id; Title = title; }
    }

    // Why a job stopped, in the player's words, and what helps (the "action" of the contract).
    sealed class Failure
    {
        public string Id, Title, Hint, Action;
        public bool GameOk = true;

        public static Failure From(Dictionary<string, object> from)
        {
            return new Failure
            {
                Id = Json.Text(from, "id") ?? "unknown", Title = Json.Text(from, "title") ?? "The work stopped.",
                Hint = Json.Text(from, "hint") ?? "", Action = Json.Text(from, "action") ?? "none", GameOk = Json.Flag(from, "game_ok", true)
            };
        }
    }

    sealed class JobResult
    {
        public bool Ok, Cancelled;
        public Failure Failure;
        public Dictionary<string, object> State;
        public string Note = "";        // what the player has to know beside that it worked
    }

    // What the working page shows: the steps, how far it is, and the text for "Show details".
    sealed class Work
    {
        const double Long = 180;        // seconds without anything new, after which the player is told that it goes on
        public string Title = "", Doing = "";   // "Installing MKW100 1.3", "installing"
        public readonly List<WorkStep> Steps = new List<WorkStep>();
        public int Step = -1;
        public double Fraction;
        public string Text;
        public double? SecondsLeft;
        public bool Stopping;
        public readonly Log Log = new Log();
        public Func<double> Seconds;                    // since it began. Tests and pictures put their own clock in place.
        public Func<bool> Alive = () => false;          // whether the program that does the work is really still there
        double heard;

        public Work()
        {
            Stopwatch clock = Stopwatch.StartNew();
            Seconds = () => clock.Elapsed.TotalSeconds;
            Log.Added = Heard;
        }

        // Something new has come. What the job only says again, every few seconds, is nothing new.
        public void Heard() { heard = Seconds(); }

        // True only when nothing has gone wrong as far as anybody can tell: of a program that is gone nobody may say that it works.
        public bool Slow { get { return !Stopping && Seconds() - heard >= Long && Alive(); } }

        public void SetSteps(IEnumerable<WorkStep> steps) { Steps.Clear(); Steps.AddRange(steps); Step = -1; Heard(); }

        public void Begin(string id)
        {
            int at = Steps.FindIndex(s => s.Id == id);
            if (at > Step) { Step = at; Heard(); }
        }

        // The bar never goes back.
        public void Progress(double? fraction, string text, double? secondsLeft)
        {
            double before = Fraction;
            if (fraction.HasValue) Fraction = Math.Max(Fraction, Math.Min(1, Math.Max(0, fraction.Value)));
            if (Fraction > before || (text != null && text != Text)) Heard();
            if (text != null) Text = text;
            SecondsLeft = secondsLeft;
        }

        public void Apply(Dictionary<string, object> one)
        {
            switch (Json.Text(one, "event"))
            {
                case "steps":
                    var steps = new List<WorkStep>();
                    foreach (var part in Json.Parts(one, "steps"))
                        if (Json.Text(part, "id") != null && Json.Text(part, "title") != null) steps.Add(new WorkStep(Json.Text(part, "id"), Json.Text(part, "title")));
                    SetSteps(steps);
                    break;
                case "step": Begin(Json.Text(one, "id")); break;
                case "progress": Progress(Json.Number(one, "fraction"), Json.Text(one, "text"), Json.Number(one, "seconds_left")); break;
            }
        }
    }

    // The last lines of a job's text. A build prints a lot, and only the end matters.
    sealed class Log
    {
        const int Most = 3000;
        readonly Queue<string> lines = new Queue<string>();
        public int Written { get; private set; }
        public Action Added = delegate { };

        public void Add(string line)
        {
            Added();
            lines.Enqueue(line.Length > 2000 ? line.Substring(0, 2000) + "..." : line);
            if (lines.Count > Most) lines.Dequeue();
            Written++;
        }

        public string Last(int count)
        {
            var all = new List<string>(lines);
            return string.Join("\r\n", all.GetRange(Math.Max(0, all.Count - count), Math.Min(count, all.Count)));
        }

        public string All { get { return Last(Most); } }
    }
}
