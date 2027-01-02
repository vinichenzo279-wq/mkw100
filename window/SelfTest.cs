using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Automation.Provider;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // --self-test [--part 2/3]: the real pages and sequences against window-fake-jobs.ps1, without a window. Buttons are pressed the
    // way a screen reader does it, so a button that is off or hidden can't be pressed here either. The parts can run side by side.
    sealed partial class SelfTest
    {
        sealed class Failed : Exception { public Failed(string message) : base(message) { } }

        // Instead of Windows: what would have been opened, started and copied.
        sealed class TestHost : IHost
        {
            public readonly Queue<string> Folders = new Queue<string>(), Games = new Queue<string>();
            public readonly List<string> Asked = new List<string>(), Opened = new List<string>(), Started = new List<string>();
            public string Copied, SaveAs;
            public bool Closed, ClipboardInUse;

            public string PickFolder(string title, string start) { Asked.Add(title); return Folders.Count == 0 ? null : Folders.Dequeue(); }
            public string PickGame(string title) { Asked.Add(title); return Games.Count == 0 ? null : Games.Dequeue(); }
            public string PickFileToSave(string name) { return SaveAs; }
            public Task Copy(string text)
            {
                var done = new TaskCompletionSource<bool>();
                if (ClipboardInUse) done.SetException(new COMException("in use")); else { Copied = text; done.SetResult(true); }
                return done.Task;
            }
            public void OpenFolder(string folder) { if (!Directory.Exists(folder)) throw new DirectoryNotFoundException(); lock (Opened) Opened.Add(folder); }
            public void OpenWebsite(string address) { lock (Opened) Opened.Add(address); }
            public void StartProgram(string file, string arguments, string folder) { lock (Started) Started.Add(file + "|" + arguments + "|" + folder); }
            public void Close() { Closed = true; }
        }

        const int Long = 90000;      // for slow and busy PCs; nothing takes this long when all is well
        static readonly string Accents = "H\u00F6he, \u0141\u00F3d\u017A, \u65E5\u672C";
        readonly TextWriter output;
        readonly Stopwatch clock = Stopwatch.StartNew();
        string scratch, fake, repo;
        readonly int part, parts;
        int passed, failed, windows, seen;
        TestHost host;
        Shell shell;

        public SelfTest(TextWriter output, int part = 1, int parts = 1) { this.output = output; this.part = part; this.parts = parts; }

        public int Run()
        {
            Program.NewApplication();
            repo = Places.Find(Path.GetDirectoryName(typeof(SelfTest).Assembly.Location));
            fake = Environment.GetEnvironmentVariable("MKW100_WINDOW_JOBS");
            if (string.IsNullOrEmpty(fake)) fake = Path.Combine(repo ?? "", @"scripts\mkw100\window-fake-jobs.ps1");
            if (!File.Exists(fake)) { output.WriteLine("FAILED: the made-up job script is missing: " + fake); return 1; }
            scratch = Path.Combine(Path.GetTempPath(), "mkw100-window-test-" + Guid.NewGuid().ToString("N").Substring(0, 8));
            Directory.CreateDirectory(scratch);
            Places.SettingsFile = Path.Combine(scratch, @"settings\window.json");
            Environment.SetEnvironmentVariable("MKW100_FAKE_DELAY", "0");
            NewDesktop("0");
            try { Parts(); Sequences(); FoldersAlone(); WorkingAlone(); ShortcutAlone(); }
            finally { Download.Remove(scratch); }
            return Summary();
        }

        int Summary()
        {
            output.WriteLine((failed == 0 ? "ALL GOOD: " : "FAILED: " + failed + " of ") + (passed + failed) + " tests, " + clock.Elapsed.TotalSeconds.ToString("0") + " s");
            return failed == 0 ? 0 : 1;
        }

        void Test(string name, Action body)
        {
            if (++seen % parts != part % parts) return;
            string problem = null;
            var watch = Stopwatch.StartNew();
            try { body(); }
            catch (Failed e) { problem = e.Message; }
            catch (Exception e) { problem = e.ToString(); }
            if (problem == null) { passed++; output.WriteLine("ok      " + name + "  (" + watch.Elapsed.TotalSeconds.ToString("0.0") + " s)"); }
            else { failed++; output.WriteLine("FAILED  " + name + "\n        " + problem); }
        }

        // It goes on where the test before it ended, so the two are always in the same part.
        void Then(string name, Action body) { --seen; Test(name, body); }

        static void Must(bool good, string what) { if (!good) throw new Failed(what); }

        static void Same(object wanted, object found, string what)
        {
            if (!Equals(wanted, found)) throw new Failed(what + ": wanted \"" + wanted + "\", found \"" + found + "\"");
        }

        static void Wait(Func<bool> done, string what) { if (!Pump.Until(done, Long)) throw new Failed("waited in vain for: " + what); }

        // The page is laid out as in a window: without that "off" does not reach the buttons inside a part that is off.
        void Lay()
        {
            var size = new Size(984, 521);
            if (shell.Root.ActualWidth == 0) { shell.Root.Measure(size); shell.Root.Arrange(new Rect(size)); }
            shell.Root.UpdateLayout();
        }

        // ---- the window

        void Open(string words, string folder = null)
        {
            Environment.SetEnvironmentVariable("MKW100_FAKE", words);
            Environment.SetEnvironmentVariable("MKW100_FAKE_STATE", Path.Combine(Directory.CreateDirectory(Path.Combine(scratch, "w" + ++windows)).FullName, "memory.json"));
            host = new TestHost();
            shell = new Shell(host, new Start { Repo = folder ?? repo ?? scratch, JobScript = folder == null ? fake : Places.JobScript(folder) }) { PlayPause = 200 };
            shell.Go("main", shell.Begin);
            Settle();
        }

        void Words(string words) { Environment.SetEnvironmentVariable("MKW100_FAKE", words); }

        void Settle() { Wait(() => !shell.IsBusy("main") && !shell.IsBusy("news") && !shell.IsBusy("open"), "the window to be done, it shows:\n" + Ui.Words(shell.Root)); }

        string Now { get { Lay(); return Ui.Words(shell.Root); } }

        void Shows(params string[] texts) { foreach (string text in texts) Must(Now.Contains(text), "\"" + text + "\" is not on the page:\n" + Now); }
        void ShowsNot(params string[] texts) { foreach (string text in texts) Must(!Now.Contains(text), "\"" + text + "\" must not be on the page:\n" + Now); }

        Button Find(string name)
        {
            Lay();
            Button found = Ui.Find<Button>(shell.Root, b => AutomationProperties.GetName(b) == name) ?? Ui.Find<Button>(shell.Root, b => (b.Content as string) == name);
            Must(found != null, "there is no button \"" + name + "\" on the page:\n" + Now);
            return found;
        }

        void Press(string name)
        {
            Button button = Find(name);
            Must(button.IsEnabled, "the button \"" + name + "\" is off");
            ((IInvokeProvider)new ButtonAutomationPeer(button)).Invoke();
            Pump.Once();
            Lay();
        }

        void Tile(string id)
        {
            ToggleButton tile = Ui.Find<ToggleButton>(shell.Root, t => (string)t.Tag == id);
            Must(tile != null, "there is no tile " + id);
            ((IToggleProvider)new ToggleButtonAutomationPeer(tile)).Toggle();
            Settle();
        }

        bool IsOn(string id) { return Ui.Find<ToggleButton>(shell.Root, t => (string)t.Tag == id).IsChecked == true; }

        void GoTo(string page)
        {
            RadioButton tab = Ui.Find<RadioButton>(shell.Root, r => r.Name == page);
            Must(tab.IsEnabled, "the page " + page + " is off");
            ((ISelectionItemProvider)new RadioButtonAutomationPeer(tab)).Select();
            Pump.Once();
            Lay();
            Same(page, shell.PageName, "page");
        }

        // ---- the parts

        void Parts()
        {
            Test("arguments reach a program unchanged", delegate
            {
                var all = new[] { "plain", "", "two words", @"C:\My Games\", @"C:\x\\", "say \"hi\"", "a\\\"b", "\\\\server\\share\\", "it's", "a [1] `b`", "100%", Accents, "tab\there", "-x", "&|<>^" };
                int count;
                IntPtr list = CommandLineToArgvW("x.exe " + ChildProcess.Join(all), out count);
                var found = new List<string>();
                for (int i = 1; i < count; i++) found.Add(Marshal.PtrToStringUni(Marshal.ReadIntPtr(list, i * IntPtr.Size)));
                Same(string.Join("\n", all), string.Join("\n", found.ToArray()), "arguments");
            });
            Test("output is cut into lines", delegate
            {
                var found = new List<string>();
                ChildProcess.ReadLines(new StringReader("\uFEFFone\r\ntwo\rthree\n\nfour"), found.Add);
                Same("one|two|three||four", string.Join("|", found.ToArray()), "lines");
            });
            Test("odd values in an event do no harm", delegate
            {
                Must(Json.Read("{\"a\":") == null && Json.Read("[1]") == null && Json.Read("") == null, "broken text must be nothing");
                var read = Json.Read("{\"one\":{\"id\":\"x\"},\"list\":[1,null,{\"id\":\"y\"}],\"n\":\"0.5\",\"bad\":\"NaN\",\"t\":true}");
                Same(1, Json.Parts(read, "one").Count, "a single entry counts as a list");
                Same(1, Json.Parts(read, "list").Count, "parts");
                Same(0.5, Json.Number(read, "n"), "number");
                Same(null, Json.Number(read, "bad"), "not a number");
                Same(1, Json.Count(read, "t"), "true is one");
                AppState empty = AppState.From(Json.Read("{}"));
                Must(empty.Main == null && !empty.GitOk && empty.CpuOk && empty.DiskOk, "an empty state");
                var work = new Work();
                work.Progress(0.5, "a", 10);
                work.Progress(0.2, "b", null);
                work.Progress(-3, null, null);
                Same(0.5, work.Fraction, "the bar goes back");
                work.Progress(70, null, null);
                Same(1.0, work.Fraction, "the bar leaves its end");
            });
            Test("numbers and times read like a person's", delegate
            {
                Same("1.2.1", Texts.Version("1.2.1+2027-01-01-078ea87"), "version");
                Same("4.6 GB 84 GB", Texts.Gigabytes(4.69) + " " + Texts.Gigabytes(84.9), "gigabytes");
                Same("Less than a minute left.|About 1 minute left.|About 4 minutes left.|About 1 hour 30 minutes left.", string.Join("|", new double?[] { 20, 55, 240, 5400 }.Select(Texts.TimeLeft).ToArray()), "times");
                Same("Git, .NET and Python", Texts.List(new[] { "Git", ".NET", "Python" }), "list");
                Same("10,240", Texts.Racers("10240"), "racers");
                var noon = new DateTime(2027, 1, 1, 12, 0, 0);
                Same(" today at 09:05| yesterday at 23:59| on 30 December|", string.Join("|", new DateTime?[] { new DateTime(2027, 1, 1, 9, 5, 0), new DateTime(2026, 12, 31, 23, 59, 0), new DateTime(2026, 12, 30, 14, 0, 0), null }.Select(at => Texts.When(at, noon)).ToArray()), "when");
            });
            Test("a folder for MKW100 is checked", delegate
            {
                string place = Path.Combine(scratch, "places"), full = Path.Combine(place, "full"), ours = Path.Combine(place, "ours"), rest = Path.Combine(place, "rest");
                foreach (string one in new[] { full, ours, Path.Combine(rest, ".git"), Path.Combine(place, "empty"), Path.Combine(place, "OneDrive") }) Directory.CreateDirectory(one);
                File.WriteAllText(Path.Combine(full, "photo.jpg"), "x");
                File.WriteAllText(Path.Combine(ours, "Install-MKW100.ps1"), "");
                File.WriteAllText(Path.Combine(ours, "Build-MKW100.ps1"), "");
                File.WriteAllText(Path.Combine(rest, @".git\config"), "url = " + Places.Repository + "\n");
                Target target = Places.CheckTarget(full);
                Must(target.Problem != null && target.Suggestion == Path.Combine(full, "MKW100"), "a folder with foreign files must be refused");
                Must(Places.CheckTarget(Path.Combine(full, "photo.jpg")).Problem != null, "a file must be refused");
                Must(Places.CheckTarget("").Problem != null && Places.CheckTarget("games").Problem != null && Places.CheckTarget("C:\\").Problem != null && Places.CheckTarget("C:\\a|b").Problem != null, "no real folder must be refused");
                Must(Places.CheckTarget(Path.Combine(place, "new") + "\\").Problem == null && Places.CheckTarget(Path.Combine(place, "empty")).Problem == null, "a new and an empty folder are good");
                Must(Places.CheckTarget(ours).Existing, "an MKW100 folder is known");
                Must(Places.CheckTarget(rest).Unfinished, "the rest of a download is known");
                Same(full + "-2|" + ours + "-2|" + Path.Combine(place, "empty"), Places.FreeFolder(full) + "|" + Places.FreeFolder(ours) + "|" + Places.FreeFolder(Path.Combine(place, "empty")), "a free name");
                Must(Places.CheckTarget(Path.Combine(place, @"OneDrive\MKW100")).Warnings.Any(w => w.Contains("OneDrive")), "OneDrive needs a warning");
                Must(Places.CheckTarget(@"\\no-such-pc\share\MKW100").Problem != null, "a network folder that is not there");
            });
            Then("window.json may be missing, broken or out of date", delegate
            {
                string ours = Path.Combine(scratch, @"places\ours");
                Same(null, Places.Remembered(), "missing");
                Places.Remember(ours);
                Same(ours, Places.Remembered(), "remembered");
                File.WriteAllText(Places.SettingsFile, "{\"folder\":");
                Same(null, Places.Remembered(), "broken");
                Places.Remember(ours);
                Same(ours, Places.Remembered(), "written again");
                using (File.Open(Places.SettingsFile, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) { Same(null, Places.Remembered(), "in use"); Places.Remember(ours); }
                File.WriteAllText(Places.SettingsFile, Json.Write(new { folder = Path.Combine(scratch, "gone") }));
                Same(null, Places.Remembered(), "folder gone");
            });
            Test("the report has no user name, mail or server address", delegate
            {
                string own = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), name = Path.GetFileName(own);
                string cleaned = Report.Clean(own + @"\x " + own.Replace('\\', '/') + "/y C:\\Users\\Jane Doe\\z /c/Users/jane/q joe" + "@" + "mail.example 10.1.2.3:7200 version 1.2.1");
                Must(!cleaned.Contains("Users\\" + name) && !cleaned.Contains("Users/" + name) && !cleaned.Contains("Jane") && !cleaned.Contains("jane") && !cleaned.Contains("joe") && !cleaned.Contains("10.1.2.3"), cleaned);
                Must(cleaned.Contains("1.2.1"), "the version must stay");
                var log = new Log();
                for (int i = 0; i < 5000; i++) log.Add(new string('x', 3000));
                Must(Report.Build(new string('y', 200000), "1.3", "what", log).Length <= 60 * 1024, "the report is too long");
            });
            Test("the folder question of Windows can be made", delegate { Marshal.FinalReleaseComObject(FolderPicker.Create("Choose a folder", scratch)); });
            Test("the window can be made, for the folder that the program is in", delegate
            {
                Start start = Program.FindFolder();
                Must(repo == null || (start.Repo == repo && !start.HandOver), "the program belongs to another folder: " + start.Repo);
                var window = new MainWindow(start);     // it is never shown
                Must(window.Title == "MKW100" && window.MinWidth == 860 && window.MinHeight == 520 && window.Shell.MayClose(), "the window");
            });
            Test("a second window only calls the first one", delegate
            {
                int called = 0;
                using (SingleCopy first = SingleCopy.Take(scratch + "\\", delegate { called++; }))
                {
                    Must(first != null, "the first one");
                    Must(SingleCopy.Take(scratch.ToUpperInvariant(), delegate { }) == null, "the second one must give up");
                    Wait(() => called == 1, "the first window to be called");
                    using (SingleCopy other = SingleCopy.Take(scratch + "2", delegate { })) Must(other != null, "another folder has its own window");
                }
                int shown = 0, reports = 0;
                using (SingleCopy again = SingleCopy.Take(scratch, delegate { shown++; }, delegate { reports++; }))
                {
                    Must(again != null, "after the first is closed");
                    Must(SingleCopy.Take(scratch, delegate { }, delegate { }, true) == null, "a start for a report must give up too");
                    Wait(() => reports == 1, "the first window to be asked for a report");
                    Must(shown == 0, "only the report was asked for");
                }
            });
            foreach (string name in new[] { "plain", "two words", "a [1] b", "a [z-a] b", "it's `here`", "a & b (c) %x% !", Accents })
                Test("scripts run from a folder called " + name, delegate
                {
                    // With a wrong neighbour: to PowerShell "a [1] b" also means "a 1 b".
                    if (name == "a [1] b") PutScript(Path.Combine(scratch, "a 1 b"), "Write-Output 'the wrong one'; exit 1");
                    string folder = Path.Combine(scratch, name);
                    PutScript(folder, File.ReadAllText(fake));
                    Open("", folder);
                    Same(View.SetUp, shell.View, "page");
                    Same(@"D:\Games\" + Accents + @"\RetroRewind6", shell.Choice.Folders["rr"].Folder, "letters");
                    host.Folders.Enqueue(@"D:\Wii [1] it's\" + Accents + "\\");
                    Words("no-wii");
                    shell.Go("main", shell.LoadState);
                    Settle();
                    Press("Choose the WiiCompiled folder");
                    Settle();
                    Same(@"D:\Wii [1] it's\" + Accents + "\\", shell.Choice.WiiCompiled, "the folder that was chosen");
                });
        }

        static void PutScript(string folder, string text)
        {
            Directory.CreateDirectory(Path.Combine(folder, @"scripts\mkw100"));
            File.WriteAllText(Places.JobScript(folder), text, new UTF8Encoding(false));
        }

        [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
        static extern IntPtr CommandLineToArgvW(string line, out int count);
    }
}
