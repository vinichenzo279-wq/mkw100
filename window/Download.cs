using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

namespace Mkw100.Window
{
    // Gets the MKW100 folder with git, for the program that was downloaded alone. The folder's own scripts do everything
    // after that.
    sealed class Download
    {
        readonly string git, folder;
        readonly bool existing;
        readonly Work work;
        readonly Action<Action> post;
        readonly List<string> said = new List<string>();
        readonly object gate = new object();
        ChildProcess running;
        bool cancelled, ours;       // ours: the folder was empty, so what stays of a stopped download may go
        List<string> brought = new List<string>();      // the names that the download puts into the folder

        public Action Changed = delegate { };

        public Download(string git, Target target, Work work, Action<Action> post)
        {
            this.git = git;
            this.work = work;
            this.post = post;
            folder = target.Folder;
            existing = target.Existing;
            work.SetSteps(new[]
            {
                new WorkStep("get", existing ? "Bring the folder up to date" : "Download MKW100"),
                new WorkStep("library", "Download the graphics library"), new WorkStep("window", "Open the folder's own window")
            });
        }

        public bool Running
        {
            get
            {
                ChildProcess now;
                lock (gate) now = running;
                return now != null && now.Running;
            }
        }

        public void Cancel()
        {
            lock (gate)
            {
                cancelled = true;
                if (running != null) running.Kill();
            }
            work.Stopping = true;
            Changed();
        }

        public async Task<JobResult> Run()
        {
            Failure failure = null;
            try { failure = await (existing ? BringUpToDate() : Clone()); }
            catch (Exception e)
            {
                if (!Places.IsDiskTrouble(e) && !(e is Win32Exception)) throw;
                failure = NoAccess();
            }
            if (ours && (failure != null || cancelled)) await Task.Run(() => RemoveOurs());
            return new JobResult { Ok = failure == null && !cancelled, Cancelled = cancelled, Failure = cancelled ? null : failure };
        }

        static Failure NoAccess()
        {
            return new Failure { Id = "no-access", Title = "Windows does not let MKW100 write to this folder.", Hint = "Go back and choose another folder.", Action = "none" };
        }

        async Task<Failure> Clone()
        {
            await Task.Run(delegate
            {
                Target now = Places.CheckTarget(folder);
                if (now.Problem != null || now.Existing) throw new IOException();   // it changed since the player saw it
                if (now.Unfinished) Remove(Path.Combine(folder, ".git"));
                Directory.CreateDirectory(folder);
                ours = true;
                string test = Path.Combine(folder, "mkw100-test.tmp");              // git's own words for this are hard to read
                File.WriteAllText(test, "");
                File.Delete(test);
            });
            Begin("get", 0.01, "Downloading MKW100");
            // Not "git clone": when that fails, it deletes all that is in the folder by then, also what the player put there.
            if (await Git(0.01, 0.02, "Downloading MKW100", "init", "--quiet", "--", folder) != 0
                || await Git(0.01, 0.02, "Downloading MKW100", "-C", folder, "remote", "add", "origin", Places.Repository) != 0
                || await Git(0.02, 0.57, "Downloading MKW100", "-C", folder, "fetch", "--progress", "origin", "main") != 0) return WhyNot();
            List<string> names = await Names();
            brought = await Task.Run(() => names.Where(name => !File.Exists(Path.Combine(folder, name)) && !Directory.Exists(Path.Combine(folder, name))).ToList());
            if (await Git(0.57, 0.60, "Unpacking MKW100", "-C", folder, "checkout", "--progress", "-B", "main", "--track", "origin/main") != 0) return WhyNot();
            return await Library();
        }

        async Task<List<string>> Names()
        {
            var names = new List<string>();
            var end = new TaskCompletionSource<int>();
            new ChildProcess(git, new[] { "-C", folder, "ls-tree", "--name-only", "origin/main" }, null, null, true, line => { lock (names) names.Add(line); }, (code, problem) => end.TrySetResult(code)).Start();
            int ended = await end.Task;
            lock (names) return ended == 0 ? names.Where(name => name.Length > 0 && name.IndexOfAny(Path.GetInvalidFileNameChars()) < 0 && name != "." && name != "..").ToList() : new List<string>();
        }

        async Task<Failure> Library()
        {
            Begin("library", 0.62, "Downloading the graphics library");
            if (await Git(0.62, 0.93, "Downloading the graphics library", "-C", folder, "submodule", "update", "--init", "--progress") != 0) return WhyNot();
            return null;
        }

        // A folder from before 1.3. Git itself refuses when files were changed by hand.
        async Task<Failure> BringUpToDate()
        {
            Begin("get", 0.02, "Looking at the folder");
            // Without this, git would take a folder further up that has one.
            if (!await Task.Run(() => Directory.Exists(Path.Combine(folder, ".git")) || File.Exists(Path.Combine(folder, ".git"))))
                return new Failure { Id = "zip", Title = "This MKW100 folder can't update itself, because it was downloaded as a ZIP.",
                    Hint = "Get MKW100 once more in a new folder, then copy play\\UserData\\NAND from this one to the same place there to keep your saves.", Action = "download_again" };
            if (await Git(0.02, 0.5, "Downloading the newest version", "-C", folder, "fetch", "--progress", "origin", "main") != 0) return WhyNot();
            if (await Git(0.5, 0.55, "Changing to the newest version", "-C", folder, "checkout", "--quiet", "main") != 0
                || await Git(0.55, 0.6, "Changing to the newest version", "-C", folder, "merge", "--ff-only", "origin/main") != 0)
                return cancelled ? null : new Failure { Id = "not-updated", Title = "This MKW100 folder could not be brought up to date.", Hint = "Files in it were probably changed by hand. Go back and choose another folder for a fresh MKW100; this one stays as it is.", Action = "none" };
            return await Library();
        }

