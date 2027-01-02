using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security;
using System.Text;

namespace Mkw100.Window
{
    // What can be said about a folder that the player wants for MKW100.
    sealed class Target
    {
        public string Folder;
        public bool Existing;       // it is an MKW100 folder already
        public bool Unfinished;     // only the rest of a download that stopped
        public string Problem;      // null: can be used
        public string Suggestion;   // a folder inside that can be used
        public double? FreeGb;
        public readonly List<string> Warnings = new List<string>();
    }

    // Folders on the disk. Everything here may take a moment: never call it on the window's own thread.
    static class Places
    {
        public const string Website = "https://github.com/vinichenzo279-wq/mkw100";
        public const string WiiCompiled = "https://github.com/TeamWheelWizard/WheelWizard/releases/latest";     // it installs WiiCompiled; that one's own program does nothing when a player starts it
        public const string UsualFolder = @"C:\MKW100";
        public const double DownloadNeedsGb = 5;

        // Tests put their own in place.
        public static string Repository = Website;
        public static string SettingsFile = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), @"MKW100\window.json");
        // Windows is asked each time, as it can be moved and is often in OneDrive. "" when there is none.
        public static Func<string> Desktop = () => Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);

        public static bool IsMkw100(string folder)
        {
            return !string.IsNullOrEmpty(folder) && File.Exists(Path.Combine(folder, "Install-MKW100.ps1"))
                && File.Exists(Path.Combine(folder, "Build-MKW100.ps1"));
        }

        // Folders from before 1.3 have no scripts for this window.
        public static bool HasWindow(string folder)
        {
            return File.Exists(JobScript(folder)) && File.Exists(BuildScript(folder));
        }

        public static string JobScript(string folder) { return Path.Combine(folder, @"scripts\mkw100\window.ps1"); }
        public static string BuildScript(string folder) { return Path.Combine(folder, @"scripts\mkw100\build-window.ps1"); }

        // The MKW100 folder that the program is in, or the one right beside it.
        public static string Find(string programFolder)
        {
            for (var at = new DirectoryInfo(programFolder); at != null; at = at.Parent)
                if (IsMkw100(at.FullName)) return at.FullName;
            string beside = Path.Combine(programFolder, "mkw100");
            return IsMkw100(beside) ? new DirectoryInfo(beside).FullName : null;
        }

        // The folder from last time, or null when the file is missing or unreadable, or the folder is gone.
        public static string Remembered()
        {
            try
            {
                string folder = Kept("folder");
                return folder != null && Path.IsPathRooted(folder) && IsMkw100(folder) ? folder : null;
            }
            catch (Exception e) { if (!IsDiskTrouble(e)) throw; return null; }
        }

        public static void Remember(string folder) { Keep("folder", folder); }

        // The crashes whose note was closed. Several, because there can be more than one MKW100 folder on a PC.
        public static List<string> SeenCrashes()
        {
            try { return (Kept("seen_crash") ?? "").Split(new[] { '|' }, StringSplitOptions.RemoveEmptyEntries).ToList(); }
            catch (Exception e) { if (!IsDiskTrouble(e)) throw; return new List<string>(); }
        }

        public static void SawCrash(string id)
        {
            List<string> all = SeenCrashes();
            all.Remove(id);
            all.Add(id);
            Keep("seen_crash", string.Join("|", all.Skip(all.Count - 20)));
        }

        static string Kept(string name) { return Json.Text(Json.Read(File.ReadAllText(SettingsFile, Encoding.UTF8)), name); }

        // Not being able to remember something is no reason to stop: the player is asked again next time.
        static void Keep(string name, string value)
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(SettingsFile));
                var all = File.Exists(SettingsFile) ? Json.Read(File.ReadAllText(SettingsFile, Encoding.UTF8)) : null;
                if (all == null) all = new Dictionary<string, object>();
                all[name] = value;
                File.WriteAllText(SettingsFile, Json.Write(all), new UTF8Encoding(false));
            }
            catch (Exception e) { if (!IsDiskTrouble(e)) throw; }
        }

        public static bool IsDiskTrouble(Exception e)
        {
            return e is IOException || e is UnauthorizedAccessException || e is SecurityException || e is ArgumentException || e is NotSupportedException;
        }

        public static Target CheckTarget(string wanted)
        {
            var target = new Target { Folder = (wanted ?? "").Trim().Trim('"') };
            try
            {
                if (target.Folder.Length == 0 || !Path.IsPathRooted(target.Folder)) { target.Problem = "Choose a folder for MKW100."; return target; }
                string folder = Path.GetFullPath(target.Folder);
                string root = Path.GetPathRoot(folder);
                if (folder.Length > root.Length) folder = folder.TrimEnd('\\', '/');
                target.Folder = folder;
                if (IsMkw100(folder)) { target.Existing = true; AddWarnings(target); return target; }
                if (File.Exists(folder)) { target.Problem = "That is a file, not a folder."; return target; }
                bool isRoot = folder.Length <= root.Length;
                if (!Directory.Exists(root)) { target.Problem = "The drive of this folder is not there."; return target; }
                string[] inside = Directory.Exists(folder) ? Directory.GetFileSystemEntries(folder) : new string[0];
                if (inside.Length == 1 && Path.GetFileName(inside[0]).Equals(".git", StringComparison.OrdinalIgnoreCase) && IsOurDownload(folder)) target.Unfinished = true;
                else if (inside.Length > 0 || isRoot)
                {
                    target.Problem = "This folder is not empty. MKW100 needs a folder of its own.";
                    string own = Path.Combine(folder, "MKW100");
                    if (!File.Exists(own) && (!Directory.Exists(own) || IsMkw100(own) || Directory.GetFileSystemEntries(own).Length == 0)) target.Suggestion = own;
                }
                AddWarnings(target);
            }
            catch (Exception e)
            {
                if (!IsDiskTrouble(e)) throw;
                target.Problem = "Windows does not let MKW100 use this folder.";
            }
            return target;
        }

        // This folder, or the first of its name with a number that nothing is in yet.
        public static string FreeFolder(string usual)
        {
            for (int i = 1; i < 10; i++)
            {
                string folder = usual + (i == 1 ? "" : "-" + i);
                Target target = CheckTarget(folder);
                if (target.Problem == null && !target.Existing) return folder;
            }
            return usual;
        }

        static bool IsOurDownload(string folder)
        {
            string settings = Path.Combine(folder, @".git\config");
            return File.Exists(settings) && File.ReadAllText(settings).IndexOf(Repository, StringComparison.OrdinalIgnoreCase) >= 0;
        }

        static void AddWarnings(Target target)
        {
            string root = Path.GetPathRoot(target.Folder);
            bool network = root.StartsWith(@"\\", StringComparison.Ordinal);
            if (!network)
            {
                try
                {
                    var drive = new DriveInfo(root);
                    network = drive.DriveType == DriveType.Network;
                    target.FreeGb = drive.AvailableFreeSpace / 1073741824.0;
                }
                catch (Exception e) { if (!IsDiskTrouble(e)) throw; }
            }
            if (target.FreeGb < DownloadNeedsGb && !target.Existing)
                target.Warnings.Add("Only " + Texts.Gigabytes(target.FreeGb.Value) + " are free on drive " + root.Substring(0, 1) + ". MKW100 needs about " + DownloadNeedsGb + " GB.");
            if (IsInOneDrive(target.Folder)) target.Warnings.Add("This folder is in OneDrive, which would upload thousands of files. A folder outside OneDrive is better.");
            if (network) target.Warnings.Add("This folder is on the network, where building is slow and may fail. A folder on this PC is better.");
        }

        internal static bool IsInOneDrive(string folder)
        {
            foreach (string name in new[] { "OneDrive", "OneDriveConsumer", "OneDriveCommercial" })
            {
                string place = Environment.GetEnvironmentVariable(name);
                if (!string.IsNullOrEmpty(place) && (folder + "\\").StartsWith(place.TrimEnd('\\') + "\\", StringComparison.OrdinalIgnoreCase)) return true;
            }
            return folder.Split('\\').Any(part => part.Equals("OneDrive", StringComparison.OrdinalIgnoreCase)
                || part.StartsWith("OneDrive - ", StringComparison.OrdinalIgnoreCase));
        }

        // A program that was installed a moment ago is not in this process's PATH yet, so Windows' own and the usual folders count as well.
        public static string FindGit()
        {
            return FindProgram("git.exe", @"%ProgramW6432%\Git\cmd", @"%ProgramFiles%\Git\cmd", @"%ProgramFiles(x86)%\Git\cmd", @"%LOCALAPPDATA%\Programs\Git\cmd");
        }

        public static string FindWinget() { return FindProgram("winget.exe", @"%LOCALAPPDATA%\Microsoft\WindowsApps"); }

        static string FindProgram(string name, params string[] usual)
        {
            var folders = new[] { EnvironmentVariableTarget.Process, EnvironmentVariableTarget.Machine, EnvironmentVariableTarget.User }
                .SelectMany(of => (Environment.GetEnvironmentVariable("PATH", of) ?? "").Split(';')).Concat(usual).Select(f => Environment.ExpandEnvironmentVariables(f));
            foreach (string folder in folders)
            {
                string place = folder.Trim().Trim('"');
                if (place.Length == 0 || place.IndexOfAny(Path.GetInvalidPathChars()) >= 0 || !Path.IsPathRooted(place)) continue;
                string file = Path.Combine(place, name);
                if (File.Exists(file)) return file;
            }
            return null;
        }
    }
}
