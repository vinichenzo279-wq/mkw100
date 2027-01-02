using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;

namespace Mkw100.Window
{
    sealed class Edition
    {
        public string Id, Title, Racers, Version, Stage, Exe, SourceFolder, SourceVersion, SourceProblem;
        public bool Installed, Current, Kept, SourceKnown, FirstStart;

        public static Edition From(Dictionary<string, object> from)
        {
            var source = Json.Part(from, "source");
            bool current = Json.Flag(from, "current", true);
            return new Edition
            {
                Id = Json.Text(from, "id") ?? "", Title = Json.Text(from, "title") ?? Json.Text(from, "id") ?? "", Racers = Json.Text(from, "racers"),
                Installed = Json.Flag(from, "installed", false), Version = Json.Text(from, "version"), Current = current,
                Kept = Json.Flag(from, "kept", current || Json.Text(from, "id") == "base"),      // an update builds it as well
                Stage = Json.Text(from, "stage"), Exe = Json.Text(from, "exe"), FirstStart = Json.Flag(from, "first_start", false),
                SourceFolder = Json.Text(source, "folder"), SourceVersion = Json.Text(source, "version"),
                SourceKnown = Json.Flag(source, "known", true), SourceProblem = Json.Text(source, "problem")
            };
        }

        public string About
        {
            get { return (Version == null ? "" : "Version " + Texts.Version(Version)) + (Racers == null ? "" : (Version == null ? "Up to " : ", up to ") + Texts.Racers(Racers) + " racers"); }
        }

        // Python works on the code of these mods before the build.
        public static bool NeedsPython(string id) { return id == "rrif" || id == "ss8" || id == "gecko"; }

        // The folders the player has to have for it.
        public static string[] Folders(string id)
        {
            switch (id)
            {
                case "rr": return new[] { "rr" };
                case "if": return new[] { "if" };
                case "rrif": return new[] { "rr", "if" };
                case "ss8": return new[] { "ss8" };
                default: return new string[0];
            }
        }
    }

    // The last game had to close, and the player has not seen the note about it yet.
    sealed class Crash
    {
        public string Id, Edition, Kind, Happened, Advice;
        public DateTime? At;

        public static Crash From(Dictionary<string, object> from)
        {
            string id = Json.Text(from, "id");
            if (string.IsNullOrEmpty(id)) return null;
            DateTime at;
            return new Crash
            {
                Id = id, Edition = Json.Text(from, "edition") ?? "base", Kind = Json.Text(from, "kind") ?? "", Happened = Json.Text(from, "happened") ?? "", Advice = Json.Text(from, "advice") ?? "",
                At = DateTime.TryParse(Json.Text(from, "at"), CultureInfo.InvariantCulture, DateTimeStyles.None, out at) ? at : (DateTime?)null
            };
        }

        // Something is missing or damaged, and installing the same version again puts it right.
        public bool CanRepair { get { return Kind == "game-files" || Kind == "saves" || Kind == "save-settings" || Kind == "settings"; } }

        public string Note(string game, DateTime now)
        {
            string what = "*" + game + " had to close" + Texts.When(At, now) + ".* ";
            if (Kind == "settings") return what + Happened + " Repair gives you new settings, and your saves stay.";
            if (Kind == "saves") return what + Happened + " If it is on a drive that is not connected, connect it. If you moved the MKW100 folder, Repair finds your saves again. Otherwise it makes a new, empty folder.";
            if (Kind == "save-settings") return what + Happened + " Repair puts it aside, and the game makes a new one. Your licences and records stay.";
            if (CanRepair) return what + Happened + " If they are on a drive that is not connected, connect it. Otherwise press Repair: your saves and settings stay.";
            if (Happened.Length > 0 && Kind != "start") return what + Happened + " " + Advice;
            return what + "Press Copy report and send it to us, please, so that we can repair it.";
        }
    }

    // What the job "state" found on this PC.
    sealed class AppState
    {
        public string Version, WiiCompiled, WiiCompiledProblem, DiscProblem, DotNetVersion;
        public bool IsGit, WiiCompiledFound, DiscOk, OwnGame, GitOk, DotNetOk, PythonOk, DiskOk, CpuOk, SmartAppControl, GameRunning;
        public double? FreeGb, NeedGb;
        public int SavedRaces, InstallMinutes;
        public List<Edition> Editions = new List<Edition>();
        public Dictionary<string, string> Previous = new Dictionary<string, string>();
        public Crash Crash;

