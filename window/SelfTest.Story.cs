using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation.Peers;
using System.Windows.Automation.Provider;
using System.Windows.Controls.Primitives;

namespace Mkw100.Window
{
    // --self-test <folder>: the same pages and buttons against the real window.ps1, as one long story in a made-up MKW100
    // folder. scripts\mkw100\test-window.ps1 prepares everything for it; the installer and the programs are stand-ins.
    sealed partial class SelfTest
    {
        Dictionary<string, object> world;
        string target, program;     // the MKW100 folder of the story, and its own window's program

        // holdOn: only an installation that never ends, for a test that ends this program in the middle of it.
        public int RunStory(string folder, bool holdOn)
        {
            Program.NewApplication();
            world = Json.Read(File.ReadAllText(Path.Combine(folder, "world.json"), Encoding.UTF8));
            scratch = folder;
            target = World("target");
            Places.SettingsFile = Path.Combine(folder, @"settings\window.json");
            NewDesktop("1");
            Places.Repository = World("remote");
            OnlyOurGitSettings();
            if (holdOn) { Hold(); return 1; }
            Story();
            return Summary();
        }

        string World(string name) { return Json.Text(world, name); }

        // What the folder's scripts find on "this PC": a settings folder where WiiCompiled may be, and folders with programs.
        static void Pc(string settings, params string[] programs)
        {
            Environment.SetEnvironmentVariable("APPDATA", settings);
            Environment.SetEnvironmentVariable("LOCALAPPDATA", settings);
            Environment.SetEnvironmentVariable("MKW100_WINDOW_TEST", string.Join(";", programs));
        }

        void OpenStory()
        {
            host = new TestHost();
            shell = new Shell(host, new Start { Repo = target, JobScript = Places.JobScript(target), ProgramFile = program }) { PlayPause = 200 };
            shell.Go("main", shell.Begin);
            Settle();
        }

        // What the stand-in installer is to do: fail or hang. Null: work.
        void Plan(object plan)
        {
            string file = Path.Combine(target, "plan.json");
            if (plan == null) File.Delete(file); else File.WriteAllText(file, Json.Write(plan), new UTF8Encoding(false));
        }

        string InFolder(string file) { return File.ReadAllText(Path.Combine(target, file)); }

        // Puts a new version on "GitHub".
        void Publish(string title, params string[] filesAndTexts)
        {
            string seed = World("seed"), git = Places.FindGit();
            for (int i = 0; i < filesAndTexts.Length; i += 2) File.WriteAllText(Path.Combine(seed, filesAndTexts[i]), filesAndTexts[i + 1], new UTF8Encoding(false));
            Git(git, seed, "add", "-A");
            Git(git, seed, "-c", "user.name=test", "-c", "user.email=none", "commit", "-q", "-m", title);
            Git(git, seed, "push", "-q", "origin", "main");
        }

        // The page as a picture, to look at it with the texts of the real scripts.
        void Look(string name)
        {
            Lay();
            Pump.Once();
            shell.Root.UpdateLayout();
            Pictures.Save(shell.Root, new Size(984, 521), 1, Path.Combine(World("pages"), name + ".png"));
        }

        void Answer(string question, string button)
        {
            Wait(() => shell.IsAsking && Now.Contains(question), "the question \"" + question + "\", the page is:\n" + Now);
            Press(button);
        }

        int[] HangingInstaller()
        {
            string file = Path.Combine(target, @"build-logs\hanging.txt");
            string[] ids = new string[0];
            Wait(delegate { try { ids = File.ReadAllText(file).Split(' '); } catch (IOException) { } return ids.Length == 3; }, "the installer to hang");
            int[] numbers = ids.Select(int.Parse).ToArray();
            Must(numbers.All(IsRunning), "the script, the installer and its child must run");
            return numbers;
        }

