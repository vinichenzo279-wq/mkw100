using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // The jobs of the folder, in the order a player meets them.
    sealed partial class Shell
    {
        const string Keeps = "The game you have now stays as it is.";
        const string NotWhole = "The game is being copied right now, which takes only a moment. If you stop here, it may not start before you update or install it again. Your saves are safe.";
        const string InstallNote = "You can keep using your PC, it is only a bit slower.\nThe very first start of the game takes one to three minutes. That happens only once.";
        readonly List<JobRun> quiet = new List<JobRun>();
        DateTime lastLook = DateTime.MinValue;
        List<string> seenCrashes;       // null: not looked up yet
        ICollection<string> lastEditions = new string[0];   // of the last installation or update
        bool lastWasUpdate;
        string gameFolder;          // the WiiCompiled that the game file is unpacked for
        Func<Task> afterGame;       // what was stopped by the wrong disc and goes on after that; null: nothing
        Action cancelWork;          // ends the job of the working page; null when there is none
        Task workEnd;
        Task unpacked;              // ends when the half files of a stopped one are away too

        public string FirstStartText { get { return "*The first start takes one to three minutes.* The screen stays black and counts down. That happens only once."; } }
        public string GoodToKnow { get; internal set; }
        public bool GameFound { get { return Choice.WiiCompiledChosen || (State.WiiCompiledFound && State.WiiCompiledProblem == null); } }
        public bool GameRight { get { return Choice.WiiCompiledChosen || State.DiscOk; } }
        public bool IsWorking { get { return cancelWork != null; } }

        // An edition whose version before is still there, the normal game first. Null: there is none.
        public string CanGoBack { get { return State == null || State.Previous.Count == 0 ? null : State.Previous.ContainsKey("base") ? "base" : State.Previous.Keys.First(); } }

        void Post(Action action) { dispatcher.BeginInvoke(DispatcherPriority.Background, action); }

        // ---- running a job

        async Task<JobResult> RunQuiet(string job, object options, int seconds)
        {
            string file = await Task.Run(() => JobRun.WriteOptions(options));
            var run = new JobRun(start.JobScript, job, file, null, Post);
            quiet.Add(run);
            run.Start();
            if (await Task.WhenAny(run.Result, Task.Delay(seconds * 1000)) != run.Result) run.TimeOut();
            JobResult result = await run.Result;
            quiet.Remove(run);
            return result;
        }

        async Task<JobResult> RunMain(string job, object options, string title, string doing, string goodToKnow)
        {
            Notice = null;
            Work = new Work { Title = title, Doing = doing };
            GoodToKnow = goodToKnow;
            string file = await Task.Run(() => JobRun.WriteOptions(options));
            var run = new JobRun(start.JobScript, job, file, Work, Post);
            run.Changed = delegate { if (View == View.Working) Refresh(); };
            Work.Alive = () => run.Running;
            cancelWork = run.Cancel;
            workEnd = run.Result;
            CloseWorkingDetails();
            SetView(View.Working);
            run.Start();
            JobResult result = await run.Result;
            cancelWork = null;
            CloseQuestion();            // "Stop the installation?" has nothing to ask any more
            return result;
        }

        void CloseWorkingDetails()
        {
            Page page;
            if (pages.TryGetValue("Working", out page)) ((WorkingPage)page).CloseDetails();
        }

        void Fail(string headline, Failure failure, Func<Task> retry)
        {
            Trouble = new Trouble { Headline = headline, Failure = failure, Retry = retry, Log = Work.Log };
            SetView(View.Trouble);
        }

        // ---- what is on this PC

        public async Task Begin()
        {
            if (start.Repo == null && start.JobScript == null) { await ShowGet(start.Found); return; }
            if (start.HandOver && await TryHandOver(start.Repo)) return;
            await LoadState();
            if (!start.Report || State == null) return;
            start.Report = false;
            Go("report", ReportCrash);
        }

        public async Task LoadState()
        {
            Waiting = "MKW100 looks at what is on this PC.";
            SetView(View.Wait);
            Failure failure = await Look();
            if (failure != null) { Fail("MKW100 could not look at this PC", failure, LoadState); return; }
            ShowHome();
            if (State.IsGit && News == null) Go("news", () => LookForNews(false));
        }

        // Null when it worked.
        async Task<Failure> Look()
        {
            JobResult result = await RunQuiet("state", null, 60);
            lastLook = DateTime.UtcNow;
            if (!result.Ok || result.State == null)
                return result.Failure ?? new Failure { Id = "no-state", Title = "The MKW100 folder gave no answer.", Hint = "Try again. If it happens again, press Copy report.", Action = "retry" };
            AppState found = AppState.From(result.State);
            if (found.Crash != null && seenCrashes == null) seenCrashes = await Task.Run(() => Places.SeenCrashes());
            if (found.Crash != null && seenCrashes.Contains(found.Crash.Id)) found.Crash = null;
            if (found.Crash != null && Notice == FirstStartText) Notice = null;     // it would hide what became of that start
            State = found;
            Choice.Fill(State);
            return null;
        }

        void ShowHome() { SetView(State == null ? View.Get : State.Main == null ? View.SetUp : View.Ready); }

        // The player comes back to the window, perhaps from the game: there may be a saved race now.
        public async Task LookAgain()
        {
            if (busy.Contains("main") || IsAsking || State == null || (View != View.Ready && View != View.SetUp) || DateTime.UtcNow - lastLook < TimeSpan.FromSeconds(10)) return;
            if (await Look() != null || busy.Contains("main")) return;
            if (View == View.Ready != (State.Main != null)) ShowHome(); else Refresh();
        }

        public async Task LookForNews(bool byHand)
        {
            JobResult result = await RunQuiet("check-update", null, 120);
            if (result.Cancelled) return;
            if (result.Ok && result.State != null) News = News.From(result.State);
            else if (byHand) News = new News { Problem = (result.Failure == null ? "GitHub could not be reached." : result.Failure.Title + " " + result.Failure.Hint).Trim(), Notes = new List<string>() };
        }

        // ---- choosing

        static string AskFor(string kind)
        {
            switch (kind)
            {
                case "wiicompiled": return "Choose your WiiCompiled folder";
                case "rr": return "Choose your Retro Rewind folder (RetroRewind6)";
                case "if": return "Choose your Item Fever folder (the unzipped download)";
                default: return "Choose your 8P Splitscreen folder (the unzipped download)";
            }
        }

        // Asks until the folder is right. Null: the player gave up.
        async Task<FolderCheck> ChooseFolder(string kind, string edition)
        {
            string from = null;
            while (true)
            {
                string folder = host.PickFolder(AskFor(kind), from);
                if (folder == null) return null;
                from = folder;
                Checking = edition;
                Refresh();
                JobResult result = await RunQuiet("check-folder", new Dictionary<string, object> { { "kind", kind }, { "folder", folder } }, 60);
                Checking = null;
                Refresh();
                FolderCheck found = result.Ok && result.State != null ? FolderCheck.From(result.State, folder)
                    : new FolderCheck { Problem = result.Failure == null ? "The folder could not be read." : result.Failure.Title };
                if (found.Ok && found.Known) return found;
                if (found.Ok)
                {
                    int chosen = await Ask("MKW100 does not know this version", found.Problem ?? "Races will stay at 12 racers with it.", "Choose another folder", "Use it anyway", "Cancel");
                    if (chosen == 1) return found;
                    if (chosen == 2) return null;
                }
                else if (found.WrongDisc)
                {
                    int chosen = await Ask("This WiiCompiled does not have the right game", (found.Problem ?? "").Trim() + " Do you have your European game as a file? MKW100 unpacks it into its own folder, and your WiiCompiled stays as it is.",
                        "Choose your European game file", "Choose another folder", "Cancel");
                    if (chosen == 0) return found;
                    if (chosen == 2) return null;
                }
                else if (await Ask("This is not the right folder", found.Problem ?? "Something is missing in it.", "Choose another folder", "Cancel") == 1) return null;
            }
        }

        // then: what goes on afterwards, if that is why it is asked.
        async Task<bool> ChooseWii(Func<Task> then)
        {
            FolderCheck found = await ChooseFolder("wiicompiled", null);
            if (found == null) return false;
            if (found.WrongDisc && !await TakeGame(found.Folder, then)) return false;
            Choice.WiiCompiled = found.Folder;
            Choice.WiiCompiledChosen = true;
            return true;
        }

        public async Task ChooseWiiCompiled() { if (await ChooseWii(null)) Refresh(); }

        public async Task ChooseWiiCompiledAndRetry()
        {
            // Where a game file could not be unpacked, it goes on with what that was for. Once more with the old folder would not help.
            Func<Task> then = Trouble.Headline == NotUnpacked ? afterGame : Trouble.Retry;
            if (!await ChooseWii(then)) return;
            if (then != null) await then(); else ShowHome();
        }

        // ---- the European game as a file, for a WiiCompiled that was installed with another version of it

        const string NotUnpacked = "Your game was not unpacked";

        public async Task ChooseGame() { await TakeGame(Choice.WiiCompiled, null); }

        public async Task ChooseGameAndRetry()
        {
            // The file itself was wrong: then it goes on with what the first one was chosen for.
            bool again = Trouble.Failure.Id != "wrong-disc";
            Func<Task> then = again ? afterGame : Trouble.Retry;
            if (await TakeGame(again ? gameFolder : Choice.WiiCompiled, then) && then != null) await then();
        }

        // True: the game is unpacked.
        async Task<bool> TakeGame(string wiiCompiled, Func<Task> then)
        {
            string file = host.PickGame("Choose the file of your European Mario Kart Wii (PAL)");
            return file != null && await UnpackGame(file, wiiCompiled, then);
        }

        async Task<bool> UnpackGame(string file, string wiiCompiled, Func<Task> then)
        {
            gameFolder = wiiCompiled;
            afterGame = then;
            var end = new TaskCompletionSource<bool>();
            unpacked = end.Task;
            JobResult result;
            try
            {
                result = await RunMain("game-file", new Dictionary<string, object> { { "game", file }, { "wiicompiled", wiiCompiled } }, "Unpacking your European game", "unpacking your game",
                    "This takes a minute or two and 2.5 GB in the MKW100 folder. Your game file and your WiiCompiled stay as they are.");
                if (result.Cancelled) await RunQuiet("game-file", new Dictionary<string, object> { { "clean", true } }, 60);
            }
            finally { end.SetResult(true); }
            // The folder it worked with, and not one that was chosen earlier and is gone.
            if (result.Ok && wiiCompiled != null && Choice.WiiCompiledChosen) Choice.WiiCompiled = wiiCompiled;
            await After(result, NotUnpacked, async () => { if (await UnpackGame(file, wiiCompiled, then) && then != null) await then(); }, null);
            return result.Ok && View != View.Trouble;
        }

        // False: a folder is missing, because the player gave up.
        async Task<bool> ChooseFolders(string edition, bool anew)
        {
            foreach (string kind in Edition.Folders(edition))
            {
                if (!anew && Choice.Folders.ContainsKey(kind) && Choice.Folders[kind].Ok) continue;
                FolderCheck found = await ChooseFolder(kind, edition);
                if (found == null) return false;
                Choice.Folders[kind] = found;
                Choice.ChosenFolders.Add(kind);
            }
            return true;
        }

        public async Task ChooseEdition(string id, bool on)
        {
            if (!on) { if (id != "base") Choice.Editions.Remove(id); }      // the normal game is always part of it
            else if (await ChooseFolders(id, false)) Choice.Editions.Add(id);
        }

        public async Task ChooseOtherFolder(string id) { if (await ChooseFolders(id, true)) Choice.Editions.Add(id); }

        // ---- installing

        public string InstallTime(IEnumerable<string> editions)
        {
            // The normal game is built along with the first mod; each further mod is a run of its own.
            int runs = Math.Max(1, editions.Count(id => id != "base"));
            return State.InstallMinutes > 0 ? "About " + Texts.Minutes(State.InstallMinutes * runs) + "." : "This takes a while.";
        }

        // repair: the kind of the crash this is the answer to, if any. Then also settings that can't be read are replaced.
        // codes: the list of Gecko codes that was just picked. Without it the one from last time counts, wherever it is.
        public async Task Install(List<string> editions, string repair = "", string codes = null)
        {
            lastEditions = editions;
            lastWasUpdate = false;
            var folders = new Dictionary<string, string>();
            foreach (string kind in editions.SelectMany(Edition.Folders).Distinct()) if (Choice.Folders.ContainsKey(kind)) folders[kind] = Choice.Folders[kind].Folder;
            if (codes != null) folders["gecko"] = codes;
            var options = new Dictionary<string, object> { { "wiicompiled", Choice.WiiCompiled }, { "editions", editions }, { "folders", folders } };
            if (repair.Length > 0) options["repair"] = repair;
            string what = editions.Count == 1 && editions[0] != "base" ? State.Title(editions[0]) : "MKW100 " + Texts.Version(State.Version);
            bool first = State.Main == null;
            JobResult result = await RunMain("install", options, "Installing " + what, "installing", InstallNote);
            await Replaced(result, editions);
            await After(result, "The installation stopped", () => Install(editions, repair, codes),
                "*" + what + " is ready.* " + (first ? "The first start takes one to three minutes. In the game, first create a licence." : "The first start takes one to three minutes."));
            if (first && result.Ok && View == View.Ready) Go("shortcut", OfferShortcut);
        }

        // ---- the shortcut on the desktop

        // Once, after the first installation. Whoever says no finds it under Help.
        async Task OfferShortcut()
        {
            if (!await Task.Run(() => Shortcut.IsPossible(start.Repo) && Places.Desktop().Length > 0)) return;
            try { if (await Shortcut.Find(start.Repo) != null) return; }
            catch (Exception e) { if (!Shortcut.IsTrouble(e)) throw; return; }
            if (await AskForShortcut() != 0) return;
            string name = await MakeShortcut();
            if (name == null || Notice == null) return;
            Notice += "\nThe shortcut *" + name + "* is on your desktop.";
            Refresh();
        }

        internal Task<int> AskForShortcut()
        {
            return Ask("Do you want MKW100 on your desktop?", "A double-click there opens this window, where you play and update MKW100. You can also do this later, under *Help*.", "Yes, make a shortcut", "No, thanks");
        }

        public async Task AddShortcut()
        {
            ShortcutNote = null;
            Refresh();
            string name = await MakeShortcut();
            if (name != null) ShortcutNote = "*Done.* The shortcut *" + name + "* is on your desktop.";
        }

        // Its name, or null when it did not work, and then the player knows that.
        async Task<string> MakeShortcut()
        {
            string problem = "A part of the MKW100 folder is missing: MKW100.cmd";
            if (await Task.Run(() => Shortcut.IsPossible(start.Repo)))
            {
                try { return await Shortcut.Make(start.Repo); }
                catch (Exception e) { if (!Shortcut.IsTrouble(e)) throw; problem = "Windows says: " + e.Message; }
            }
            await Ask("The shortcut was not made", problem, "OK");
            return null;
        }

        // The same version once more, for files that are gone or damaged. What the build has already is not made again.
        public async Task Repair(string id)
        {
            string kind = State.Crash != null && State.Crash.Edition == id ? State.Crash.Kind : "";
            Edition edition = State.Find(id);
            string text = "MKW100 checks your game files, then " + (edition == null || edition.Current ? "builds and copies this version again." : "installs MKW100 " + Texts.Version(State.Version) + ", which this folder has.")
                + " Your saves " + (kind == "settings" ? "stay, and you get new settings." : "and settings stay.") + " You can keep using your PC.";
            if (await Ask("Repair " + State.Title(id) + "?", text, "Repair", "Cancel") == 0 && await SavedRaceMayGo("Repair anyway")) await Install(new List<string> { id }, kind);
        }

        // Only the very same game can go on with a saved race, and the normal game is built along with every mod.
        async Task<bool> SavedRaceMayGo(string anyway)
        {
            return State.SavedRaces == 0 || await Ask(0, "You have a saved race", "The normal game may be built anew for this, and then it can't go on with that race. Finish it first if you want to keep it.", "Later", anyway) == 1;
        }

        // The last crash of a game that was replaced is no news any more. Its files can't tell: what was not built again keeps its date.
        async Task Replaced(JobResult result, IList<string> editions)
        {
            if (result.Ok && State.Crash != null && editions.Contains(State.Crash.Edition)) await ForgetCrash();
        }

        // What all long jobs have in common when they end.
        async Task After(JobResult result, string headline, Func<Task> retry, string notice)
        {
            if (result.Failure != null)
            {
                Fail(headline, result.Failure, retry);
                if (await Look() == null) Refresh();    // there may be a version before now, or none
                return;
            }
            Notice = result.Cancelled ? "*Stopped.* " + (State != null && State.Main != null ? Keeps : "Nothing was lost.") : notice == null || result.Note.Length == 0 ? notice : notice + " " + result.Note;
            Work log = Work;
            AppState before = State;
            Failure failure = await Look();
            if (failure != null) { Work = log; Fail("MKW100 could not look at this PC", failure, LoadState); return; }
            bool newGame = result.Ok && notice != null;
            if (result.Cancelled && State.Editions.Any(e => HalfCopied(e, before == null ? null : before.Find(e.Id))))
            {
                Notice = "*Stopped while the new game was being copied.* It may not start before you update or install it again. Your saves are safe.";
                newGame = true;
            }
            if (newGame) News = null;       // what was known was about the game before
            ShowHome();
            if (newGame && State.IsGit) Go("news", () => LookForNews(false));
        }

        // A game has no version while its files are being replaced.
        static bool HalfCopied(Edition now, Edition before) { return now.Installed && now.Version == null && (before == null || !before.Installed || before.Version != null); }

        const string Swapping = "changing the version";

        bool Copying { get { return Work.Doing == Swapping || (Work.Text != null && Work.Text.StartsWith("Copying to the play folder", StringComparison.Ordinal)); } }

        public async Task AddEdition(string id)
        {
            if (!await ChooseFolders(id, false)) return;
            if (!await ToolsAreThere(id)) return;
            string text = InstallTime(new[] { id }) + " You can keep using your PC. " + (State.Main == null ? "" : Keeps);
            int chosen = await Ask("Install " + State.Title(id) + "?", text, "Install", "Other folder", "Not now");
            if (chosen == 1 && await ChooseFolders(id, true)) await AddEdition(id);
            else if (chosen == 0 && await SavedRaceMayGo("Install anyway")) await Install(new List<string> { id });
        }

        async Task<bool> ToolsAreThere(string id)
        {
            List<string> missing = State.MissingTools(new[] { id });
            if (missing.Count == 0) return true;
            string names = Texts.List(missing.Select(AppState.ToolName).ToList());
            if (await Ask(names + (missing.Count == 1 ? " is missing" : " are missing"), "MKW100 needs " + (missing.Count == 1 ? "this free program" : "these free programs") + " to build " + State.Title(id)
                + ". Installing accepts " + (missing.Count == 1 ? "its licence." : "their licences."), "Install " + names, "Not now") != 0) return false;
            return await InstallToolsFor(missing, () => id == "gecko" ? InstallCodes() : AddEdition(id));
        }

        public async Task InstallTools(IList<string> tools)
        {
            string back = PageName;
            if (await InstallToolsFor(tools, () => InstallTools(tools)) && back != "Play") ShowPage(back);
        }

        async Task<bool> InstallToolsFor(IList<string> tools, Func<Task> retry)
        {
            string names = Texts.List(tools.Select(AppState.ToolName).ToList());
            JobResult result = await RunMain("tools", new Dictionary<string, object> { { "install", tools } }, "Installing " + names, "installing " + names,
                "Windows may ask whether " + names + " may make changes. That is right, press Yes.");
            await After(result, names + (tools.Count == 1 ? " was" : " were") + " not installed", retry, null);
            return result.Ok && View != View.Trouble;
        }

        public async Task InstallToolsAndRetry()
        {
            Func<Task> retry = Trouble.Retry;
            if (await Look() != null) { await retry(); return; }
            List<string> missing = State.MissingTools(lastEditions.Count > 0 ? lastEditions : Choice.Editions);
            if (missing.Count == 0 || await InstallToolsFor(missing, InstallToolsAndRetry)) await retry();
        }

        // Only one mod with a folder was asked for: that one is meant. Of several that are updated together it is the one
        // whose folder is not there any more. Otherwise the player chooses among the tiles.
        public async Task ChooseModAndRetry()
        {
            bool installed = State != null && State.Main != null, codes = Trouble.Failure.Id == "code-list";
            List<string> mods = lastEditions.Where(id => Edition.Folders(id).Length > 0).ToList();
            string wrong = codes ? null : mods.Count == 1 ? mods[0] : !installed ? null
                : mods.OrderBy(id => Edition.Folders(id).All(Choice.ChosenFolders.Contains)).FirstOrDefault(id => State.Find(id) != null && State.Find(id).SourceFolder == null);
            Func<Task> retry = Trouble.Retry;
            if (wrong != null) { if (await ChooseFolders(wrong, true)) await retry(); return; }
            LeaveTrouble();
            if (installed) ShowPage(codes || lastEditions.Contains("gecko") ? "Gecko" : "Versions");
        }

        // ---- newer and earlier versions

        public async Task ShowNews()
        {
            await Ask("What is new in MKW100 " + News.Newest, string.Join("\n", News.Notes.Select(n => "\u2022 " + n.Replace('*', ' ')).ToArray()), "Close");
        }

        // After an update that stopped at a mod whose folder is gone or that MKW100 does not know: what can be updated all
        // the same. Empty: nothing, or this is not what stopped it.
        public List<string> UpdateRest
        {
            get
            {
                if (!lastWasUpdate || State == null || State.Main == null) return new List<string>();
                List<string> good = lastEditions.Where(id => id == "base" || (State.Find(id) != null && State.Find(id).SourceFolder != null) || ChosenAnew(id)).ToList();
                return good.Count < lastEditions.Count ? good : new List<string>();
            }
        }

        bool ChosenAnew(string id)
        {
            string[] kinds = Edition.Folders(id);
            return kinds.Length > 0 && kinds.All(kind => Choice.ChosenFolders.Contains(kind) && (kinds.Length == 1 || Choice.Folders[kind].Known));
        }

        // null: everything that the player keeps up to date, or the installation that needs a newer MKW100.
        public async Task Update(IList<string> editions)
        {
            if (editions == null) editions = State.Main == null ? lastEditions.ToList() : State.Editions.Where(e => e.Installed && e.Kept).Select(e => e.Id).ToList();
            if ((News != null && News.SavedRace) || State.SavedRaces > 0)
                if (await Ask(0, "You have a saved race", "Only the version you have now can go on with it. Finish it first, or lose it with the update.", "Later", "Update anyway") == 0) return;
            lastEditions = editions;
            lastWasUpdate = true;
            // Two gits that fetch into one folder get in each other's way.
            for (int i = 0; i < 100 && busy.Contains("news"); i++) await Task.Delay(100);
            string newest = News != null && News.Available ? News.Newest : Texts.Version(State.Version);
            bool first = State.Main == null;
            var options = new Dictionary<string, object> { { "editions", editions } };
            // Chosen since the last installation, because the old ones were not there any more.
            if (Choice.WiiCompiledChosen) options["wiicompiled"] = Choice.WiiCompiled;
            var folders = editions.SelectMany(Edition.Folders).Distinct().Where(Choice.ChosenFolders.Contains).ToDictionary(kind => kind, kind => Choice.Folders[kind].Folder);
            if (folders.Count > 0) options["folders"] = folders;
            JobResult result = await RunMain("update", options, "Updating to MKW100 " + newest, "updating",
                "You can keep using your PC, it is only a bit slower.\nSettings and saves are copied first. The version you have now is kept, and you can go back to it.");
            await Replaced(result, editions);
            await After(result, "The update stopped", () => Update(editions), "*MKW100 is up to date.* The first start after an update can take a little longer.");
            if (first && result.Ok && View == View.Ready) await OfferShortcut();        // that was the first installation too
            if (result.Ok) await TryNewWindow();
        }

        public async Task GoBack(string id)
        {
            string before;
            State.Previous.TryGetValue(id, out before);
            string name = State.Title(id) + (string.IsNullOrEmpty(before) ? "" : " " + before);
            if (await Ask("Go back to " + (string.IsNullOrEmpty(before) ? "the version before" : before) + "?", State.Title(id) + " gets the version it had before. Settings and saves stay. Doing it again brings back the version you have now.",
                "Go back", "Cancel") != 0) return;
            JobResult result = await RunMain("previous", new Dictionary<string, object> { { "edition", id } }, "Going back to " + name, Swapping, "This takes only a moment.");
            await Replaced(result, new[] { id });
            await After(result, "The version was not changed", () => GoBack(id), "*" + name + " is back.* Settings and saves stayed.");
        }

        // ---- stopping

        public async Task AskCancel()
        {
            Action cancel = cancelWork;
            if (cancel == null) return;
            bool game = State != null && State.Main != null;
            if (await Ask(0, "Stop now?", Copying ? NotWhole : (game ? Keeps : "Nothing is lost.") + " You can start again at any time.", "Go on working", "Stop") == 1 && cancelWork == cancel) cancel();
        }

        // False: the window must stay open for now, because the question comes first.
        public bool MayClose()
        {
            if (cancelWork == null) return true;
            Go("close", AskClose);
            return false;
        }

        async Task AskClose()
        {
            Action cancel = cancelWork;
            bool game = State != null && State.Main != null;
            if (await Ask(0, "MKW100 is still working", "Closing the window stops it. " + (Copying ? NotWhole : game ? Keeps : "You can start again at any time."), "Go on working", "Stop and close") != 1) return;
            if (cancelWork == cancel && cancel != null) cancel();
            await Task.WhenAny(unpacked == null ? workEnd : Task.WhenAll(workEnd, unpacked), Task.Delay(10000));
            host.Close();
        }

        // The window is closing: nothing may stay behind.
        public void StopEverything()
        {
            foreach (JobRun run in quiet.ToArray()) run.Cancel();
            if (cancelWork != null) cancelWork();
        }

        public void LeaveTrouble()
        {
            if (IsWorking) SetView(View.Working);       // the trouble was in something else
            else if (State == null) Go("main", Begin);
            else ShowHome();
        }

        public Task Retry() { return Trouble.Retry(); }

        public void CloseNotice() { Notice = null; Refresh(); }

        // The note about the last crash is not shown again, also not by the next window.
        public async Task CloseCrash()
        {
            if (State.Crash == null) return;
            Task kept = ForgetCrash();
            Refresh();
            await kept;
        }

        async Task ForgetCrash()
        {
            string id = State.Crash.Id;
            if (seenCrashes == null) seenCrashes = new List<string>();
            seenCrashes.Add(id);
            State.Crash = null;
            await Task.Run(() => Places.SawCrash(id));
        }

        // The Help page says what comes next, and has the button to the page for it.
        public async Task ReportCrash()
        {
            ShowPage("Help");
            if (await CopyReport()) await CloseCrash();
        }

        // The game asks for it while this window is open already (--report): what the window knows is from before the crash.
        public async Task ReportNow()
        {
            if (State == null) { start.Report = true; return; }      // it is still looking, and then goes on with this
            if (!busy.Contains("main") && !IsWorking) await Look();
            await ReportCrash();
        }

        // ---- playing

        public async Task Play(Edition edition, bool savedRace)
        {
            string file, folder;
            try
            {
                folder = Path.GetFullPath(Path.Combine(start.Repo ?? "", edition.Stage ?? ""));
                file = Path.Combine(folder, edition.Exe ?? "");
            }
            catch (ArgumentException) { file = folder = null; }
            string problem = file == null || !await Task.Run(() => File.Exists(file)) ? "The game is not in its folder any more. Install it again." : null;
            if (problem == null)
            {
                try { await Task.Run(() => host.StartProgram(file, savedRace ? "--continue-race" : "", folder)); }
                catch (Win32Exception e) { problem = "Windows says: " + e.Message; }
            }
            if (problem != null) { await Ask(edition.Title + " did not start", problem, "OK"); return; }
            Notice = edition.FirstStart ? FirstStartText : null;
            State.Crash = null;                 // there is a newer game now
            ShowPage("Play");
            await Task.Delay(PlayPause);        // the game's window needs a moment; no second game by a double click
            lastLook = DateTime.MinValue;
        }

        public int PlayPause = 4000;

        public async Task Open(string what)
        {
            Edition main = State.Main;
            JobResult result = await RunQuiet("open", new Dictionary<string, object> { { "what", what }, { "edition", main == null ? "base" : main.Id } }, 30);
            string path = result.Ok ? Json.Text(result.State, "path") : null;
            string problem = result.Failure != null ? (result.Failure.Title + " " + result.Failure.Hint).Trim() : Json.Text(result.State, "problem");
            if (path != null)
            {
                try { await Task.Run(() => host.OpenFolder(path)); return; }
                catch (DirectoryNotFoundException) { }
                catch (Win32Exception e) { problem = "Windows says: " + e.Message; }
            }
            await Ask("There is nothing to open", problem ?? "The folder is not there any more.", "OK");
        }

        public async Task OpenWebsite(string address)
        {
            string problem = null;
            try { await Task.Run(() => host.OpenWebsite(address)); }
            catch (Win32Exception e) { problem = "Windows says: " + e.Message; }
            if (problem != null) await Ask("The page did not open", problem + "\nIts address is " + address, "OK");
        }

        // ---- the older windows

        string PickedCodes { get { return Path.Combine(start.Repo ?? "", @"GeckoCodes\picked\my-codes.txt"); } }

        async Task<List<string>> RunScript(string key, string script, params string[] arguments)
        {
            ToolMessages.Remove(key);
            Refresh();
            var lines = new List<string>();
            var end = new TaskCompletionSource<int>();
            string problem = null;
            string file = Path.Combine(ToolFolder ?? Path.Combine(start.Repo ?? "", @"scripts\mkw100"), script);
            if (!await Task.Run(() => File.Exists(file))) { ToolMessages[key] = "A part of the MKW100 folder is missing: " + script; return null; }
            PowerShellScript.Tool(file, arguments, line => { lock (lines) if (lines.Count < 2000) lines.Add(line); },
                (code, trouble) => { problem = trouble; end.TrySetResult(code); }).Start();
            int ended = await end.Task;
            List<string> all;
            lock (lines) all = new List<string>(lines);
            if (ended == 0 && problem == null) return all;
            ToolMessages[key] = problem != null ? "Windows says: " + problem : PlainText(all);
            return null;
        }

        // Tests put the scripts of their own in place.
        internal string ToolFolder;

        public async Task RunTool(string key, string script) { await RunScript(key, script); }

        public async Task ChooseCodes()
        {
            List<string> said = await RunScript("Gecko", "pick-gecko-codes.ps1", "-NoBuild");
            if (said == null || !said.Any(line => line.StartsWith("Picked codes:", StringComparison.Ordinal))) return;    // closed without choosing
            if (IsBusy("main")) ToolMessages["Gecko"] = "Your codes are kept, but MKW100 is doing something else now. Press Choose codes again when that is done.";
            else Go("main", InstallCodes);
        }

        async Task InstallCodes() { if (await ToolsAreThere("gecko")) await Install(new List<string> { "gecko" }, "", PickedCodes); }

        // What a script said, without the lines that PowerShell adds to an error.
        internal static string PlainText(IEnumerable<string> lines)
        {
            List<string> all = lines.Select(line => line.Trim()).ToList();
            // "At C:\x\a.ps1:2 char:1" comes before the lines with a plus, in the language of Windows and, when it is long, cut
            // into several lines.
            int plus = all.FindIndex(one => one.StartsWith("+ ", StringComparison.Ordinal));
            int place = plus < 1 ? -1 : all.FindLastIndex(plus - 1, Math.Min(plus, 5), one => Regex.IsMatch(one, @"^\p{L}+( \p{L}+)? ([A-Za-z]:\\|\\\\|\p{L}+:\d)"));
            if (place >= 0) all.RemoveRange(place, all.Count - place);
            var text = new StringBuilder();
            foreach (string one in all)
            {
                if (one.Length == 0 || one.StartsWith("+ ", StringComparison.Ordinal)) continue;
                if (text.Length > 0) text.Append('\n');
                text.Append(one);
            }
            if (text.Length > 600) text.Length = 600;
            return text.Length == 0 ? "It ended without saying why." : text.ToString();
        }

        // ---- the report

        async Task<string> MakeReport()
        {
            string fromScript = null;
            if (start.JobScript != null)
            {
                JobResult result = await RunQuiet("report", null, 60);
                if (result.Ok) fromScript = Json.Text(result.State, "text");
            }
            bool trouble = View == View.Trouble && Trouble != null;
            string what = trouble ? Trouble.Headline + "\r\n" + Trouble.Failure.Id + ": " + Trouble.Failure.Title + "\r\n" + Trouble.Failure.Hint + "\r\n" + Trouble.ForReport : null;
            string shownVersion = State == null ? "1.3" : State.Version;
            Log log = trouble ? Trouble.Log : Work.Log;
            return await Task.Run(() => Report.Build(fromScript, shownVersion, what, log));
        }

        // Whether the player has it now.
        public async Task<bool> CopyReport()
        {
            ReportNote = "One moment...";
            Refresh();
            string text = await MakeReport();
            bool copied = true;
            try { await host.Copy(text); }
            catch (ExternalException) { copied = false; }
            ReportNote = copied ? "*Copied.* Now press *Write to us* and paste it there with Ctrl+V." : null;
            if (!copied && await Ask("The report was not copied", "Another program is using the clipboard.", "Save as file", "Cancel") == 0) return await Save(text);
            return copied;
        }

        public async Task SaveReport()
        {
            ReportNote = "One moment...";
            Refresh();
            await Save(await MakeReport());
        }

        async Task<bool> Save(string text)
        {
            ReportNote = null;
            string file = host.PickFileToSave("MKW100 report.txt");
            if (file == null) return false;
            string problem = null;
            try { await Task.Run(() => Report.Save(file, text)); ReportNote = "*Saved* as " + Path.GetFileName(file) + "."; }
            catch (Exception e) { if (!Places.IsDiskTrouble(e)) throw; problem = e.Message; }
            if (problem != null) await Ask("The report was not saved", "Windows says: " + problem, "OK");
            return problem == null;
        }
    }
}
