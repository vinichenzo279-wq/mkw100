using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Mkw100.Window
{
    // The shortcut to MKW100 on the desktop. It starts MKW100.cmd of its folder and not the program, whose place is another one
    // after every update; the picture is the file in window\ for the same reason.
    static class Shortcut
    {
        const string Name = "MKW100";
        const int Minimised = 7;        // what "Run: Minimised" in its properties is: the black window of MKW100.cmd stays out of the way
        const uint AsWritten = 4;
        const int Longest = 1024;

        static string Starter(string repo) { return Path.Combine(repo, "MKW100.cmd"); }

        // Only a folder that has MKW100.cmd can get one.
        public static bool IsPossible(string repo) { return !string.IsNullOrEmpty(repo) && File.Exists(Starter(repo)); }

        // The file of the one that is there already, whatever the player has called it. Null: there is none.
        public static Task<string> Find(string repo) { return OnItsThread(() => FindHere(Places.Desktop(), repo)); }

        // Makes it, or makes the one that is there anew, and gives the name of its file.
        public static Task<string> Make(string repo)
        {
            return OnItsThread(delegate
            {
                string desktop = Places.Desktop();
                if (string.IsNullOrEmpty(desktop)) throw new DirectoryNotFoundException("The desktop folder was not found.");
                string file = FindHere(desktop, repo) ?? FreeName(desktop);
                var link = (IShellLink)new ShellLink();
                try
                {
                    link.SetPath(Starter(repo));
                    link.SetArguments("--shortcut");
                    link.SetWorkingDirectory(repo);
                    link.SetDescription("Play, install and update MKW100");
                    link.SetIconLocation(Path.Combine(repo, @"window\mkw100.ico"), 0);
                    link.SetShowCmd(Minimised);
                    ((IPersistFile)link).Save(file, true);
                }
                finally { Marshal.FinalReleaseComObject(link); }
                return Path.GetFileNameWithoutExtension(file);
            });
        }

        public static bool IsTrouble(Exception e) { return Places.IsDiskTrouble(e) || e is COMException; }

        static string FindHere(string desktop, string repo)
        {
            if (string.IsNullOrEmpty(desktop) || !Directory.Exists(desktop)) return null;
            foreach (string file in Directory.GetFiles(desktop, "*.lnk"))
                if (string.Equals(Target(file), Starter(repo), StringComparison.OrdinalIgnoreCase)) return file;
            return null;
        }

        // MKW100.lnk, unless that one leads to something else that is still there, such as a second MKW100 folder.
        static string FreeName(string desktop)
        {
            for (int i = 1; ; i++)
            {
                string file = Path.Combine(desktop, Name + (i == 1 ? "" : " (" + i + ")") + ".lnk");
                if (!File.Exists(file) && !Directory.Exists(file)) return file;
                if (IsDead(Target(file))) return file;
            }
        }

        // It led to an MKW100 folder that is gone. On a drive that is not connected it may come back.
        static bool IsDead(string target)
        {
            return !string.IsNullOrEmpty(target) && Path.IsPathRooted(target) && Path.GetFileName(target).Equals("MKW100.cmd", StringComparison.OrdinalIgnoreCase)
                && !File.Exists(target) && Directory.Exists(Path.GetPathRoot(target));
        }

        // Where one leads to, or null when that can't be read.
        static string Target(string file)
        {
            var link = (IShellLink)new ShellLink();
            try
            {
                ((IPersistFile)link).Load(file, 0);
                var path = new StringBuilder(Longest);
                link.GetPath(path, path.Capacity, IntPtr.Zero, AsWritten);
                return path.ToString();
            }
            catch (Exception e) { if (!IsTrouble(e)) throw; return null; }
            finally { Marshal.FinalReleaseComObject(link); }
        }

        // For tests: everything that is written in one, a line each.
        internal static Task<string> Read(string file)
        {
            return OnItsThread(delegate
            {
                var link = (IShellLink)new ShellLink();
                try
                {
                    ((IPersistFile)link).Load(file, 0);
                    StringBuilder path = new StringBuilder(Longest), arguments = new StringBuilder(Longest), folder = new StringBuilder(Longest), icon = new StringBuilder(Longest);
                    int show, number;
                    link.GetPath(path, path.Capacity, IntPtr.Zero, AsWritten);
                    link.GetArguments(arguments, arguments.Capacity);
                    link.GetWorkingDirectory(folder, folder.Capacity);
                    link.GetIconLocation(icon, icon.Capacity, out number);
                    link.GetShowCmd(out show);
                    return string.Join("\n", path, arguments, folder, icon + "," + number, show);
                }
                finally { Marshal.FinalReleaseComObject(link); }
            });
        }

        // These parts of Windows want a thread like the window's, and a desktop in OneDrive may take its time.
        static Task<string> OnItsThread(Func<string> work)
        {
            var done = new TaskCompletionSource<string>();
            var thread = new Thread(delegate()
            {
                try { done.SetResult(work()); }
                catch (Exception e) { done.SetException(e); }
            }) { IsBackground = true, Name = "shortcut" };
            thread.SetApartmentState(ApartmentState.STA);
            thread.Start();
            return done.Task;
        }

        [ComImport, Guid("00021401-0000-0000-C000-000000000046")]
        class ShellLink { }

        // Both in the order of Windows' own tables. With these, and not with WScript.Shell, letters of every language are right.
        [ComImport, Guid("000214F9-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IShellLink
        {
            void GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder path, int size, IntPtr found, uint how);
            void GetIDList(out IntPtr list);
            void SetIDList(IntPtr list);
            void GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder text, int size);
            void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string text);
            void GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder folder, int size);
            void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string folder);
            void GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder arguments, int size);
            void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string arguments);
            void GetHotkey(out short key);
            void SetHotkey(short key);
            void GetShowCmd(out int show);
            void SetShowCmd(int show);
            void GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder file, int size, out int number);
            void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string file, int number);
            void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string path, uint reserved);
            void Resolve(IntPtr window, uint how);
            void SetPath([MarshalAs(UnmanagedType.LPWStr)] string path);
        }

        [ComImport, Guid("0000010B-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IPersistFile
        {
            void GetClassID(out Guid kind);
            [PreserveSig] int IsDirty();
            void Load([MarshalAs(UnmanagedType.LPWStr)] string file, uint mode);
            void Save([MarshalAs(UnmanagedType.LPWStr)] string file, [MarshalAs(UnmanagedType.Bool)] bool remember);
            void SaveCompleted([MarshalAs(UnmanagedType.LPWStr)] string file);
            void GetCurFile([MarshalAs(UnmanagedType.LPWStr)] out string file);
        }
    }
}