        // Nothing in it may say who the player is, or where.
        static void NoNames(string text)
        {
            string own = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            Must(text.IndexOf(own, StringComparison.OrdinalIgnoreCase) < 0 && text.IndexOf(own.Replace('\\', '/'), StringComparison.OrdinalIgnoreCase) < 0, "the user folder is in it:\n" + text);
            Must(!Regex.IsMatch(text, @"Users[\\/]+" + Regex.Escape(Path.GetFileName(own)) + @"(?![A-Za-z0-9])", RegexOptions.IgnoreCase), "the user folder's name is in it:\n" + text);
            foreach (string name in new[] { Environment.UserName, Environment.MachineName })
                Must(name.Length < 3 || !Regex.IsMatch(text, "(?<![A-Za-z0-9])" + Regex.Escape(name) + "(?![A-Za-z0-9])", RegexOptions.IgnoreCase), "a name is in it:\n" + text);
            foreach (string secret in new[] { "somebody", "secret-host", "203.0.113" }) Must(!text.Contains(secret), secret + " is in it:\n" + text);
        }

        void Story()
        {
            string empty = World("empty"), wii = World("wii"), mods = World("mods"), tools = World("tools"), git = World("git");
            string fever = Path.Combine(mods, "IF"), eight = Path.Combine(mods, "mkwii-8p-splitscreen-1.2.0");
            Pc(empty, tools, git);
            Test("the program alone knows no folder, and gets MKW100", delegate
            {
                Start start = Program.FindFolder();
                Must(start.Repo == null && start.Found == null && start.JobScript == null, "it must not know a folder: " + start.Found);
                host = new TestHost();
                shell = new Shell(host, start);
                shell.Go("main", shell.Begin);
                Settle();
                Shows("Where should MKW100 go?", Places.UsualFolder);
                host.Folders.Enqueue(target);
                Press("Change folder");
                Settle();
                Shows(target);
                Look("get");
                Press("Get MKW100");
                Wait(() => shell.View == View.Working, "the working page");
                Settle();
                Must(host.Closed && host.Started.Count == 1, "the folder's own window must open:\n" + Now + shell.Work.Log.All);
                program = host.Started[0].Split('|')[0];
                Must(program.StartsWith(Path.Combine(target, "build-window")) && File.Exists(program), program);
                Must(File.Exists(Path.Combine(target, @"aurora-main\CMakeLists.txt")), "the graphics library is missing");
                Same(target, Places.Remembered(), "remembered folder");
            });
            Test("the window that was built there starts", delegate
            {
                var said = new StringBuilder();
                int? code = null;
                new ChildProcess(program, new[] { "--pictures" }, target, null, true, line => { lock (said) said.Append(line); }, (ended, problem) => { lock (said) { said.Append(problem); code = ended; } }).Start();
                Wait(delegate { lock (said) return code.HasValue; }, "the program");
                Must(code == 1 && said.ToString().StartsWith("Use: MKW100.exe"), said.ToString());
            });
            Test("first start with nothing there, and no winget", delegate
            {
                Pc(empty, empty);
                OpenStory();
                Same(View.SetUp, shell.View, "page");
                Shows("Set up MKW100", "WiiCompiled was not found on this PC.", "Git and .NET", "They are missing on this PC", "First choose your WiiCompiled folder above.", "not installed yet", "Version 1.3.0");
                Must(!Find("Install").IsEnabled && IsOn("base") && !IsOn("rr"), "nothing can be installed yet");
                Look("first-start");
                Press("Install both, accepts their licences");
                Settle();
                Shows("Git and .NET were not installed", "This PC has no winget", "git-scm.com", "Nothing was lost.");
                Look("no-winget");
                Press("Back");
                Same(View.SetUp, shell.View, "page");
            });
            Test("Git and .NET are installed with one click", delegate
            {
                Pc(empty, World("fresh"));
                OpenStory();
                Press("Install both, accepts their licences");
                Settle();
                Shows("Both are there");
            });
            Pc(empty, tools, git);
            Test("the wrong kind of folder is chosen, twice", delegate
            {
                OpenStory();
                host.Folders.Enqueue(fever);
                Press("Choose the WiiCompiled folder");
                Wait(() => shell.IsAsking, "the question");
                Shows("This is not the right folder", "That is an Item Fever folder, not WiiCompiled.");
                Look("wrong-folder");
                host.Folders.Enqueue(wii);
                Press("Choose another folder");
                Settle();
                Shows("Mario Kart Wii, European version", "In " + wii);
                host.Folders.Enqueue(wii);
                ((IToggleProvider)new ToggleButtonAutomationPeer(Ui.Find<ToggleButton>(shell.Root, t => (string)t.Tag == "rr"))).Toggle();
                Wait(() => shell.IsAsking, "the question");
                Shows("That is a WiiCompiled folder, not Retro Rewind.");
                host.Folders.Enqueue(mods);
                Press("Choose another folder");
                Settle();
                Must(IsOn("rr") && Find("Install").IsEnabled, "everything is right now:\n" + Now);
                Shows("Found: version 6.14.3");
                Look("folders-chosen");
            });
            // WiiCompiled in its usual place from here on, with the Retro Rewind that it knows.
            string settings = World("settings"), usual = Path.Combine(settings, @"CT-MKWII\Recomp\Install");
            Pc(settings, tools, git);
            Test("everything is found: one click installs two versions", delegate
            {
                OpenStory();
                Shows("Found through your WiiCompiled", "Both are there", "Found: version 6.14.3");
                Must(IsOn("base") && IsOn("rr"), "both are chosen by themselves");
                Look("everything-found");
                Press("Install");
                Wait(() => shell.View == View.Working, "the working page");
                Work work = shell.Work;
                double last = 0;
                bool back = false, files = false, looked = false;
                Wait(delegate
                {
                    back |= work.Fraction < last;
                    last = work.Fraction;
                    files |= work.Text != null && Regex.IsMatch(work.Text, @"^Building the game: file [\d,]+ of 1,840$");
                    if (files && !looked) { looked = true; Look("installing"); }
                    return !shell.IsBusy("main");
                }, "the installation");
                Must(!back && files && work.Fraction == 1, "the bar: back " + back + ", files " + files + ", at the end " + work.Fraction);
                Same("check,translate,prepare,build,copy", string.Join(",", work.Steps.ConvertAll(s => s.Id).ToArray()), "steps");
                Same(View.Ready, shell.View, "page");
                Wait(() => shell.IsAsking, "the question about the desktop");
                Look("shortcut-question");
                Answer(ShortcutQuestion, "Yes, make a shortcut");
                Wait(() => !shell.IsBusy("shortcut"), "the shortcut");
                Must(Result(Shortcut.Read(Path.Combine(Places.Desktop(), "MKW100.lnk"))).StartsWith(Path.Combine(target, "MKW100.cmd") + "\n"), "the shortcut leads elsewhere");
                Shows("MKW100 1.3.0 is ready.", "Retro Rewind", "up to date", "The shortcut MKW100 is on your desktop.");
                ShowsNot("available");
                Look("installed");
                Same("playone", InFolder(@"play\WiiCompiled.exe"), "the normal game");
                Same("play-rrone", InFolder(@"play-rr\RetroRewind.exe"), "Retro Rewind");
                Same(0, Directory.GetFiles(Path.GetTempPath(), "mkw100-*.json").Length, "files with options left behind");
                Press("Play Retro Rewind");
                Wait(() => host.Started.Count == 1 && !shell.IsBusy("play"), "the game");
                Same(Path.Combine(target, @"play-rr\RetroRewind.exe") + "||" + Path.Combine(target, "play-rr"), host.Started[0], "the game");
            });
            Test("a build that fails, and its report", delegate
            {
                string own = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
                Directory.CreateDirectory(Path.Combine(target, @"play\UserData\Logs\one"));
                File.WriteAllText(Path.Combine(target, @"play\UserData\Logs\one\console.log"), own + @"\Games of somebody@mail.example, " + Environment.UserName + " on " + Environment.MachineName + "\nconnect to 203.0.113.7:7777\nthe last line of the game's log");
                Plan(new { step = "07_compile", output = new[] { own + @"\x\a.cpp:12: error: made-up mistake in " + Accents, "FAILED: a.obj" } });
                GoTo("Versions");
                host.Folders.Enqueue(fever);
                Press("Install Item Fever");
                Answer("Install Item Fever?", "Install");
                Settle();
                Same(View.Trouble, shell.View, "page");
                Shows("The installation stopped", "Your game still works, nothing was lost.", "The game could not be built.", "made-up mistake in " + Accents);
                NoNames(Now);
                Look("build-failed");
                Press("Copy report");
                Wait(() => !shell.IsBusy("report"), "the report");
                Shows("Copied.");
                NoNames(host.Copied);
                foreach (string part in new[] { "MKW100 report of", "Version: 1.3.0", "What went wrong last", "made-up mistake in " + Accents, "the last line of the game's log", "GB of memory", "In the window:" }) Must(host.Copied.Contains(part), "\"" + part + "\" is missing:\n" + host.Copied);
                Must(!Regex.IsMatch(host.Copied, @"\?\?\?|\uFFFD"), "letters are damaged");
                File.WriteAllText(Path.Combine(World("pages"), "report.txt"), host.Copied, new UTF8Encoding(true));
            });
            Test("stopped in the middle: every process is gone, and the game stays", delegate
            {
                Plan(new { hang = true });
                Press("Try again");
                int[] ids = HangingInstaller();
                Press("Cancel");
                Shows("Stop now?", "The game you have now stays as it is.");
                Press("Stop");
                Settle();
                Same(View.Ready, shell.View, "page");
                Shows("Stopped.");
                Wait(() => !ids.Any(IsRunning), "the processes to be gone");
                Same("playone", InFolder(@"play\WiiCompiled.exe"), "the normal game");
                Must(!File.Exists(Path.Combine(target, @"play-if\ItemFever.exe")), "Item Fever must not be there");
                Plan(null);
                GoTo("Versions");
                Press("Install Item Fever");
                Answer("Install Item Fever?", "Install");
                Settle();
                Shows("Item Fever is ready.");
                Same("play-ifone", InFolder(@"play-if\ItemFever.exe"), "Item Fever");
            });
            Test("the game is running", delegate
            {
                string game = Path.Combine(target, @"play\WiiCompiled.exe"), wait = Path.Combine(target, @"play\WiiCompiled.wait");
                File.Copy(World("standin"), game, true);
                File.WriteAllText(wait, "");
                GoTo("Versions");
                using (Process running = Process.Start(new ProcessStartInfo(game) { UseShellExecute = false, CreateNoWindow = true }))
                {
                    try
                    {
                        host.Folders.Enqueue(eight);
                        Press("Install 8 players on one screen");
                        Answer("Install 8 players on one screen?", "Install");
                        Settle();
                        Shows("The game is still running.", "Close the game, then try again.");
                        Look("game-running");
                    }
                    finally { File.Delete(wait); if (!running.WaitForExit(5000)) running.Kill(); }
                }
                Press("Try again");
                Settle();
                Shows("8 players on one screen is ready.");
            });
            Test("an update while WiiCompiled is in another place, with a newer window", delegate
            {
                string moved = World("moved");
                Directory.Move(usual, moved);
                string page = File.ReadAllText(Path.Combine(World("seed"), @"window\Texts.cs"));
                Publish("Faster " + Accents, "VERSION.txt", "1.3.1\n", @"runtime\game.txt", "two", @"window\Texts.cs", page + "// newer\r\n");
                OpenStory();
                Shows("MKW100 1.3.1 is out.", "1.3.1 available");
                Press("What is new");
                Shows("Faster " + Accents);
                Look("what-is-new");
                Press("Close");
                Press("Update to MKW100 1.3.1");
                Settle();
                Shows("The update stopped", "WiiCompiled is not where it was.", "Your game still works");
                Look("wiicompiled-moved");
                host.Folders.Enqueue(moved);
                Press("Choose WiiCompiled folder");
                Settle();
                Shows("MKW100 is up to date.");
                Look("updated");
                foreach (string game in new[] { @"play\WiiCompiled.exe|playtwo", @"play-rr\RetroRewind.exe|play-rrtwo", @"play-if\ItemFever.exe|play-iftwo", @"play-ss8\SplitScreen8.exe|play-ss8two" })
                    Same(game.Split('|')[1], InFolder(game.Split('|')[0]), game);
                Must(host.Closed && host.Started.Count == 1 && host.Started[0].Contains("|--after "), "the newer window must take over: " + string.Join("\n", host.Started.ToArray()));
                string newer = host.Started[0].Split('|')[0];
                Must(newer != program && File.Exists(newer), newer);
                program = newer;
            });
            Test("only texts are new", delegate
            {
                Publish("Better words", "README.md", "better words");
                OpenStory();
                ShowsNot("is out.", "older version");
                GoTo("Versions");
                Shows("You have the newest version", "up to date");
                Look("versions");
            });
            Test("no network", delegate
            {
                string remote = World("remote");
                Directory.Move(remote, remote + ".away");
                try
                {
                    OpenStory();
                    Same(View.Ready, shell.View, "page");
                    ShowsNot("could not be reached");
                    GoTo("Versions");
                    Shows("GitHub could not be reached.");
                    Look("no-network");
                }
                finally { Directory.Move(remote + ".away", remote); }
                Press("Look for a newer one");
                Settle();
                Shows("You have the newest version");
            });
            Test("back to the version before, and forward again", delegate
            {
                Press("Go back to the version of MKW100 before this one");
                Shows("Go back to 1.3.0?");
                Press("Go back");
                Settle();
                Shows("MKW100 1.3.0 is back.");
                Must(InFolder(@"play\WiiCompiled.exe") != "playtwo", "the game before");
                GoTo("Versions");
                Shows("older version");
                Press("Update MKW100");
                Settle();
                Shows("MKW100 is up to date.");
                Same("playtwo", InFolder(@"play\WiiCompiled.exe"), "the game");
                Must(!host.Closed, "the window is the newest one and stays");
            });
            Test("an update while one of three mods is in another place", delegate
            {
                string elsewhere = Path.Combine(scratch, "another place");
                Directory.Move(fever, elsewhere);
                Publish("Three", @"runtime\game.txt", "three");
                OpenStory();
                Look("update-same-number");
                Press("Update");
                Settle();
                Shows("MKW100 can't find your Item Fever any more.");
                host.Folders.Enqueue(elsewhere);
                Press("Choose another folder");
                Settle();
                Shows("MKW100 is up to date.");
                Same("play-ifthree", InFolder(@"play-if\ItemFever.exe"), "Item Fever");
                Same("play-rrthree", InFolder(@"play-rr\RetroRewind.exe"), "Retro Rewind");
            });
            Test("the folders of saves and recordings", delegate
            {
                string saves = Path.Combine(target, @"play\UserData\NAND");
                Directory.CreateDirectory(saves);
                GoTo("Help");
                Press("Open the folder: Saves");
                Settle();
                Same(saves, host.Opened.LastOrDefault(), "saves");
                Press("Open the folder: Recordings");
                Wait(() => shell.IsAsking, "a word about the missing folder");
                Shows("There are no recordings yet.");
                Press("OK");
                Settle();
                Press("Open the folder: My Stuff");
                Settle();
                Same(Path.Combine(target, @"play\MyStuff"), host.Opened.LastOrDefault(), "My Stuff");
                Must(Directory.Exists(Path.Combine(target, @"play-rr\MyStuff")) && Directory.Exists(Path.Combine(target, @"play-ss8\MyStuff")), "each version has one");
            });
            Test("Gecko codes", delegate
            {
                shell.ToolFolder = Path.Combine(scratch, "codes");
                Directory.CreateDirectory(shell.ToolFolder);
                string list = Path.Combine(target, @"GeckoCodes\picked\my-codes.txt");
                File.WriteAllText(Path.Combine(shell.ToolFolder, "pick-gecko-codes.ps1"), "param([switch]$NoBuild) $f = '" + list.Replace("'", "''") + "'; [void][IO.Directory]::CreateDirectory((Split-Path -Parent $f)); [IO.File]::WriteAllText($f, 'codes'); Write-Host \"Picked codes: $f\"; exit 0", new UTF8Encoding(true));
                GoTo("Gecko");
                Press("Choose codes");
                Wait(() => shell.View == View.Working, "the installation");
                Settle();
                Shows("Gecko codes is ready.");
                Same("play-geckothree", InFolder(@"play-gecko\GeckoCodes.exe"), "the game");
                File.Delete(list);
                Publish("Four", @"runtime\game.txt", "four");
                OpenStory();
                Press("Update");
                Settle();
                Shows("MKW100 can't find your Gecko codes any more.");
                Press("Choose another folder");
                Settle();
                Same("Gecko", shell.PageName, "page");
            });
        }

        void Hold()
        {
            File.Delete(Path.Combine(target, @"build-logs\hanging.txt"));
            Pc(World("settings"), World("tools"), World("git"));
            Plan(new { hang = true });
            OpenStory();
            shell.Go("main", () => shell.Install(new List<string> { "base" }));
            output.WriteLine("holding " + string.Join(" ", HangingInstaller()));
            Pump.Until(() => false, 60000);
        }
    }
}
