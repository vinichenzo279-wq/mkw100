using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

namespace Mkw100.Window
{
    // The shortcut, always on a made-up desktop: a folder of these tests.
    sealed partial class SelfTest
    {
        const string ShortcutQuestion = "Do you want MKW100 on your desktop?";

        string NewDesktop(string name)
        {
            string folder = Path.Combine(scratch, "desktop " + name);
            Directory.CreateDirectory(folder);
            Places.Desktop = () => folder;
            return folder;
        }

        // An MKW100 folder whose MKW100.cmd only writes down how it was called.
        string NewFolder(string name)
        {
            string folder = Path.Combine(scratch, name);
            PutScript(folder, File.ReadAllText(fake));
            Directory.CreateDirectory(Path.Combine(folder, "window"));
            File.WriteAllText(Path.Combine(folder, "MKW100.cmd"), "@>\"%~dp0called.txt\" echo %~1 in \"%CD%\"\r\n");
            File.WriteAllText(Path.Combine(folder, @"window\mkw100.ico"), "");
            return folder;
        }

        static string[] Files(string folder) { return Directory.GetFileSystemEntries(folder).Select(Path.GetFileName).OrderBy(n => n, StringComparer.Ordinal).ToArray(); }

        // What the page does with it is waited for the same way here.
        static T Result<T>(System.Threading.Tasks.Task<T> task) { Wait(() => task.IsCompleted, "the shortcut"); return task.GetAwaiter().GetResult(); }

