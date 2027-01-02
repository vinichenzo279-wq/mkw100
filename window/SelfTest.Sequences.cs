using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // What a player does, from the first start to a stopped update.
    sealed partial class SelfTest
    {
        void Sequences()
        {
            Test("a WiiCompiled that is not right", delegate
            {
                Open("half-wii");
                Shows("Your WiiCompiled is not complete.", "First WiiCompiled has to be right, see above.");
                Must(!Find("Install").IsEnabled, "Install must be off");
                Must(shell.Choice.WiiCompiled == null, "one that is not right must not be kept: the next look may find a right one");
                Press("Get WiiCompiled");
                Settle();
                Same(Places.WiiCompiled, host.Opened[0], "page");
                host.Folders.Enqueue(@"D:\New\WiiCompiled");
                Press("Choose the WiiCompiled folder");
                Settle();
                Shows(@"In D:\New\WiiCompiled", "First install Git and .NET above.");
            });
            // From here to the game: one window that goes on and on.
            Test("first start: what is missing gets installed", delegate
            {
                Open("");
                Same(View.SetUp, shell.View, "page");
                Shows("Set up MKW100", "Git and .NET", "They are missing on this PC", "First install Git and .NET above.", "not installed yet", "Found: version 6.14.3");
                Must(!Find("Install").IsEnabled, "Install must be off");
                Must(IsOn("base") && IsOn("rr") && !IsOn("if"), "the tiles at the start");
                Must(!Ui.Find<RadioButton>(shell.Root, r => r.Name == "Versions").IsEnabled, "Versions must be off");
                Press("Install both, accepts their licences");
                Same(View.Working, shell.View, "page");
                Settle();
                Shows("Both are there", "About 20 minutes.");
                Must(Find("Install").IsEnabled, "Install must be on");
            });
            Then("the tiles", delegate
            {
                Tile("base");
                Must(IsOn("base"), "the normal game always stays on");
                Tile("rr");
                Must(!IsOn("rr"), "off");
                Tile("rr");
                Must(IsOn("rr") && host.Asked.Count == 0, "on again without a question");
                Tile("if");
                Must(!IsOn("if") && host.Asked.Count == 1, "without a folder it stays off");
                host.Folders.Enqueue(@"D:\Item Fever");
                Tile("if");
                Must(IsOn("if"), "on with a folder");
                Shows("Found: version 1.1.2", "About 40 minutes.");
                Tile("rrif");
                Shows("First install Python above.", "Install it");
                Tile("rrif");
                Tile("if");
            });
            Then("a full installation, with two clicks on the button", delegate
            {
                double last = 0;
                bool back = false;
                Button install = Find("Install");
                install.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                install.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                Wait(() => shell.View == View.Working, "the working page");
                Work work = shell.Work;
                Wait(delegate { back |= work.Fraction < last; last = work.Fraction; return !shell.IsBusy("main"); }, "the installation");
                if (repo != null) Answer(ShortcutQuestion, "No, thanks");
                Must(!back, "the bar went back");
                Must(ReferenceEquals(work, shell.Work), "the second click started a second job");
                Same(View.Ready, shell.View, "page");
                Same(1.0, work.Fraction, "the bar at the end");
                Same("check,get,translate,prepare,build-base,build-rr,copy", string.Join(",", work.Steps.ConvertAll(s => s.Id).ToArray()), "steps");
                Shows("MKW100 1.3 is ready.", "first create a licence", "Retro Rewind", "up to date");
                Must(work.Log.All.Contains(Accents), "letters in the text are damaged");
                Must(work.Log.All.Contains("\"editions\":[\"base\",\"rr\"]"), "options: " + work.Log.All);
                Must(Directory.GetFiles(Path.GetTempPath(), "mkw100-????????????????????????????????.json").Length == 0, "a file with options was left behind");
            });
            Then("playing: one game for two clicks, and the note about the first start", delegate
            {
                Button play = Find("Play MKW100");
                play.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                play.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                Wait(() => host.Started.Count > 0, "the game");
                Shows("Starting...", "The first start takes one to three minutes.");
                Wait(() => !shell.IsBusy("play"), "the button");
                Same(1, host.Started.Count, "games");
                string[] started = host.Started[0].Split('|');
                Must(started[0] == Path.Combine(started[2], "WiiCompiled.exe") && started[1] == "" && started[2].EndsWith("play"), host.Started[0]);
                ShowsNot("Continue saved race");
                Press("Play Retro Rewind");
                Wait(() => host.Started.Count == 2 && !shell.IsBusy("play"), "the other game");
                Must(host.Started[1].Contains("RetroRewind.exe"), host.Started[1]);
                File.Delete(host.Started[1].Split('|')[0]);
                Press("Play Retro Rewind");
                Wait(() => shell.IsAsking, "a word about the missing game");
                Shows("Retro Rewind did not start");
                Press("OK");
                Wait(() => !shell.IsBusy("play"), "the button");
            });
            Test("a saved race, recordings and saves", delegate
            {
                Open("installed saved-race");
                Same(View.Ready, shell.View, "page");
                Press("Continue saved race");
                Wait(() => host.Started.Count == 1 && !shell.IsBusy("play"), "the game");
                Must(host.Started[0].Contains("|--continue-race|"), host.Started[0]);
                Press("Open the folder with your recordings");
                Settle();
                Must(host.Opened.Count == 1 && host.Opened[0].EndsWith("recordings"), "the folder");
                Words("installed no-folder");
                Press("Open the folder with your recordings");
                Wait(() => shell.IsAsking, "a word about the missing folder");
                Shows("There are no recordings yet.");
                Press("OK");
                Settle();
            });
            Test("the game had to close: the report, and the note is closed for good", delegate
            {
                Open("installed crash:graphics");
                Same(View.Ready, shell.View, "page");
                Shows("MKW100 had to close today at ", "The graphics card stopped answering. Start the game again.");
                Press("Copy report");
                Wait(() => !shell.IsBusy("report"), "the report");
                Same("Help", shell.PageName, "page");
                Must(host.Copied != null && host.Copied.Contains("made up"), "nothing was copied");
                Shows("Copied.");
                GoTo("Play");
                ShowsNot("had to close");
                Open("installed crash:graphics");
                ShowsNot("had to close");
                File.Delete(Places.SettingsFile);
                Open("installed crash");
                Shows("MKW100 had to close today at ", "Press Copy report and send it to us");
                // The game asked for the report, while this window was open already.
                shell.Go("report", shell.ReportNow);
                Wait(() => !shell.IsBusy("report"), "the report for the game");
                Same("Help", shell.PageName, "page");
                Shows("Copied.");
                GoTo("Play");
                ShowsNot("had to close");
                File.Delete(Places.SettingsFile);
                Open("installed crash");
                Press("Close this note");
                Wait(() => !shell.IsBusy("crash"), "the note");
                ShowsNot("had to close");
                Same("base/run-1", string.Join("|", Places.SeenCrashes()), "what is remembered");
                Places.SawCrash("another folder");
                Places.SawCrash("base/run-1");
                Same("another folder|base/run-1", string.Join("|", Places.SeenCrashes()), "what is remembered of two folders");
                File.Delete(Places.SettingsFile);
                Open("installed crash");
                host.ClipboardInUse = true;
                Press("Copy report");
                Wait(() => shell.IsAsking, "the word about the clipboard");
                Press("Cancel");
                Wait(() => !shell.IsBusy("report"), "no report");
                GoTo("Play");
                Shows("had to close");                          // nobody has the report yet
                host.ClipboardInUse = false;
                File.Delete(Places.SettingsFile);
                Open("installed crash");
                Press("Play MKW100");
                Wait(() => host.Started.Count == 1 && !shell.IsBusy("play"), "the game");
                ShowsNot("had to close");
            });
            Test("repair: asked first, and it is an installation of that version alone", delegate
            {
                foreach (string kind in new[] { "game-files", "save-settings", "saves", "settings" })
                {
                    Open("installed crash:" + kind);
                    Shows("had to close today at ", kind == "game-files" ? "can't find the files of your Mario Kart Wii disc" : kind == "saves" ? "If you moved the MKW100 folder, Repair finds your saves again." : kind == "save-settings" ? "Your licences and records stay." : "a mistake in the game's settings file");
                    Press("Repair MKW100");
                    Wait(() => shell.IsAsking, "the question");
                    Shows(kind == "settings" ? "you get new settings" : "Your saves and settings stay.");
                    Press("Cancel");
                    Wait(() => !shell.IsBusy("main"), "no repair");
                    Shows("had to close");
                }
                Press("Repair MKW100");
                Wait(() => shell.IsAsking, "the question");
                Press("Repair");
                Wait(() => shell.View == View.Working, "the working page");
                Work work = shell.Work;
                Wait(() => !shell.IsBusy("main"), "the repair");
                Same(View.Ready, shell.View, "page");
                Shows("MKW100 1.3 is ready.");
                Must(work.Log.All.Contains("\"editions\":[\"base\"]") && work.Log.All.Contains("\"repair\":\"settings\""), "options: " + work.Log.All);
                Press("Close this note");
                ShowsNot("had to close");                       // the made-up jobs still tell of it, like a game whose files kept their dates
                Open("installed crash:settings");
                ShowsNot("had to close");
                GoTo("Versions");
                Press("Repair Retro Rewind");
                Wait(() => shell.IsAsking, "the question");
                Shows("Repair Retro Rewind?", "Your saves and settings stay.");
                Press("Repair");
                Wait(() => shell.View == View.Working, "the working page");
                work = shell.Work;
                Wait(() => !shell.IsBusy("main"), "the repair");
                Must(work.Log.All.Contains("\"editions\":[\"rr\"]") && !work.Log.All.Contains("\"repair\""), "options: " + work.Log.All);
                File.Delete(Places.SettingsFile);
                Open("installed crash:settings");
                GoTo("Versions");
                Press("Repair Retro Rewind");
                Wait(() => shell.IsAsking, "the question");
                Press("Repair");
                Wait(() => shell.View == View.Working, "the working page");
                Wait(() => !shell.IsBusy("main"), "the repair");
                Press("Close this note");
                Shows("MKW100 had to close today at ");        // another version was repaired, not this one
            });
            Test("repair: a saved race may not go on afterwards, and what the scripts have to say", delegate
            {
                Open("installed saved-race note crash:saves");
                Press("Repair MKW100");
                Wait(() => shell.IsAsking, "the question");
                Press("Repair");
                Wait(() => shell.IsAsking && Now.Contains("You have a saved race"), "the word about the race");
                Press("Later");
                Wait(() => !shell.IsBusy("main"), "no repair");
                Same(View.Ready, shell.View, "page");
                Shows("had to close");
                Press("Repair MKW100");
                Wait(() => shell.IsAsking, "the question");
                Press("Repair");
                Wait(() => shell.IsAsking && Now.Contains("You have a saved race"), "the word about the race");
                Press("Repair anyway");
                Wait(() => shell.View == View.Working, "the working page");
                Wait(() => !shell.IsBusy("main"), "the repair");
                Shows("MKW100 1.3 is ready.", "It has your saves again.");
                Open("installed update");
                shell.Go("main", () => shell.Repair("if"));
                Wait(() => shell.IsAsking, "the question");
                Shows("Repair Item Fever?", "then installs MKW100 1.3, which this folder has.");
                Press("Cancel");
                Wait(() => !shell.IsBusy("main"), "no repair");
            });
            Test("news, a question about the saved race, and the update", delegate
            {
                Open("installed update saved-race");
                Shows("MKW100 1.3.1 is out.", "1.3.1 available", "older version");
                Press("What is new");
                Shows("What is new in MKW100 1.3.1", "Shortcuts with " + Accents);
                Must(!Find("Play MKW100").IsEnabled, "the page below a question must be off");
                Press("Close");
                Press("Update to MKW100 1.3.1");
                Shows("You have a saved race");
                Press("Later");
                Settle();
                Same(View.Ready, shell.View, "page after Later");
                Press("Update to MKW100 1.3.1");
                Shows("You have a saved race");
                Escape();
                Settle();
                Same(View.Ready, shell.View, "page after Esc");
                Press("Update to MKW100 1.3.1");
                Press("Update anyway");
                Wait(() => shell.View == View.Working, "the working page");
                Settle();
                Shows("MKW100 is up to date.", "Version 1.3.1");
                Must(shell.Work.Log.All.Contains("\"editions\":[\"base\",\"rr\"]"), "only what was up to date is updated: " + shell.Work.Log.All);
            });
            Then("the version before", delegate
            {
                GoTo("Versions");
                Press("Go back to the version of MKW100 before this one");
                Shows("Go back to 1.3?");
                Press("Go back");
                Settle();
                Same("1.3", shell.State.Find("base").Version, "version");
                Shows("MKW100 1.3 is back.");
            });
            Test("adding a version: wrong folder, unknown version, then right", delegate
            {
                Open("installed no-folder wrong-folder");
                GoTo("Versions");
                Shows("8 players on one screen", "Up to 255 racers");
                host.Folders.Enqueue(@"D:\wrong");
                Press("Install 8 players on one screen");
                Wait(() => shell.IsAsking, "the question");
                Shows("This is not the right folder", "That is an Item Fever folder, not WiiCompiled.");
                Words("installed unknown-version");
                host.Folders.Enqueue(@"D:\other");
                Press("Choose another folder");
                Wait(() => shell.IsAsking && Now.Contains("does not know this version"), "the second question");
                Press("Use it anyway");
                Wait(() => shell.IsAsking && Now.Contains("Install 8 players on one screen?"), "the last question");
                Press("Install");
                Settle();
                Same(View.Ready, shell.View, "page");
                Shows("8 players on one screen is ready.");
                Must(shell.Work.Log.All.Contains("\"ss8\":\"D:\\\\other\""), "options: " + shell.Work.Log.All);
            });
            foreach (var pair in new Dictionary<string, string> { { "retry", "Try again" }, { "choose_wiicompiled", "Choose WiiCompiled folder" }, { "get_wiicompiled", "Get WiiCompiled" }, { "install_tools", "Install what is missing, accepts the licences" },
                { "close_game", "Try again" }, { "free_space", "Try again" }, { "choose_mod", "Choose another folder" }, { "update", "Update MKW100" }, { "previous", "Previous version" }, { "download_again", "Download MKW100 again" }, { "choose_game", "Choose your European game file" }, { "none", "Back" } })
            {
                string action = pair.Key, button = pair.Value;
                Test("an update that fails: " + action, delegate { Fails(action, button); });
            }
            Test("the American disc: the European file is chosen, and the button to install is there", delegate
            {
                Open("wrong-disc");
                Press("Install both, accepts their licences");
                Settle();
                Shows("Your disc is the American version.", "First the right disc is needed, see above.");
                Press("Choose your European game file");
                Same(View.SetUp, shell.View, "page after closing the question");
                host.Games.Enqueue(@"D:\wrong one.iso");
                Press("Choose your European game file");
                Settle();
                Shows("Your game was not unpacked", "This file is the American version.");
                ShowsNot("Other WiiCompiled");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose your European game file");
                Settle();
                Same(View.SetUp, shell.View, "page");
                Shows("Unpacked from your own game file");
                Must(shell.Work.Log.All.Contains("\"game\":\"D:\\\\right one.iso\"") && shell.Work.Log.All.Contains("\"wiicompiled\":\"D:\\\\Games"), "options: " + shell.Work.Log.All);
                Must(Find("Install").IsEnabled, "it can be installed now");
            });
            Test("the American disc found while installing: after a wrong and a right file the installation goes on", delegate
            {
                Open("installed fail:choose_game");
                GoTo("Versions");
                Press("Update Item Fever");
                Settle();
                Shows("The update stopped", "Other WiiCompiled");
                Words("installed");
                host.Games.Enqueue(@"D:\wrong one.iso");
                Press("Choose your European game file");
                Settle();
                Shows("Your game was not unpacked");
                ShowsNot("Other WiiCompiled");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose your European game file");
                Settle();
                Same(View.Ready, shell.View, "page");
                Shows("MKW100 is up to date.");
            });
            Test("a WiiCompiled folder with the American game is no wrong folder", delegate
            {
                Open("no-wii foreign-wii");
                host.Folders.Enqueue(@"D:\American\WiiCompiled");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose the WiiCompiled folder");
                Wait(() => shell.IsAsking, "the question");
                Shows("This WiiCompiled does not have the right game", "your WiiCompiled stays as it is");
                Press("Choose your European game file");
                Settle();
                Same(View.SetUp, shell.View, "page");
                Must(shell.Work.Log.All.Contains("\"wiicompiled\":\"D:\\\\American"), "options: " + shell.Work.Log.All);
                Same(@"D:\American\WiiCompiled", shell.Choice.WiiCompiled, "folder");
                Must(shell.GameFound && shell.GameRight, "both are right now");
            });
            Test("a WiiCompiled that can't unpack the game: another folder is chosen, and it goes on with that one", delegate
            {
                Open("no-wii foreign-wii");
                host.Folders.Enqueue(@"D:\broken\WiiCompiled");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose the WiiCompiled folder");
                Wait(() => shell.IsAsking, "the question");
                Press("Choose your European game file");
                Settle();
                Shows("Your game was not unpacked", "Your WiiCompiled is not complete.");
                host.Folders.Enqueue(@"D:\American\WiiCompiled");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose the WiiCompiled folder");
                Wait(() => shell.IsAsking, "the question");
                Press("Choose your European game file");
                Settle();
                Same(View.SetUp, shell.View, "page");
                Same(@"D:\American\WiiCompiled", shell.Choice.WiiCompiled, "folder");
                Must(shell.GameFound && shell.GameRight, "both are right now");
            });
            Test("closing the window while the game is unpacked clears the half away first", delegate
            {
                Open("wrong-disc hang");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose your European game file");
                int[] ids = Hanging();
                Must(!shell.MayClose(), "it must ask first");
                Pump.Once();
                Press("Stop and close");
                Wait(() => host.Closed, "the window to close");
                Must(!ids.Any(IsRunning), "nothing may still run");
                Must(Directory.GetFiles(scratch, "cleaned.txt", SearchOption.AllDirectories).Length == 1, "the job must have been told to clear up");
            });
            Test("stopping while the game is unpacked clears the half away", delegate
            {
                Open("wrong-disc hang");
                host.Games.Enqueue(@"D:\right one.iso");
                Press("Choose your European game file");
                int[] ids = Hanging();
                Press("Cancel");
                Press("Stop");
                Settle();
                Same(View.SetUp, shell.View, "page");
                Must(!ids.Any(IsRunning), "nothing may still run");
                Must(Directory.GetFiles(scratch, "cleaned.txt", SearchOption.AllDirectories).Length == 1, "the job must have been told to clear up");
            });
            Test("an update that a lost mod folder stops goes on without that mod", delegate
            {
                Open("installed update no-folder fail:choose_mod");
                Press("Update to MKW100 1.3.1");
                Settle();
                Shows("The update stopped", "The Retro Rewind folder is not complete.");
                Words("installed update no-folder");
                Press("Update without it");
                Settle();
                Shows("MKW100 is up to date.");
                Must(shell.Work.Log.All.Contains("\"editions\":[\"base\"]"), "options: " + shell.Work.Log.All);
            });
            Test("a WiiCompiled that is newer than this MKW100: the page leads to the update", delegate
            {
                Open("newer-wii");
                ShowsNot("Get WiiCompiled");
                Press("Update MKW100");
                if (repo != null) Answer(ShortcutQuestion, "No, thanks");
                Settle();
                Must(shell.Work.Log.All.Contains("\"editions\":[\"base\",\"rr\"]"), "what was chosen is updated: " + shell.Work.Log.All);
            });
            Test("an installation that fails on a new PC", delegate
            {
                Open("");
                Press("Install both, accepts their licences");
                Settle();
                Words("fail:retry");
                Press("Install");
                Settle();
                Shows("The installation stopped", "Nothing was lost.", "Another program is holding a file");
                ShowsNot("Previous version", "Your game still works");
                Press("Show details");
                Shows("[fake] Starting check in " + Accents, "a line of the error output: " + Accents);
                Press("Back");
                Same(View.SetUp, shell.View, "page");
            });
            Test("a job that hangs ends with everything it started", delegate
            {
                Open("installed hang");
                GoTo("Versions");
                Press("Update Item Fever");
                int[] ids = Hanging();
                Press("Cancel");
                Shows("Stop now?", "The game you have now stays as it is.");
                Press("Go on working");
                Press("Cancel");
                Escape();
                Press("Cancel");
                shell.MayClose();       // another question takes its place
                Wait(() => shell.IsAsking && Now.Contains("MKW100 is still working"), "the other question");
                Escape();
                Wait(() => !shell.IsBusy("close"), "the answer");
                Same(View.Working, shell.View, "page");
                Must(ids.All(IsRunning) && !shell.Work.Stopping && !host.Closed, "the job must still run");
                shell.ShowCrash(new InvalidOperationException("made up"));
                Press("Back");
                Same(View.Working, shell.View, "page after trouble with something else");
                GoTo("Help");
                Press("Copy report");
                Wait(() => !shell.IsBusy("report"), "the report");
                GoTo("Play");
                Press("Cancel");
                Press("Stop");
                Settle();
                Same(View.Ready, shell.View, "page");
                Shows("Stopped.", "stays as it is");
                Wait(() => !ids.Any(IsRunning), "the processes to be gone");
            });
            Test("closing the window while a job runs", delegate
            {
                Open("installed hang");
                Must(shell.MayClose(), "without a job it closes at once");
                GoTo("Versions");
                Press("Update Item Fever");
                int[] ids = Hanging();
                Must(!shell.MayClose(), "it must ask first");
                Wait(() => shell.IsAsking, "the question");
                Shows("MKW100 is still working");
                Press("Go on working");
                Wait(() => !shell.IsBusy("close"), "the answer");
                Must(!host.Closed && ids.All(IsRunning), "nothing may stop");
                shell.MayClose();
                Wait(() => shell.IsAsking, "the question");
                Press("Stop and close");
                Wait(() => host.Closed, "the window to close");
                Must(!ids.Any(IsRunning), "something was left behind");
                Settle();
            });
            Test("a job that ends while the window asks whether to close", delegate
            {
                Open("installed");
                GoTo("Versions");
                Environment.SetEnvironmentVariable("MKW100_FAKE_DELAY", "100");
                Press("Update Item Fever");
                Wait(() => shell.Work.Fraction > 0, "the job to begin");
                Environment.SetEnvironmentVariable("MKW100_FAKE_DELAY", "0");
                shell.MayClose();
                Wait(() => shell.IsAsking, "the question");
                Settle();
                Wait(() => !shell.IsBusy("close"), "the question to go");
                Must(!host.Closed, "nobody has pressed Stop and close");
                Shows("MKW100 is up to date.");
            });
            Test("stopped while the new game is copied", delegate
            {
                Open("installed hang-copy");
                GoTo("Versions");
                Press("Update Item Fever");
                Wait(() => shell.Work.Text == "Copying to the play folder", "the copy");
                Press("Cancel");
                Shows("Stop now?", "it may not start before you update or install it again");
                ShowsNot("stays as it is");
                Words("installed update");
                Press("Stop");
                Settle();
                Shows("Stopped while the new game was being copied.");
                Press("Close this note");
                Press("Update to MKW100 1.3.1");
                Settle();
                Same("1.3.1", shell.State.Find("base").Version, "version");
            });
            Test("event lines that are broken, and events after the end", delegate
            {
                Open("installed broken late");
                GoTo("Versions");
                Press("Update Item Fever");
                Settle();
                Same(View.Ready, shell.View, "page");
                Shows("MKW100 is up to date.");
                Must(shell.Work.Log.All.Contains("@mkw [1,2,3]"), "a broken line belongs to the details");
                Same(1.0, shell.Work.Fraction, "the bar");
            });
            Test("a job without a reason, and one that is called wrongly", delegate
            {
                Open("installed silent");
                GoTo("Versions");
                Press("Update Item Fever");
                Settle();
                Shows("The update stopped", "did not say why");
                Words("installed called-wrongly");
                Press("Try again");
                Settle();
                Shows("do not fit together");
            });
            Test("very much text at once does not stop the window", delegate
            {
                Open("installed flood");
                GoTo("Versions");
                var watch = Stopwatch.StartNew();
                double last = 0, longest = 0;
                var timer = new DispatcherTimer(DispatcherPriority.Input) { Interval = TimeSpan.FromMilliseconds(20) };
                timer.Tick += delegate { longest = Math.Max(longest, watch.Elapsed.TotalMilliseconds - last); last = watch.Elapsed.TotalMilliseconds; };
                Press("Update Item Fever");
                Wait(() => shell.View == View.Working, "the working page");
                Press("Show details");
                last = watch.Elapsed.TotalMilliseconds;
                timer.Start();
                Settle();
                timer.Stop();
                Same(View.Ready, shell.View, "page");
                Must(shell.Work.Log.Written > 20000, "lines: " + shell.Work.Log.Written);
                // A stop that a player notices takes several seconds. Slow PCs need up to 1.5 for one turn without anything being wrong.
                Must(longest < 3000, "the window did not answer for " + longest.ToString("0") + " ms");
            });
            Test("a state that can't be read, and trying again", delegate
            {
                Open("bad-state");
                Same(View.Trouble, shell.View, "page");
                Shows("MKW100 could not look at this PC", "gave no answer");
                Words("installed offline");
                Press("Try again");
                Settle();
                Same(View.Ready, shell.View, "page");
                ShowsNot("could not be reached");
                GoTo("Versions");
                Shows("GitHub could not be reached.");
            });
            Test("the report goes to the clipboard, or into a file", delegate
            {
                Open("installed");
                GoTo("Help");
                Press("Copy report");
                Wait(() => !shell.IsBusy("report"), "the report");
                Shows("Copied.");
                Must(host.Copied.Contains("A report with " + Accents), host.Copied);
                host.ClipboardInUse = true;
                host.SaveAs = Path.Combine(scratch, "report.txt");
                Press("Copy report");
                Wait(() => shell.IsAsking, "the question");
                Press("Save as file");
                Wait(() => !shell.IsBusy("report"), "the file");
                Shows("Saved as report.txt.");
                Must(File.ReadAllText(host.SaveAs).Contains(Accents), "the file");
                host.SaveAs = Path.Combine(scratch, @"no such folder\report.txt");
                Press("Save the report as a file");
                Wait(() => shell.IsAsking, "a word about the file");
                Shows("The report was not saved");
                Press("OK");
                Wait(() => !shell.IsBusy("report"), "the end");
            });
            Test("something nobody thought of ends on the error page", delegate
            {
                shell.Go("main", delegate { throw new InvalidOperationException("made up for the test"); });
                Settle();
                Shows("Something unexpected happened");
                host.ClipboardInUse = false;
                Press("Copy report");
                Wait(() => !shell.IsBusy("report"), "the report");
                Must(host.Copied.Contains("made up for the test"), host.Copied);
                Press("Try again");
                Settle();
                Same(View.Ready, shell.View, "page");
            });
            Test("the windows of the older scripts", Tools);
            Test("every control has a name, and each page one button for Enter", delegate
            {
                Open("installed update saved-race");
                foreach (string page in new[] { "Play", "Race", "Mii", "Gecko", "Versions", "Help" }) { if (page != "Play") GoTo(page); Names(page); }
                shell.GitFound = true;
                foreach (View view in new[] { View.SetUp, View.Get, View.Working }) { shell.Pose(view); Names(view.ToString()); }
                shell.Trouble = new Trouble { Headline = "x", Failure = new Failure { Title = "x", Hint = "x", Action = "get_wiicompiled" }, Log = new Log() };
                shell.Pose(View.Trouble);
                Names("Trouble");
                Task<int> open = shell.Ask("A question?", "x", "Yes", "No");
                Names("question");
                Press("No");
                Same(1, open.Result, "answer");
            });
        }

        void Fails(string action, string button)
        {
            Open("installed fail:" + action + (action == "previous" ? " game-broken" : ""));
            GoTo("Versions");
            Press("Update Item Fever");
            Settle();
            Same(View.Trouble, shell.View, "page");
            Shows("The update stopped", action == "previous" ? "The game may not start until this is done." : "Your game still works, nothing was lost.");
            Must(Find(button).IsDefault, "Enter must press \"" + button + "\"");
            int started = shell.Work.GetHashCode();
            Words("installed");
            if (action == "choose_wiicompiled") host.Folders.Enqueue(@"D:\New place\WiiCompiled");
            if (action == "choose_mod") host.Folders.Enqueue(@"D:\New place\Item Fever");
            if (action == "choose_game") host.Games.Enqueue(@"D:\My discs\European.wbfs");
            Press(button);
            if (action == "previous") { Shows("Go back to 1.2.1?"); Press("Go back"); }
            Settle();
            switch (action)
            {
                case "get_wiicompiled": Same(Places.WiiCompiled, host.Opened[0], "page"); Same(View.Trouble, shell.View, "page"); break;
                case "download_again":
                    Same(View.Get, shell.View, "page");
                    Press("Back");
                    Same(View.Ready, shell.View, "page");
                    break;
                case "choose_wiicompiled": Same(@"D:\New place\WiiCompiled", shell.Choice.WiiCompiled, "folder"); Same(View.Ready, shell.View, "page"); break;
                default: Same(View.Ready, shell.View, "page"); break;
            }
            if (action == "retry" || action == "close_game" || action == "free_space" || action == "install_tools" || action == "update" || action == "choose_mod" || action == "choose_game")
                Must(started != shell.Work.GetHashCode() && Now.Contains("MKW100 is up to date."), "it must have been done again:\n" + Now);
            if (action == "previous") Shows("MKW100 1.2.1 is back.");
            if (action == "choose_wiicompiled") Must(shell.Work.Log.All.Contains("\"wiicompiled\":\"D:\\\\New place"), "the update must be told: " + shell.Work.Log.All);
            if (action == "choose_mod") Must(shell.Work.Log.All.Contains("\"if\":\"D:\\\\New place"), "the update must be told: " + shell.Work.Log.All);
            if (action == "choose_mod") Same(@"D:\New place\Item Fever", shell.Choice.Folders["if"].Folder, "folder");
        }

        void Escape()
        {
            // A key needs a window; this kind (HWND_MESSAGE) is never on the screen.
            using (var keys = new HwndSource(new HwndSourceParameters("keys", 1, 1) { WindowStyle = 0, ParentWindow = new IntPtr(-3) }))
                shell.Root.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, keys, 0, Key.Escape) { RoutedEvent = Keyboard.PreviewKeyDownEvent });
            Pump.Once();
            Lay();
        }

        int[] Hanging()
        {
            Match found = null;
            Wait(delegate { found = Regex.Match(shell.Work.Log.All, @"hanging: (\d+) (\d+)"); return found.Success; }, "the job to hang");
            var ids = new[] { int.Parse(found.Groups[1].Value), int.Parse(found.Groups[2].Value) };
            Must(ids.All(IsRunning), "both processes must run");
            return ids;
        }

        static bool IsRunning(int id)
        {
            try { using (Process one = Process.GetProcessById(id)) return !one.HasExited; }
            catch (ArgumentException) { return false; }
        }

        void Tools()
        {
            string folder = Path.Combine(scratch, "tools [1] it's");
            Directory.CreateDirectory(folder);
            var bom = new UTF8Encoding(true);
            Action<string, string> put = (name, text) => File.WriteAllText(Path.Combine(folder, name), text, bom);
            Open("installed");
            shell.ToolFolder = folder;
            GoTo("Race");
            put("start-race.ps1", "Write-Host 'The game is not there: " + Accents + "'; Write-Host 'Run Install-MKW100.cmd first.'; exit 1");
            Press("Choose a race");
            Wait(() => !shell.IsBusy("Race"), "the script");
            Shows("That did not work", "The game is not there: " + Accents);
            put("start-race.ps1", "$ErrorActionPreference = 'Stop'\r\nthrow 'A short reason.'");
            Press("Choose a race");
            Wait(() => !shell.IsBusy("Race"), "the script");
            Shows("A short reason.");
            ShowsNot("CategoryInfo", "start-race.ps1", "The game is not there");
            put("start-race.ps1", "cmd /c exit 5\r\nWrite-Host 'done'");
            Press("Choose a race");
            Wait(() => !shell.IsBusy("Race"), "the script");
            ShowsNot("That did not work");
            GoTo("Mii");
            Press("Choose a Mii");
            Wait(() => !shell.IsBusy("Mii"), "the script");
            Shows("A part of the MKW100 folder is missing: my-mii.ps1");

            GoTo("Gecko");
            put("pick-gecko-codes.ps1", "param([switch]$NoBuild) if (!$NoBuild) { exit 9 }; exit 0");
            Press("Choose codes");
            Wait(() => !shell.IsBusy("Gecko"), "the script");
            Settle();
            Same("Gecko", shell.PageName, "closing the code window changes nothing");
            put("pick-gecko-codes.ps1", "param([switch]$NoBuild) Write-Host \"Picked codes: C:\\x\"; exit 0");
            Press("Choose codes");
            Wait(() => shell.View == View.Working, "the installation");
            Settle();
            Shows("Gecko codes is ready.");
            Must(shell.Work.Log.All.Contains("\"editions\":[\"gecko\"]") && shell.Work.Log.All.Contains("my-codes.txt"), shell.Work.Log.All);
        }

        void Names(string page)
        {
            Lay();
            foreach (Control one in Ui.All<Control>(shell.Root))
            {
                if (one is ButtonBase || one is TextBox || one is ProgressBar) Must(AutomationProperties.GetName(one).Length > 0, page + ": a control without a name: " + one);
                if (one is ButtonBase) Must(one.Focusable && one.IsTabStop, page + ": Tab does not reach " + AutomationProperties.GetName(one));
            }
            string[] main = Ui.All<Button>(shell.Root).Where(b => b.IsDefault && b.IsEnabled).Select(AutomationProperties.GetName).ToArray();
            Must(main.Length == 1 || page == "Working", page + ": buttons for Enter: " + string.Join(", ", main));
        }
    }
}
