using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Interop;

namespace Mkw100.Window
{
    // The page of a job under way: nobody may take a slow step for a window that hangs, and a real stop may not look like work.
    sealed partial class SelfTest
    {
        const string SlowStep = "This step takes long. MKW100 is still working on it.";

        void WorkingAlone()
        {
            Test("the clock of a job", delegate
            {
                Same("0:00 0:09 4:12 59:59 1:00:00 1:04:12 25:00:01 0:00", string.Join(" ", new double[] { 0, 9.99, 252, 3599.9, 3600, 3852, 90001, -5 }.Select(Texts.Running).Select(t => t.Replace("Running for ", "")).ToArray()), "times");
            });
            Test("a slow step is only called one when the job is there and says nothing new", delegate
            {
                double now = 0;
                bool alive = true;
                var work = new Work { Seconds = () => now, Alive = () => alive };
                work.SetSteps(new[] { new WorkStep("a", "A"), new WorkStep("b", "B") });
                work.Progress(0.1, "Translating the game", 400);
                now = 179;
                Must(!work.Slow, "too early");
                work.Progress(0.1, "Translating the game", 300);        // the job says the same again every few seconds
                work.Progress(0.05, null, 290);
                work.Begin("nobody knows this one");
                now = 180;
                Must(work.Slow, "the same said again is nothing new");
                alive = false;
                Must(!work.Slow, "the program is gone");
                alive = true;
                work.Stopping = true;
                Must(!work.Slow, "it is being stopped");
                work.Stopping = false;
                var news = new Dictionary<string, Action>
                {
                    { "a line", () => work.Log.Add("[1/2] x") }, { "a step", () => work.Begin("b") }, { "a text", () => work.Progress(null, "Preparing the build", null) }, { "the bar", () => work.Progress(0.2, null, null) }
                };
                foreach (var one in news)
                {
                    now += 500;
                    Must(work.Slow, "before " + one.Key);
                    one.Value();
                    Must(!work.Slow, one.Key + " is something new");
                }
                now += 179;
                Must(!work.Slow, "the time begins anew");
            });
            Test("the page says that a slow step goes on, and never of a program that is gone", delegate
            {
                Open("installed hang");
                GoTo("Versions");
                Press("Update Item Fever");
                int[] ids = Hanging();
                Shows("Running for 0:");
                ShowsNot(SlowStep);
                shell.Work.Seconds = () => 3852;
                shell.Refresh();
                Shows("Running for 1:04:12", SlowStep);
                shell.Work.Log.Add("something new");
                shell.Refresh();
                ShowsNot(SlowStep);
                Work work = shell.Work;
                work.Seconds = () => 9000;
                Must(work.Slow, "slow again");
                using (Process job = Process.GetProcessById(ids[0])) job.Kill();
                Wait(() => !work.Alive(), "the end of the program to be seen");
                Must(!work.Slow, "the program is gone");
                shell.Refresh();
                ShowsNot(SlowStep);
                Settle();
                Same(View.Trouble, shell.View, "page");
                Must(!ids.Any(IsRunning), "something was left behind");
            });
            Test("the bar moves only where somebody can see it", Bar);
            Test("the page is drawn the same every time", delegate
            {
                var files = new List<string>();
                foreach (string name in new[] { "one", "two" })
                {
                    shell = new Shell(new TestHost(), new Start());
                    Pictures.Working(shell);
                    shell.Pose(View.Working, Pictures.Made("fresh tools"));
                    Lay();
                    WorkBar bar = Ui.Find<WorkBar>(shell.Root, b => true);
                    Must(!bar.Moving && Math.Abs(bar.Filled - 0.62) < 0.001, "without a window it stands at its end: " + bar.Filled);
                    string file = Path.Combine(scratch, "working-" + name + ".png");
                    Pictures.Save(shell.Root, new Size(984, 521), 1, file);
                    files.Add(Convert.ToBase64String(File.ReadAllBytes(file)));
                    Pump.Until(() => false, 300);       // a clock or a stripe that runs would be elsewhere by now
                }
                Must(files[0] == files[1], "two pictures of the same moment are different");
            });
        }

        void Bar()
        {
            Func<bool> before = WorkBar.MayMove;
            bool may = true;
            WorkBar.MayMove = () => may;
            shell = new Shell(new TestHost(), new Start());
            Pictures.Working(shell);
            // The page counts as shown in this kind of window too (HWND_MESSAGE), and it is never on the screen.
            using (var place = new HwndSource(new HwndSourceParameters("bar", 984, 521) { WindowStyle = 0, ParentWindow = new IntPtr(-3) }))
            {
                try
                {
                    place.RootVisual = shell.Root;
                    shell.Pose(View.Working, Pictures.Made("installed"));
                    Lay();
                    WorkBar bar = Ui.Find<WorkBar>(shell.Root, b => true);
                    Action<string> runs = delegate(string when)
                    {
                        Must(bar.Moving, when + ": it must move");
                        double at = bar.Stripe;
                        Wait(() => Math.Abs(bar.Stripe - at) > 5, when + ": the stripe to run");
                    };
                    Action<string> stands = delegate(string when)
                    {
                        Must(!bar.Moving, when + ": it must stand still");
                        double at = bar.Stripe, filled = bar.Filled;
                        Pump.Until(() => false, 250);
                        Must(bar.Stripe == at && bar.Filled == filled, when + ": something still moves");
                        Must(Math.Abs(bar.Filled - bar.Value) < 0.001, when + ": it does not stand where it belongs: " + bar.Filled);
                    };
                    runs("on the page");
                    Must(Math.Abs(bar.Filled - 0.62) < 0.001, "the first value is there at once: " + bar.Filled);

                    // It glides to a new value, and a screen reader gets that at once.
                    shell.Work.Progress(0.9, null, null);
                    shell.Refresh();
                    Same(0.9, bar.Value, "the value");
                    Must(bar.Filled < 0.8, "it must glide, and not jump: " + bar.Filled);
                    double last = bar.Filled;
                    bool between = false, back = false;
                    Wait(delegate { double now = bar.Filled; between |= now > 0.63 && now < 0.89; back |= now < last; last = now; return Math.Abs(now - 0.9) < 0.0001; }, "the bar to arrive");
                    Must(between && !back, "it did not glide forwards");

                    // Another page, a window that is minimised, and Windows without moving things.
                    shell.ShowPage("Help");
                    Lay();
                    stands("on another page");
                    shell.ShowPage("Play");
                    Lay();
                    runs("back on the page");
                    shell.Minimised = true;
                    stands("minimised");
                    shell.Work.Progress(0.95, null, null);
                    shell.Refresh();
                    stands("minimised, with a new value");
                    shell.Minimised = false;
                    runs("opened again");
                    may = false;
                    Wait(() => !bar.Moving, "the switch of Windows to be seen while nothing else happens");
                    stands("without animation effects");
                    Same("Running for 4:12", Now.Split('\n').Single(line => line.StartsWith("Running for")).Trim(), "the clock stays");
                    shell.Work.Seconds = () => 253;
                    Wait(() => Now.Contains("Running for 4:13"), "the clock to go on without the job");
                    may = true;
                    Wait(() => bar.Moving, "the other way round");

                    // The next job begins at the start again, without running backwards.
                    shell.Work = new Work { Title = "Another job", Seconds = () => 1 };
                    shell.Refresh();
                    Must(bar.Value == 0 && Math.Abs(bar.Filled) < 0.001, "a new job: " + bar.Filled);
                    runs("at 0 %");
                }
                finally
                {
                    WorkBar.MayMove = before;
                    place.RootVisual = null;
                }
            }
        }
    }
}