        void ShortcutAlone()
        {
            Test("no test reaches the real desktop", delegate
            {
                string real = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
                Must(Places.Desktop().StartsWith(scratch, StringComparison.OrdinalIgnoreCase) && (real.Length == 0 || !scratch.StartsWith(real + "\\", StringComparison.OrdinalIgnoreCase)), Places.Desktop());
            });
            foreach (string name in new[] { "plain", "two words", "a [1] b", "it's `here`", "a & b (c) %x% ! ^", Accents })
                Test("a shortcut to a folder called " + name, delegate
                {
                    string folder = NewFolder(@"short\" + name), desktop = NewDesktop(name.Length > 20 ? "long" : name);
                    Must(Shortcut.IsPossible(folder) && Result(Shortcut.Find(folder)) == null, "there is none yet");
                    Same("MKW100", Result(Shortcut.Make(folder)), "its name");
                    string file = Path.Combine(desktop, "MKW100.lnk");
                    Same(file, Result(Shortcut.Find(folder)), "it is found again");
                    Same(string.Join("\n", Path.Combine(folder, "MKW100.cmd"), "--shortcut", folder, Path.Combine(folder, @"window\mkw100.ico") + ",0", 7), Result(Shortcut.Read(file)), "what is in it");
                    // What a double-click starts, without the window that would belong to it.
                    string[] says = Result(Shortcut.Read(file)).Split('\n');
                    int? code = null;
                    new ChildProcess(says[0], new[] { says[1] }, says[2], null, true, line => { }, (ended, problem) => code = problem == null ? ended : -1).Start();
                    Wait(() => code.HasValue, "MKW100.cmd");
                    Must(code == 0 && File.Exists(Path.Combine(folder, "called.txt")), "it does not lead to MKW100.cmd: " + code);
                    Must(File.ReadAllText(Path.Combine(folder, "called.txt")).StartsWith("--shortcut in "), File.ReadAllText(Path.Combine(folder, "called.txt")));
                });
            Test("a shortcut that is there already", delegate
            {
                string one = NewFolder(@"short\one"), two = NewFolder(@"short\two"), desktop = NewDesktop("used");
                File.WriteAllText(Path.Combine(desktop, "broken.lnk"), "no shortcut at all");
                File.WriteAllText(Path.Combine(desktop, "MKW100.lnk"), "no shortcut at all");
                Same("MKW100 (2)", Result(Shortcut.Make(one)), "a file that is something else stays");
                Same("no shortcut at all", File.ReadAllText(Path.Combine(desktop, "MKW100.lnk")), "that file");
                File.Delete(Path.Combine(desktop, "MKW100.lnk"));
                File.Move(Path.Combine(desktop, "MKW100 (2).lnk"), Path.Combine(desktop, "My races.lnk"));
                Same(Path.Combine(desktop, "My races.lnk"), Result(Shortcut.Find(one)), "under another name");
                Same("My races", Result(Shortcut.Make(one)), "the same one is made anew, and not a second");
                Same("MKW100", Result(Shortcut.Make(two)), "a second MKW100 folder gets its own");
                File.Move(Path.Combine(desktop, "My races.lnk"), Path.Combine(desktop, "x.txt"));
                Same("MKW100 (2)", Result(Shortcut.Make(one)), "and the one of the other folder stays");
                Same("MKW100 (2).lnk|MKW100.lnk|broken.lnk|x.txt", string.Join("|", Files(desktop)), "the desktop");
                // The folder was moved: the one that leads nowhere is the one to replace.
                string moved = Path.Combine(scratch, @"short\two moved");
                Directory.Move(two, moved);
                Same(null, Result(Shortcut.Find(moved)), "the old one does not lead here");
                Same("MKW100", Result(Shortcut.Make(moved)), "its name");
                Must(Result(Shortcut.Read(Path.Combine(desktop, "MKW100.lnk"))).StartsWith(Path.Combine(moved, "MKW100.cmd")), "it must lead to the new place");
            });
            Test("after the first installation the window asks once", delegate
            {
                string folder = NewFolder(@"short\first [1] " + Accents), desktop = NewDesktop("first");
                Open("", folder);
                Press("Install both, accepts their licences");
                Settle();
                Must(!shell.IsAsking, "programs are no installation of the game");
                Press("Install");
                Settle();
                Answer(ShortcutQuestion, "Yes, make a shortcut");
                Wait(() => !shell.IsBusy("shortcut"), "the shortcut");
                Shows("MKW100 1.3 is ready.", "The shortcut MKW100 is on your desktop.");
                Same("MKW100.lnk", string.Join("|", Files(desktop)), "the desktop");
                GoTo("Versions");
                host.Folders.Enqueue(@"D:\Item Fever");
                Press("Install Item Fever");
                Answer("Install Item Fever?", "Install");
                NoShortcutQuestion();
                Shows("Item Fever is ready.");
            });
            Test("whoever says no, or has one already, is not asked", delegate
            {
                string folder = NewFolder(@"short\no"), desktop = NewDesktop("no");
                FirstInstallation(folder);
                Answer(ShortcutQuestion, "No, thanks");
                Wait(() => !shell.IsBusy("shortcut"), "the answer");
                Same(0, Files(desktop).Length, "files on the desktop");
                Words("update");
                shell.Go("main", () => shell.Update(null));
                NoShortcutQuestion();
                Shows("MKW100 is up to date.");

                // The button under Help, and with that one there is nothing to ask for the next folder in the same place.
                GoTo("Help");
                Press("Make a shortcut on the desktop");
                Wait(() => !shell.IsBusy("shortcut"), "the shortcut");
                Shows("Done. The shortcut MKW100 is on your desktop.");
                Press("Make a shortcut on the desktop");
                Wait(() => !shell.IsBusy("shortcut"), "the shortcut");
                Same("MKW100.lnk", string.Join("|", Files(desktop)), "the desktop");
                GoTo("Play");
                GoTo("Help");
                ShowsNot("is on your desktop.");
                FirstInstallation(folder);
                NoShortcutQuestion();

                // No MKW100.cmd, or no desktop: nothing to offer.
                File.Delete(Path.Combine(desktop, "MKW100.lnk"));
                Places.Desktop = () => "";
                FirstInstallation(folder);
                NoShortcutQuestion();
                Places.Desktop = () => desktop;
                File.Delete(Path.Combine(folder, "MKW100.cmd"));
                FirstInstallation(folder);
                NoShortcutQuestion();
            });
            Test("a desktop that Windows does not let us write to", delegate
            {
                string folder = NewFolder(@"short\locked");
                NewDesktop("locked");
                Places.Desktop = () => Path.Combine(scratch, @"desktop locked\gone\for good");
                FirstInstallation(folder);
                Answer(ShortcutQuestion, "Yes, make a shortcut");
                Answer("The shortcut was not made", "OK");
                Wait(() => !shell.IsBusy("shortcut"), "the end");
                Same(View.Ready, shell.View, "page");
                ShowsNot("is on your desktop.");
                Places.Desktop = () => "";
                GoTo("Help");
                Press("Make a shortcut on the desktop");
                Wait(() => shell.IsAsking, "the reason");
                Shows("The shortcut was not made", "The desktop folder was not found.");
                Press("OK");
                Wait(() => !shell.IsBusy("shortcut"), "the end");
            });
            Test("an installation that needed a newer MKW100 is a first one too", delegate
            {
                string folder = NewFolder(@"short\newer"), desktop = NewDesktop("newer");
                Open("newer-wii", folder);
                Press("Update MKW100");
                Answer(ShortcutQuestion, "Yes, make a shortcut");
                Settle();
                Same("MKW100.lnk", string.Join("|", Files(desktop)), "the desktop");
            });
        }

        void FirstInstallation(string folder)
        {
            Open("", folder);
            Press("Install both, accepts their licences");
            Settle();
            Press("Install");
            Settle();
            Same(View.Ready, shell.View, "page");
        }

        void NoShortcutQuestion()
        {
            Settle();
            Wait(() => !shell.IsBusy("shortcut") || shell.IsAsking, "the look at the desktop");
            Must(!shell.IsAsking, "it must not ask:\n" + Now);
        }
    }
}