        public static AppState From(Dictionary<string, object> from)
        {
            var wii = Json.Part(from, "wiicompiled");
            var disc = Json.Part(from, "disc");
            var tools = Json.Part(from, "tools");
            var disk = Json.Part(from, "disk");
            string smart = Json.Text(from, "smart_app_control");
            var state = new AppState
            {
                Version = Json.Text(from, "version"), IsGit = Json.Flag(from, "is_git", false),
                WiiCompiledFound = Json.Flag(wii, "found", false), WiiCompiled = Json.Text(wii, "path"), WiiCompiledProblem = Json.Text(wii, "problem"),
                DiscOk = Json.Flag(disc, "ok", false), DiscProblem = Json.Text(disc, "problem"), OwnGame = Json.Flag(disc, "own", false),
                GitOk = Json.Flag(Json.Part(tools, "git"), "ok", false), PythonOk = Json.Flag(Json.Part(tools, "python"), "ok", false),
                DotNetOk = Json.Flag(Json.Part(tools, "dotnet"), "ok", false), DotNetVersion = Json.Text(Json.Part(tools, "dotnet"), "version"),
                FreeGb = Json.Number(disk, "free_gb"), NeedGb = Json.Number(disk, "need_gb"), DiskOk = Json.Flag(disk, "ok", true),
                CpuOk = Json.Flag(from, "cpu_ok", true),
                // Only when it really blocks: "evaluation" means that Windows is still watching.
                SmartAppControl = Json.Flag(from, "smart_app_control", false) && smart != "2",
                GameRunning = Json.Flag(from, "game_running", false), Crash = Crash.From(Json.Part(from, "crash")),
                SavedRaces = Json.Count(from, "saved_races"), InstallMinutes = (int)(Json.Number(from, "install_minutes") ?? 0)
            };
            foreach (var part in Json.Parts(from, "editions")) state.Editions.Add(Edition.From(part));
            foreach (var part in Json.Parts(from, "previous"))
                if (Json.Text(part, "edition") != null) state.Previous[Json.Text(part, "edition")] = Texts.Version(Json.Text(part, "version"));
            return state;
        }

        public Edition Find(string id) { return Editions.FirstOrDefault(e => e.Id == id); }

        // The one behind the big Play button.
        public Edition Main { get { Edition normal = Find("base"); return normal != null && normal.Installed ? normal : Editions.FirstOrDefault(e => e.Installed); } }

        public string Title(string id)
        {
            Edition edition = Find(id);
            return edition == null ? "MKW100" : edition.Title;
        }

        // The programs that are still missing for these editions, as the job "tools" names them.
        public List<string> MissingTools(IEnumerable<string> editions)
        {
            var missing = new List<string>();
            if (!GitOk) missing.Add("git");
            if (!DotNetOk) missing.Add("dotnet");
            if (!PythonOk && editions.Any(Edition.NeedsPython)) missing.Add("python");
            return missing;
        }

        public static string ToolName(string id) { return id == "git" ? "Git" : id == "dotnet" ? ".NET" : "Python"; }
    }

    sealed class News
    {
        public bool Available, SavedRace;
        public string Current, Newest, Problem;
        public List<string> Notes;

        public static News From(Dictionary<string, object> from)
        {
            return new News
            {
                Available = Json.Flag(from, "available", false), SavedRace = Json.Flag(from, "saved_race", false),
                Current = Texts.Version(Json.Text(from, "current")), Newest = Texts.Version(Json.Text(from, "newest")),
                Problem = Json.Text(from, "problem"), Notes = Json.Texts(from, "notes")
            };
        }
    }

    sealed class FolderCheck
    {
        public bool Ok, Known, WrongDisc;       // WrongDisc: a good WiiCompiled, but with another version of the game
        public string Folder, Version, Problem;

        public static FolderCheck From(Dictionary<string, object> from, string folder)
        {
            return new FolderCheck
            {
                Ok = Json.Flag(from, "ok", false), Known = Json.Flag(from, "known", true), WrongDisc = Json.Flag(from, "wrong_disc", false),
                Folder = Json.Text(from, "folder") ?? folder, Version = Json.Text(from, "version"), Problem = Json.Text(from, "problem")
            };
        }
    }

    // What the player has chosen in this window. The scripts remember it after an installation.
    sealed class Choice
    {
        public string WiiCompiled;
        public bool WiiCompiledChosen;      // by hand, and looked at by the job "check-folder"
        public readonly HashSet<string> Editions = new HashSet<string> { "base" };
        public readonly Dictionary<string, FolderCheck> Folders = new Dictionary<string, FolderCheck>();
        public readonly HashSet<string> ChosenFolders = new HashSet<string>();      // by hand
        bool started;

        // What was found on the PC fills the gaps, but never replaces what the player has chosen.
        public void Fill(AppState state)
        {
            // Only a right one, and always the one found last. Without it the script looks for itself and says what is wrong.
            if (!WiiCompiledChosen) WiiCompiled = state.WiiCompiledFound && state.WiiCompiledProblem == null ? state.WiiCompiled : null;
            foreach (Edition edition in state.Editions)
            {
                if (edition.SourceFolder == null || Edition.Folders(edition.Id).Length != 1) continue;
                if (!Folders.ContainsKey(edition.Id))
                    Folders[edition.Id] = new FolderCheck { Ok = edition.SourceProblem == null || !edition.SourceKnown, Known = edition.SourceKnown,
                        Folder = edition.SourceFolder, Version = edition.SourceVersion, Problem = edition.SourceProblem };
                if (!started && !edition.Installed && Folders[edition.Id].Ok && Folders[edition.Id].Known) Editions.Add(edition.Id);
            }
            started = true;
        }

        public bool HasFolders(string edition) { return Edition.Folders(edition).All(f => Folders.ContainsKey(f) && Folders[f].Ok); }
    }
}
