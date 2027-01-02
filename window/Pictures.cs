using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Shapes;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // --pictures: every page and state as a PNG, without a window and with made-up contents. Nothing is started for it.
    static class Pictures
    {
        // The inside of a window of 1000 x 560, and of the smallest one, 860 x 520.
        static readonly Size Normal = new Size(984, 521), Smallest = new Size(844, 481);

        sealed class NoHost : IHost
        {
            public string PickFolder(string title, string start) { return null; }
            public string PickGame(string title) { return null; }
            public string PickFileToSave(string name) { return null; }
            public Task Copy(string text) { return Task.FromResult(true); }
            public void OpenFolder(string folder) { }
            public void OpenWebsite(string address) { }
            public void StartProgram(string file, string arguments, string folder) { }
            public void Close() { }
        }

        static string repo, target;
        static double scale;
        static TextWriter output;
        static int failed;

        public static int Draw(string folder, double size, TextWriter text)
        {
            target = folder;
            scale = size;
            output = text;
            Directory.CreateDirectory(folder);
            Program.NewApplication();
            repo = Places.Find(System.IO.Path.GetDirectoryName(typeof(Pictures).Assembly.Location));

            Picture("01-wait", s => s.Pose(View.Wait));
            Picture("02-set-up-tools-missing", s => s.Pose(View.SetUp, Made("fresh")));
            Picture("03-set-up-ready", s => s.Pose(View.SetUp, Made("fresh tools")));
            Picture("04-set-up-no-wiicompiled", s => s.Pose(View.SetUp, Made("fresh no-wii")));
            Picture("04-set-up-wiicompiled-not-complete", s => s.Pose(View.SetUp, Made("fresh half-wii")));
            Picture("05-set-up-wrong-disc-full-disk", s => s.Pose(View.SetUp, Made("fresh tools wrong-disc full-disk smart")));
            Picture("05-set-up-wrong-disc-smallest", s => s.Pose(View.SetUp, Made("fresh tools wrong-disc")), Smallest);
            Picture("06-set-up-all-chosen", delegate(Shell s)
            {
                s.Choice.Folders["if"] = new FolderCheck { Ok = true, Known = true, Version = "1.1.2", Folder = @"D:\Item Fever" };
                s.Choice.Folders["ss8"] = new FolderCheck { Ok = true, Known = false, Version = "1.3.0", Folder = @"D:\8P" };
                foreach (string id in new[] { "if", "rrif", "ss8" }) s.Choice.Editions.Add(id);
                s.Pose(View.SetUp, Made("fresh"));
            });
            Picture("07-set-up-smallest", s => s.Pose(View.SetUp, Made("fresh")), Smallest);
            Picture("08-get", delegate(Shell s) { s.Target = new Target { Folder = Places.UsualFolder, FreeGb = 84.3 }; s.GitFound = true; s.Pose(View.Get); });
            Picture("09-get-warnings", delegate(Shell s)
            {
                s.Target = new Target { Folder = @"D:\OneDrive\MKW100", FreeGb = 3.2 };
                s.Target.Warnings.Add("Only 3.2 GB are free on drive D. MKW100 needs about 5 GB.");
                s.Target.Warnings.Add("This folder is in OneDrive, which would upload thousands of files. A folder outside OneDrive is better.");
                s.Pose(View.Get);
            });
            Picture("10-get-folder-not-empty", delegate(Shell s)
            {
                s.Target = new Target { Folder = @"D:\Games", FreeGb = 84.3, Problem = "This folder is not empty. MKW100 needs a folder of its own.", Suggestion = @"D:\Games\MKW100" };
                s.GitFound = true;
                s.Pose(View.Get);
            });
            Picture("11-get-existing", delegate(Shell s) { s.Target = new Target { Folder = @"D:\Games\mkw100", FreeGb = 84.3, Existing = true }; s.GitFound = true; s.Pose(View.Get); });
            Picture("12-working", delegate(Shell s) { Working(s); s.Pose(View.Working, Made("fresh tools")); });
            Picture("13-working-details", delegate(Shell s) { Working(s); s.Pose(View.Working, Made("fresh tools")); Press(s, "Show details"); });
            Picture("14-working-smallest", delegate(Shell s) { Working(s); s.Pose(View.Working, Made("fresh tools")); }, Smallest);
            Picture("15-working-first-moment", delegate(Shell s) { s.GoodToKnow = "Windows may ask whether Git and .NET may make changes. That is right, press Yes."; s.Work = new Work { Title = "Installing Git and .NET", Doing = "installing Git and .NET", Seconds = () => 2 }; s.Pose(View.Working, Made("fresh")); Stripe(s, 190); });
            Picture("15-working-stripe", delegate(Shell s) { Working(s); s.Pose(View.Working, Made("fresh tools")); Stripe(s, 60); });
            Picture("15-working-slow-smallest", delegate(Shell s)
            {
                Working(s);
                s.Work.Seconds = () => 3852;
                s.Work.Alive = () => true;
                s.Pose(View.Working, Made("fresh tools"));
                Stripe(s, 130);
            }, Smallest);
            Picture("16-ready-update", delegate(Shell s) { s.News = Newer(); s.Pose(View.Ready, Made("installed saved-race")); });
            Picture("17-ready-alone-first-start", s => s.Pose(View.Ready, Made("only-base")));
            Picture("18-ready-after-install", delegate(Shell s) { s.Notice = "*MKW100 1.3 is ready.* The first start takes one to three minutes. In the game, first create a licence."; s.Pose(View.Ready, Made("only-base")); });
            Picture("18-ready-after-install-shortcut-smallest", delegate(Shell s) { s.Notice = "*MKW100 1.3 is ready.* The first start takes one to three minutes. In the game, first create a licence.\nThe shortcut *MKW100* is on your desktop."; s.Pose(View.Ready, Made("only-base")); }, Smallest);
            Picture("18-ready-crash", s => s.Pose(View.Ready, Made("installed crash")));
            Picture("18-ready-crash-graphics-smallest", s => s.Pose(View.Ready, Made("installed crash:graphics")), Smallest);
            Picture("18-ready-crash-game-files", s => s.Pose(View.Ready, Made("installed crash:game-files")));
            Picture("18-ready-crash-game-files-smallest", s => s.Pose(View.Ready, Made("installed crash:game-files")), Smallest);
            Picture("18-ready-crash-settings", s => s.Pose(View.Ready, Made("installed crash:settings")));
            Picture("19-ready-everything", delegate(Shell s) { s.News = new News { Notes = new List<string>() }; s.Pose(View.Ready, Made("everything")); });
            Picture("20-ready-smallest", delegate(Shell s) { s.News = Newer(); s.Pose(View.Ready, Made("installed saved-race")); }, Smallest);
            Picture("21-ready-no-picture", s => s.Pose(View.Ready, Made("installed")), Normal, false);
            string[] actions = { "retry", "choose_wiicompiled", "get_wiicompiled", "install_tools", "close_game", "free_space", "choose_mod", "update", "previous", "download_again", "none", "choose_game" };
            for (int i = 0; i < actions.Length; i++)
            {
                string action = actions[i];
                Picture("22-error-" + (char)('a' + i) + "-" + action.Replace('_', '-'), delegate(Shell s) { Trouble(s, action); s.Pose(View.Trouble, Made(i % 2 == 0 ? "installed" : "fresh")); });
            }
            Picture("23-error-details", delegate(Shell s) { Trouble(s, "retry"); s.ReportNote = null; s.Pose(View.Trouble, Made("installed")); Press(s, "Show details"); });
            Picture("24-error-smallest", delegate(Shell s) { Trouble(s, "retry"); s.Pose(View.Trouble, Made("installed")); }, Smallest);
            Picture("24-error-choose-game-smallest", delegate(Shell s) { Trouble(s, "choose_game"); s.Pose(View.Trouble, Made("installed")); }, Smallest);
            Picture("24-error-long-smallest", delegate(Shell s)
            {
                Trouble(s, "retry");
                Failure real = s.Trouble.Failure;
                real.Title = "The game could not be built.";
                real.Hint = "Try again. If it stops here once more, press Copy report and send it to us. The reason given: %USERPROFILE%\\Games and more\\MKW100\\build-mkw100-runtime\\shards\\shard_0431.cpp:20417:23: fatal error: " + string.Concat(Enumerable.Repeat("cannot write this file ", 5));
                s.News = NewerLong();
                s.Pose(View.Trouble, Made("installed"));
            }, Smallest);
            Picture("25-race", s => s.Pose(View.Ready, Made("installed"), "Race"));
            Picture("26-race-message", delegate(Shell s) { s.ToolMessages["Race"] = "The game is older than this window. Run Install-MKW100.cmd again to rebuild it (your settings and saves stay)."; s.Pose(View.Ready, Made("installed"), "Race"); });
            Picture("27-mii", s => s.Pose(View.Ready, Made("installed"), "Mii"));
            Picture("28-gecko", s => s.Pose(View.Ready, Made("installed"), "Gecko"));
            Picture("29-gecko-no-python", s => s.Pose(View.Ready, Made("installed no-python"), "Gecko"));
            Picture("30-versions", delegate(Shell s) { s.News = new News { Notes = new List<string>() }; s.Pose(View.Ready, Made("installed"), "Versions"); });
            Picture("31-versions-newer", delegate(Shell s) { s.News = Newer(); s.Pose(View.Ready, Made("everything"), "Versions"); });
            Picture("32-versions-offline-smallest", delegate(Shell s) { s.News = new News { Problem = "GitHub could not be reached. Check that you are online.", Notes = new List<string>() }; s.Pose(View.Ready, Made("everything"), "Versions"); }, Smallest);
            Picture("33-help", s => s.Pose(View.Ready, Made("installed"), "Help"));
            Picture("34-help-copied", delegate(Shell s) { s.Pose(View.Ready, Made("installed"), "Help"); s.ReportNote = "*Copied.* Now press *Write to us* and paste it there with Ctrl+V."; s.Refresh(); });
            Picture("34-help-shortcut-smallest", delegate(Shell s) { s.Pose(View.Ready, Made("installed"), "Help"); s.ShortcutNote = "*Done.* The shortcut *MKW100* is on your desktop."; s.Refresh(); }, Smallest);
            Picture("35-question-shortcut", delegate(Shell s) { s.Notice = "*MKW100 1.3 is ready.* The first start takes one to three minutes. In the game, first create a licence."; s.Pose(View.Ready, Made("only-base")); Later(s.AskForShortcut()); });
            Picture("35-question-stop", delegate(Shell s) { Working(s); s.Pose(View.Working, Made("installed")); Later(s.Ask("Stop now?", "The game you have now stays as it is. You can start again at any time.", "Go on working", "Stop")); });
            Picture("36-question-news", delegate(Shell s) { s.News = Newer(); s.Pose(View.Ready, Made("installed")); Later(s.ShowNews()); });
            Picture("36-question-news-long-smallest", delegate(Shell s) { s.News = NewerLong(); s.Pose(View.Ready, Made("installed")); Later(s.ShowNews()); }, Smallest);
            Picture("36-ready-news-long-smallest", delegate(Shell s) { s.News = NewerLong(); s.Pose(View.Ready, Made("installed")); }, Smallest);
            Picture("37-question-unknown-version", delegate(Shell s)
            {
                s.Pose(View.SetUp, Made("fresh tools"));
                Later(s.Ask("MKW100 does not know this version", "This Retro Rewind is a version MKW100 does not know. Races stay at 12 racers.", "Choose another folder", "Use it anyway", "Cancel"));
            });
            output.WriteLine(failed == 0 ? "All pictures are in " + folder : failed + " pictures failed.");
            return failed == 0 ? 0 : 1;
        }

        static void Later(Task task) { }

        static void Stripe(Shell shell, double at) { Ui.Find<WorkBar>(shell.Root, b => true).Pose(at); }

        static void Press(Shell shell, string name) { Ui.Find<System.Windows.Controls.Button>(shell.Root, b => (b.Content as string) == name).RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent)); }

        static void Picture(string name, Action<Shell> pose) { Picture(name, pose, Normal, true); }
        static void Picture(string name, Action<Shell> pose, Size size) { Picture(name, pose, size, true); }

        static void Picture(string name, Action<Shell> pose, Size size, bool withRepo)
        {
            try
            {
                var shell = new Shell(new NoHost(), new Start { Repo = withRepo ? repo : null });
                pose(shell);
                FrameworkElement root = shell.Root;
                Lay(root, size);
                // The big picture is read on another thread.
                var hero = Ui.Find<Rectangle>(root, r => r.Name == "Picture");
                if (hero != null && withRepo && repo != null) Pump.Until(() => hero.Fill is ImageBrush, 3000);
                Lay(root, size);
                Save(root, size, scale, System.IO.Path.Combine(target, name + ".png"));
                output.WriteLine("drawn  " + name);
            }
            catch (Exception e)
            {
                failed++;
                output.WriteLine("FAILED " + name + ": " + e);
            }
        }

        internal static void Save(FrameworkElement root, Size size, double scale, string name)
        {
            var bitmap = new RenderTargetBitmap((int)Math.Ceiling(size.Width * scale), (int)Math.Ceiling(size.Height * scale), 96 * scale, 96 * scale, PixelFormats.Pbgra32);
            bitmap.Render(root);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(bitmap));
            using (FileStream file = File.Create(name)) png.Save(file);
        }

        static void Lay(FrameworkElement root, Size size)
        {
            root.Measure(size);
            root.Arrange(new Rect(size));
            root.UpdateLayout();
            Pump.Once();
            root.UpdateLayout();
        }

        // ---- made-up contents

        internal static void Working(Shell shell)
        {
            var work = new Work { Title = "Installing MKW100 1.3", Doing = "installing", Seconds = () => 252 };     // a clock that stands still
            work.SetSteps(new[] { new WorkStep("check", "Check your game files"), new WorkStep("get", "Download MKW100"), new WorkStep("translate", "Translate the game"), new WorkStep("prepare", "Prepare the build"),
                new WorkStep("build", "Build MKW100"), new WorkStep("build-rr", "Build Retro Rewind"), new WorkStep("copy", "Copy to the play folder") });
            work.Begin("build");
            work.Progress(0.62, "Building the game: file 1,140 of 1,840", 240);
            for (int i = 1; i <= 60; i++) work.Log.Add("[" + (1080 + i) + "/1840] Building CXX object CMakeFiles/mkw.dir/shard_" + i.ToString("000") + ".cpp.obj");
            shell.Work = work;
        }

        static void Trouble(Shell shell, string action)
        {
            string[] text = action == "retry" ? new[] { "Another program is holding a file, probably your virus scanner.", "Wait a moment and try again. It does not start from zero." }
                : action == "choose_wiicompiled" ? new[] { "WiiCompiled is not in its folder any more.", "Show MKW100 where it is now." }
                : action == "get_wiicompiled" ? new[] { "Your WiiCompiled is too old or not complete.", "Install it again with Wheel Wizard, then come back." }
                : action == "install_tools" ? new[] { "A free Microsoft program (.NET) is missing.", "MKW100 can install it for you." }
                : action == "close_game" ? new[] { "The game is still running.", "Close the game, then try again." }
                : action == "free_space" ? new[] { "You need 5 GB free on drive D, you have 2.", "Make room on it, then try again." }
                : action == "choose_mod" ? new[] { "The Retro Rewind folder is not complete.", "Choose the folder RetroRewind6 that has Binaries in it." }
                : action == "choose_game" ? new[] { "Your disc is the American version. MKW100 needs the European one (PAL, RMCP01).", "Choose the file of your European game here. MKW100 unpacks it into its own folder, and your WiiCompiled stays as it is." }
                : action == "update" ? new[] { "Your WiiCompiled is newer than this MKW100.", "Update MKW100." }
                : action == "previous" ? new[] { "The new game was built but not copied completely.", "Go back to the version you had, or try again later." }
                : action == "download_again" ? new[] { "This folder can't update itself.", "It came from a ZIP file. Download MKW100 again with this window." }
                : new[] { "This PC's processor can't run MKW100.", "It needs AVX2. Intel Core processors have that since 2013 and AMD processors since 2015, but many newer Pentium and Celeron models do not." };
            var log = new Log();
            for (int i = 1; i <= 40; i++) log.Add("[mkw100] line " + i + " of the text that the build has printed");
            shell.Trouble = new Trouble { Headline = action == "update" ? "The update stopped" : "The installation stopped", Log = log,
                Failure = new Failure { Id = action == "choose_game" ? "wrong-disc" : action, Title = text[0], Hint = text[1], Action = action, GameOk = action != "previous" } };
            shell.News = Newer();
        }

        static News Newer()
        {
            return new News { Available = true, Current = "1.3", Newest = "1.3.1", Notes = new List<string> { "Big races are up to a fifth faster", "The window finds WiiCompiled when it was moved", "Shortcuts with a name in other letters work again" } };
        }

        // As much as the real scripts can send.
        static News NewerLong()
        {
            return new News { Available = true, Current = "1.3.0", Newest = "1.3.1 of 2027-01-01", Notes = Enumerable.Range(1, 25).Select(i => "Change number " + i + " with a title that is a good deal longer than one line of this box can be").ToList() };
        }

        internal static AppState Made(string words)
        {
            var all = new HashSet<string>(words.Split(' '));
            bool fresh = all.Contains("fresh"), tools = !fresh || all.Contains("tools"), every = all.Contains("everything"), some = all.Contains("installed") || every, wii = !all.Contains("no-wii"), half = all.Contains("half-wii"), wrong = all.Contains("wrong-disc");
            var editions = new List<object>();
            editions.Add(Edition("base", "MKW100", 10240, fresh ? null : "1.3+2027-02-01-078ea87", true, all.Contains("only-base"), null));
            editions.Add(Edition("rr", "Retro Rewind", 160, some ? "1.3" : null, true, false, "6.14.3"));
            editions.Add(Edition("if", "Item Fever", 255, some ? "1.2.1" : null, false, false, null));
            editions.Add(Edition("rrif", "Retro Rewind + Item Fever", 160, every ? "1.3" : null, true, false, null));
            editions.Add(Edition("ss8", "8 players on one screen", 255, every ? "1.3" : null, true, false, null));
            editions.Add(Edition("gecko", "Gecko codes", 160, every ? "1.3" : null, true, false, null));
            string kind = words.Split(' ').Where(w => w.StartsWith("crash", StringComparison.Ordinal)).Select(w => w.Substring(Math.Min(6, w.Length))).FirstOrDefault();
            string[] said = kind == "graphics" ? new[] { "The graphics card stopped answering.", "Start the game again. If that does not help, install the newest driver of your graphics card, and don't overclock it." }
                : kind == "game-files" ? new[] { "The game can't find the files of your Mario Kart Wii disc.", "" } : kind == "settings" ? new[] { "There is a mistake in the game's settings file.", "" } : new[] { "", "" };
            string text = Json.Write(new Dictionary<string, object>
            {
                { "crash", kind == null ? null : new { id = "base/run-1", edition = "base", kind = kind, happened = said[0], advice = said[1], at = DateTime.Today.ToString("yyyy-MM-dd") + "T14:32:10" } },
                { "version", "1.3" }, { "is_git", true },
                { "wiicompiled", new { found = wii, path = wii ? @"D:\Games\WiiCompiled" : null, problem = half ? "Your WiiCompiled is not complete." : null } },
                { "disc", new { ok = wii && !half && !wrong, problem = wrong ? "Your disc is the American version. MKW100 needs the European one (PAL, RMCP01)." : null } },
                { "tools", new { git = new { ok = tools }, dotnet = new { ok = tools, version = (string)null }, python = new { ok = tools && !all.Contains("no-python") }, winget = new { ok = true } } },
                { "disk", new { free_gb = all.Contains("full-disk") ? 2.4 : 84.3, need_gb = 5, ok = !all.Contains("full-disk") } },
                { "cpu_ok", true }, { "smart_app_control", all.Contains("smart") }, { "editions", editions }, { "saved_races", all.Contains("saved-race") ? 1 : 0 },
                { "previous", some ? new object[] { new { edition = "base", version = "1.2.1" } } : new object[0] }, { "install_minutes", 20 }
            });
            return AppState.From(Json.Read(text));
        }

        static object Edition(string id, string title, int racers, string version, bool current, bool first, string source)
        {
            return new { id = id, title = title, racers = racers, installed = version != null, version = version, current = current, stage = "play", exe = "WiiCompiled.exe", first_start = first,
                source = new { folder = source == null ? null : @"D:\RetroRewind6", version = source, known = true, problem = (string)null } };
        }
    }

    // Lets the window's thread work through what is waiting, for the tests, which have no window that does it.
    static class Pump
    {
        public static void Once()
        {
            var frame = new DispatcherFrame();
            Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.ContextIdle, (Action)delegate { frame.Continue = false; });
            Dispatcher.PushFrame(frame);
        }

        public static bool Until(Func<bool> done, int milliseconds)
        {
            var watch = Stopwatch.StartNew();
            while (!done())
            {
                if (watch.ElapsedMilliseconds > milliseconds) return false;
                Once();
                Thread.Sleep(5);
            }
            return true;
        }
    }
}
