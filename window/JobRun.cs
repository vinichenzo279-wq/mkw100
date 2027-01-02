using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Threading.Tasks;

namespace Mkw100.Window
{
    // One run of the job script. Its lines arrive on background threads and are handed over in bundles, so that a job that
    // prints fast can't keep the window from answering. Everything public is for the window's thread.
    sealed class JobRun
    {
        const string Mark = "@mkw ";
        const int Bundle = 500;
        readonly Action<Action> post;
        readonly object gate = new object();
        readonly Queue<string> waiting = new Queue<string>();
        readonly TaskCompletionSource<JobResult> result = new TaskCompletionSource<JobResult>();
        readonly string optionsFile;
        readonly ChildProcess child;
        readonly Work work;
        bool posted, processEnded, cancelled, timedOut, decided;
        int code;
        string problem, note = "";
        Failure failure;
        Dictionary<string, object> state;

        public Action Changed = delegate { };
        public Task<JobResult> Result { get { return result.Task; } }
        public bool Ended { get { return result.Task.IsCompleted; } }
        public bool Running { get { return child.Running; } }

        // The options file must be there already; it is deleted at the end.
        public JobRun(string script, string job, string optionsFile, Work work, Action<Action> post)
        {
            this.post = post;
            this.work = work;
            this.optionsFile = optionsFile;
            var arguments = new List<string> { "-Job", job };
            if (optionsFile != null) { arguments.Add("-Options"); arguments.Add(optionsFile); }
            child = PowerShellScript.Job(script, arguments, OnLine, OnEnd);
        }

        public static string WriteOptions(object options)
        {
            if (options == null) return null;
            string file = Path.Combine(Path.GetTempPath(), "mkw100-" + Guid.NewGuid().ToString("N") + ".json");
            File.WriteAllText(file, Json.Write(options), new UTF8Encoding(false));
            return file;
        }

        public void Start() { child.Start(); }

        // Ends the script and everything it started. The result comes when they are really gone.
        public void Cancel()
        {
            if (Ended || cancelled) return;
            cancelled = true;
            if (work != null) work.Stopping = true;
            Task.Run((Action)child.Kill);
            Changed();
        }

        public void TimeOut() { if (!Ended && !cancelled) { timedOut = true; Cancel(); } }

        void OnLine(string line)
        {
            lock (gate)
            {
                if (processEnded) return;
                waiting.Enqueue(line);
                Post();
            }
        }

        void OnEnd(int exitCode, string trouble)
        {
            lock (gate) { code = exitCode; problem = trouble; processEnded = true; Post(); }
            if (optionsFile == null) return;
            try { File.Delete(optionsFile); } catch (Exception e) { if (!Places.IsDiskTrouble(e)) throw; }
        }

        // Only under the lock.
        void Post()
        {
            if (posted) return;
            posted = true;
            post(Drain);
        }

        void Drain()
        {
            var lines = new List<string>();
            bool last;
            lock (gate)
            {
                while (waiting.Count > 0 && lines.Count < Bundle) lines.Add(waiting.Dequeue());
                posted = false;
                last = processEnded && waiting.Count == 0;
                if (waiting.Count > 0) Post();
            }
            foreach (string line in lines) Handle(line);
            if (last && !Ended) Finish();
            else if (lines.Count > 0) Changed();
        }

        void Handle(string line)
        {
            var one = line.StartsWith(Mark, StringComparison.Ordinal) ? Json.Read(line.Substring(Mark.Length)) : null;
            if (one == null) { if (work != null) work.Log.Add(line); return; }   // also an event that can't be read
            if (cancelled || decided) return;                                     // whatever comes after the end doesn't count
            switch (Json.Text(one, "event"))
            {
                case "state": state = one; break;
                case "failed": failure = Failure.From(one); decided = true; break;
                case "done": decided = true; note = Json.Text(one, "note") ?? ""; if (work != null) work.Progress(1, Json.Text(one, "text"), null); break;
                default: if (work != null) work.Apply(one); break;
            }
        }

        void Finish()
        {
            var end = new JobResult { Cancelled = cancelled && !timedOut, State = state, Note = note };
            if (timedOut) end.Failure = new Failure { Id = "timeout", Title = "Windows did not answer in time.", Hint = "Try again. If it happens again, start your PC anew.", Action = "retry" };
            else if (!cancelled) end.Failure = failure ?? WithoutReason();
            end.Ok = !cancelled && end.Failure == null;
            result.TrySetResult(end);
            Changed();
        }

        Failure WithoutReason()
        {
            if (problem != null) return new Failure { Id = "not-started", Title = "Windows did not start a part of MKW100.", Hint = "Windows says: " + problem, Action = "retry" };
            if (code == 0) return null;
            if (code == 2) return new Failure { Id = "called-wrongly", Title = "This window and the MKW100 folder do not fit together.", Hint = "Close this window and start MKW100.cmd in the MKW100 folder.", Action = "none" };
            return new Failure { Id = "no-reason", Title = "The work stopped and did not say why.", Hint = "Try again. If it happens again, press Copy report.", Action = "retry" };
        }
    }
}