        void Begin(string step, double fraction, string text)
        {
            work.Begin(step);
            work.Progress(fraction, text, null);
            Changed();
        }

        async Task<int> Git(double from, double to, string text, params string[] arguments)
        {
            if (cancelled) return -1;
            lock (said) said.Clear();
            var end = new TaskCompletionSource<int>();
            // The last two end a download whose connection is dead.
            var environment = new Dictionary<string, string> { { "GIT_TERMINAL_PROMPT", "0" }, { "GCM_INTERACTIVE", "never" }, { "LC_ALL", "C" },
                { "GIT_HTTP_LOW_SPEED_LIMIT", "500" }, { "GIT_HTTP_LOW_SPEED_TIME", "60" } };
            var child = new ChildProcess(git, arguments, null, environment, true, line => post(delegate { Said(line, from, to, text); }),
                (code, problem) => { if (problem != null) lock (said) said.Add(problem); end.TrySetResult(problem == null ? code : -1); });
            lock (gate) { if (cancelled) return -1; running = child; }
            child.Start();
            int ended = await end.Task;
            lock (gate) running = null;
            return cancelled ? -1 : ended;
        }

        static readonly Regex Percent = new Regex(@"^(?:remote: )?(Receiving objects|Resolving deltas|Updating files):\s+(\d+)%(?:.*,\s*([\d.]+ [KMG]iB))?", RegexOptions.Compiled);

        void Said(string line, double from, double to, string text)
        {
            Match found = Percent.Match(line);
            if (!found.Success)
            {
                if (line.Trim().Length == 0) return;
                lock (said) said.Add(line.Trim());
                work.Log.Add(line);
                Changed();
                return;
            }
            // Getting the files takes nearly all the time; unpacking them the rest.
            double part = double.Parse(found.Groups[2].Value) / 100;
            part = found.Groups[1].Value[0] == 'R' && found.Groups[1].Value[2] == 'c' ? part * 0.85 : found.Groups[1].Value[0] == 'R' ? 0.85 + part * 0.08 : 0.93 + part * 0.07;
            string size = found.Groups[3].Success ? ", " + found.Groups[3].Value.Replace("iB", "B") + " so far" : "";
            work.Progress(from + (to - from) * part, text + size, null);
            Changed();
        }

        Failure WhyNot()
        {
            if (cancelled) return null;
            string all;
            lock (said) all = string.Join("\n", said.ToArray());
            if (Regex.IsMatch(all, "resolve host|unable to access|Failed to connect|timed out|early EOF|RPC failed|Connection|hung up", RegexOptions.IgnoreCase))
                return new Failure { Id = "offline", Title = "GitHub could not be reached.", Hint = "Check that you are online, then try again.", Action = "retry" };
            if (Regex.IsMatch(all, "No space left|not enough space", RegexOptions.IgnoreCase))
                return new Failure { Id = "disk-full", Title = "There is no room left on this drive.", Hint = "Make room on it, or go back and choose a folder on another drive.", Action = "free_space" };
            if (Regex.IsMatch(all, "Permission denied|could not create", RegexOptions.IgnoreCase)) return NoAccess();
            string last;
            lock (said) last = said.LastOrDefault(line => line.StartsWith("fatal:", StringComparison.Ordinal) || line.StartsWith("error:", StringComparison.Ordinal)) ?? said.LastOrDefault();
            return new Failure { Id = "download", Title = "The download stopped.", Hint = (last == null ? "" : "Git says: " + Report.Clean(last) + " ") + "Try again.", Action = "retry" };
        }

        // Only what the download brought. Anything else in the folder by now is the player's, and then the folder stays too.
        void RemoveOurs()
        {
            foreach (string name in brought) Remove(Path.Combine(folder, name));
            Remove(Path.Combine(folder, ".git"));
            try { Directory.Delete(folder); }
            catch (Exception e) { if (!Places.IsDiskTrouble(e)) throw; }
        }

        // Git writes its files read-only, and a virus scanner may hold one for a moment.
        internal static void Remove(string folder)
        {
            for (int attempt = 0; attempt < 5; attempt++)
            {
                try
                {
                    if (File.Exists(folder)) { File.SetAttributes(folder, FileAttributes.Normal); File.Delete(folder); }
                    if (!Directory.Exists(folder)) return;
                    MakeWritable(new DirectoryInfo(folder));
                    Directory.Delete(folder, true);
                    return;
                }
                catch (Exception e)
                {
                    if (!Places.IsDiskTrouble(e)) throw;
                    Thread.Sleep(300);
                }
            }
        }

        static void MakeWritable(DirectoryInfo folder)
        {
            foreach (FileSystemInfo one in folder.EnumerateFileSystemInfos())
            {
                if ((one.Attributes & FileAttributes.ReparsePoint) != 0) continue;  // never through a link
                if ((one.Attributes & FileAttributes.ReadOnly) != 0) one.Attributes &= ~FileAttributes.ReadOnly;
                if (one is DirectoryInfo) MakeWritable((DirectoryInfo)one);
            }
        }
    }
}
