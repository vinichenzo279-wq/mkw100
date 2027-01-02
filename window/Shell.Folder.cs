using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading.Tasks;

namespace Mkw100.Window
{
    // The program alone: getting the MKW100 folder, and handing over to that folder's own window.
    sealed partial class Shell
    {
        async Task ShowGet(string folder)
        {
            Target target = null;
            bool git = false;
            string wanted = folder ?? Target.Folder;
            await Task.Run(delegate { target = Places.CheckTarget(wanted); git = Places.FindGit() != null; });
            Target = target;
            GitFound = git;
            SetView(View.Get);
        }

        public async Task UseTarget(string folder) { await ShowGet(folder); }

        public async Task ChooseTarget()
        {
            string folder = host.PickFolder("Choose the folder for MKW100", Directory.Exists(Target.Folder) ? Target.Folder : null);
            if (folder != null) await ShowGet(folder);
        }

        // For a folder from a ZIP file, which can't update itself, or a damaged one: a new one beside it.
        public async Task DownloadAgain() { await ShowGet(await Task.Run(() => Places.FreeFolder(Places.UsualFolder))); }

        // This window belongs to a folder already, so there is something to go back to from "Get MKW100".
        public bool HasFolder { get { return start.JobScript != null; } }

        // winget belongs to Windows; where it is missing only the download page helps.
        public async Task InstallGit()
        {
            Work = new Work { Title = "Installing Git", Doing = "installing Git", Text = "Downloading and installing Git" };
            Work work = Work;
            work.Fraction = 0.1;
            GoodToKnow = "Windows may ask whether Git may make changes. That is right, press Yes.";
            string winget = await Task.Run(() => Places.FindWinget());
            var byHand = new Failure { Id = "no-winget", Title = "Windows could not install Git by itself.", Hint = "Get it from https://git-scm.com/download/win and install it. Then come back here.", Action = "none" };
            if (winget == null) { Fail("Git was not installed", byHand, InstallGit); return; }
            var end = new TaskCompletionSource<int>();
            var child = new ChildProcess(winget, new[] { "install", "--id", "Git.Git", "--exact", "--source", "winget", "--accept-package-agreements", "--accept-source-agreements", "--disable-interactivity" },
                null, null, true, line => Post(delegate { if (Regex.IsMatch(line, "[A-Za-z]{3}")) work.Log.Add(line); }), (code, problem) => end.TrySetResult(code));
            bool stopped = false;
            work.Alive = () => child.Running;
            cancelWork = delegate { stopped = true; work.Stopping = true; child.Kill(); Refresh(); };
            workEnd = end.Task;
            SetView(View.Working);
            child.Start();
            await end.Task;
            cancelWork = null;
            CloseQuestion();
            await ShowGet(null);
            if (!GitFound && !stopped) Fail("Git was not installed", byHand, InstallGit);
        }

        public async Task GetMkw100()
        {
            string wanted = Target.Folder, git = null;
            Target target = null;
            await Task.Run(delegate { target = Places.CheckTarget(wanted); git = Places.FindGit(); });
            if (target.Problem != null || git == null) { await ShowGet(wanted); return; }
            bool ready = target.Existing && await Task.Run(() => Places.HasWindow(target.Folder));
            Work = new Work { Title = target.Existing ? "Opening MKW100" : "Getting MKW100", Doing = target.Existing ? "opening" : "downloading" };
            GoodToKnow = target.Existing ? "Your settings and saves stay." : "This is the source of MKW100. The game is built from it on your PC, out of your own disc.";
            var download = new Download(git, target, Work, Post) { Changed = delegate { if (View == View.Working) Refresh(); } };
            if (!ready)
            {
                Work.Alive = () => download.Running;
                cancelWork = download.Cancel;
                Task<JobResult> running = download.Run();
                workEnd = running;
                CloseWorkingDetails();
                SetView(View.Working);
                JobResult result = await running;
                cancelWork = null;
                CloseQuestion();
                if (result.Cancelled) { await ShowGet(wanted); return; }
                if (result.Failure != null) { Fail("The download stopped", result.Failure, GetMkw100); return; }
            }
            else SetView(View.Working);
            Work.Begin("window");
            Work.Progress(0.95, "Preparing the window", null);
            Refresh();
            if (await TryHandOver(target.Folder)) return;
            Fail("The window of the MKW100 folder did not open", new Failure
            {
                Id = "no-window", Title = "MKW100 is in " + target.Folder + ", but its window did not open.",
                Hint = "Open that folder and start MKW100.cmd. Install-MKW100.cmd works without a window.", Action = "retry"
            }, GetMkw100);
        }

        // Builds the folder's own window and starts it instead of this one.
        async Task<bool> TryHandOver(string folder)
        {
            await Task.Run(() => Places.Remember(folder));
            string program = await BuildWindow(folder);
            if (program == null || !await TryStart(program, "", folder)) return false;
            host.Close();
            return true;
        }

        // An update may have brought a newer window along: it takes over, or its scripts would be newer than this program.
        async Task TryNewWindow()
        {
            if (start.Repo == null || start.ProgramFile == null) return;
            string program = await BuildWindow(start.Repo);
            if (program == null || string.Equals(program, start.ProgramFile, StringComparison.OrdinalIgnoreCase)) return;
            if (await TryStart(program, "--after " + Process.GetCurrentProcess().Id, start.Repo)) host.Close();
        }

        async Task<bool> TryStart(string program, string arguments, string folder)
        {
            try { await Task.Run(() => host.StartProgram(program, arguments, folder)); return true; }
            catch (Win32Exception) { return false; }
        }

        // The program's file, or null. Only the folder's name is taken from the output, so its letters can't get lost in it.
        async Task<string> BuildWindow(string folder)
        {
            string script = Places.BuildScript(folder);
            if (!await Task.Run(() => File.Exists(script))) return null;
            var lines = new List<string>();
            var end = new TaskCompletionSource<int>();
            PowerShellScript.Job(script, new string[0], line => { lock (lines) lines.Add(line); }, (code, problem) => end.TrySetResult(problem == null ? code : -1)).Start();
            int ended = await end.Task;
            string name;
            lock (lines) name = lines.Select(line => Regex.Match(line.Trim(), @"[\\/]build-window[\\/]([0-9a-f]{8})[\\/]MKW100\.exe$", RegexOptions.IgnoreCase)).Where(m => m.Success).Select(m => m.Groups[1].Value).LastOrDefault();
            if (ended != 0 || name == null) return null;
            string file = Path.Combine(folder, "build-window", name, "MKW100.exe");
            return await Task.Run(() => File.Exists(file)) ? file : null;
        }
    }
}
