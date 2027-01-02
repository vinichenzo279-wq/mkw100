using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Threading;

namespace Mkw100.Window
{
    static class Program
    {
        const string OtherWay = "You can install and play without this window: start Install-MKW100.cmd in the MKW100 folder. No such folder yet? INSTALL.md on " + Places.Website + " says how to get it with PowerShell.";

        [STAThread]
        static int Main(string[] arguments)
        {
            string command = arguments.Length > 0 ? arguments[0] : "";
            if (command == "--pictures" || command == "--self-test" || command == "--start-test") return RunTests(arguments);
            MainWindow window = null;
            try
            {
                if (command == "--after" && arguments.Length > 1) WaitFor(arguments[1]);
                Start start = FindFolder();
                start.Report = command == "--report";
                using (SingleCopy single = SingleCopy.Take(WindowOf(start), delegate { if (window != null) window.BringToFront(); }, delegate { if (window != null) window.CopyReport(); }, start.Report))
                {
                    if (single == null) return 0;
                    Application application = NewApplication();
                    window = new MainWindow(start);
                    application.DispatcherUnhandledException += (sender, e) =>
                    {
                        e.Handled = true;
                        window.Shell.ShowCrash(e.Exception);
                    };
                    return application.Run(window);
                }
            }
            catch (Exception e)
            {
                // Without a page to show it on. This must not vanish either.
                MessageBox.Show("The MKW100 window had to close.\n\n" + OtherWay + "\n\n" + Report.Clean(e.GetType().Name + ": " + e.Message), "MKW100", MessageBoxButton.OK, MessageBoxImage.Warning);
                return 1;
            }
        }

        // The program alone and a folder's own window are different windows, also for the same folder.
        static string WindowOf(Start start) { return start.Repo == null || start.HandOver ? "alone" : start.Repo; }

        // The looks belong to the application, so that every page finds them.
        internal static Application NewApplication()
        {
            // Work that waits for something goes on on this thread, also before and without a running window.
            SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
            var application = new Application { ShutdownMode = ShutdownMode.OnMainWindowClose };
            application.Resources.MergedDictionaries.Add((ResourceDictionary)Ui.Load("Styles.xaml"));
            return application;
        }

        internal static Start FindFolder()
        {
            string program = Assembly.GetExecutingAssembly().Location;
            string jobs = Environment.GetEnvironmentVariable("MKW100_WINDOW_JOBS");
            var start = new Start { ProgramFile = program };
            // With a limit: the folder of last time may be on a network drive that doesn't answer.
            Task.Run(delegate
            {
                string folder = Places.Find(Path.GetDirectoryName(program)) ?? Places.Remembered();
                bool window = folder != null && Places.HasWindow(folder);
                lock (start)
                {
                    start.Found = folder;
                    if (window || !string.IsNullOrEmpty(jobs)) start.Repo = folder;
                    bool own = folder != null && program.StartsWith(Path.Combine(folder, "build-window") + "\\", StringComparison.OrdinalIgnoreCase);
                    start.HandOver = window && !own && string.IsNullOrEmpty(jobs);
                    if (window) start.JobScript = Places.JobScript(folder);
                }
            }).Wait(5000);
            lock (start)
            {
                if (!string.IsNullOrEmpty(jobs)) start.JobScript = Path.GetFullPath(jobs);
                return start;
            }
        }

        // The window before this one, after an update: it still has the name that only one window may have.
        static void WaitFor(string number)
        {
            int id;
            if (!int.TryParse(number, NumberStyles.None, CultureInfo.InvariantCulture, out id)) return;
            try { using (Process before = Process.GetProcessById(id)) before.WaitForExit(15000); }
            catch (ArgumentException) { }               // it is gone already
            catch (InvalidOperationException) { }
        }

        static int RunTests(string[] arguments)
        {
            TextWriter output = Output();
            Places.Desktop = () => "";          // no test may ever write to the desktop of the PC it runs on
            try
            {
                // With a folder: the story of SelfTest.Story.cs, which scripts\mkw100\test-window.ps1 prepares.
                if (arguments[0] == "--self-test" && arguments.Length == 3 && arguments[1] == "--part")
                {
                    int[] part = Array.ConvertAll(arguments[2].Split('/'), number => int.Parse(number, CultureInfo.InvariantCulture));
                    return new SelfTest(output, part[0], part[1]).Run();
                }
                if (arguments[0] == "--self-test") return arguments.Length == 1 ? new SelfTest(output).Run() : new SelfTest(output).RunStory(Path.GetFullPath(arguments[1]), arguments.Length > 2);
                if (arguments[0] == "--start-test") return StartTest(output, arguments.Length > 1 ? int.Parse(arguments[1], CultureInfo.InvariantCulture) : 0);
                double scale = 1;
                int at = Array.IndexOf(arguments, "--scale");
                if (at > 0 && at + 1 < arguments.Length) double.TryParse(arguments[at + 1], NumberStyles.Float, CultureInfo.InvariantCulture, out scale);
                if (arguments.Length < 2 || arguments[1].StartsWith("--", StringComparison.Ordinal) || scale < 0.5 || scale > 4)
                {
                    output.WriteLine("Use: MKW100.exe --pictures <folder> [--scale 1.5]");
                    return 1;
                }
                return Pictures.Draw(Path.GetFullPath(arguments[1]), scale, output);
            }
            catch (Exception e)
            {
                output.WriteLine("FAILED: " + e);
                return 1;
            }
            finally { output.Flush(); }
        }

        // Everything a start does until its window would open, in words: a test can't open one on a PC that somebody uses.
        // seconds: how long to wait for a second start that calls this window to the front.
        static int StartTest(TextWriter output, int seconds)
        {
            Start start = FindFolder();
            using (var called = new ManualResetEvent(false))
            using (SingleCopy single = SingleCopy.Take(WindowOf(start), delegate { called.Set(); }))
            {
                if (single == null) { output.WriteLine("a window is open already"); return 0; }
                output.WriteLine("opens a window for " + (start.Repo ?? start.Found ?? "no folder"));
                if (seconds > 0) output.WriteLine(called.WaitOne(seconds * 1000) ? "called to the front" : "not called");
                return 0;
            }
        }

        // A window program has no output of its own: what the caller gave it, or the console it was started from.
        static TextWriter Output()
        {
            const int StandardOutput = -11;
            IntPtr given = GetStdHandle(StandardOutput);
            if (given == IntPtr.Zero || given == new IntPtr(-1)) AttachConsole(-1);
            return new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
        }

        [DllImport("kernel32.dll")]
        static extern IntPtr GetStdHandle(int which);

        [DllImport("kernel32.dll")]
        static extern bool AttachConsole(int process);
    }
}
