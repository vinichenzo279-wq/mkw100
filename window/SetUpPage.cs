using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace Mkw100.Window
{
    // Before the first installation: what the PC needs, what to play, and one button.
    sealed class SetUpPage : Page
    {
        static readonly string[] Offered = { "base", "rr", "if", "rrif", "ss8" };
        readonly StackPanel needs = new StackPanel();
        readonly UniformGrid tiles = new UniformGrid { Rows = 1, Margin = new Thickness(0, 0, -9, 0) };
        readonly TextBlock beside = Ui.Text("FootText", "");
        readonly Button install;
        bool refreshing;

        public SetUpPage(Shell shell) : base(shell)
        {
            Body.Children.Add(Ui.Text("H1", "Set up MKW100"));
            Body.Children.Add(Ui.Text("H2", "What your PC needs"));
            Body.Children.Add(needs);
            TextBlock question = Ui.Text("H2", "What do you want to play?");
            question.Margin = new Thickness(0, 9, 0, 8);
            Body.Children.Add(question);
            Body.Children.Add(tiles);
            install = Ui.Button("BigButton", "Install", delegate { Shell.Go("main", () => Shell.Install(Chosen())); });
            SetFoot(install, beside);
            Main = install;
        }

        List<string> Chosen() { return Offered.Where(id => Shell.Choice.Editions.Contains(id) && Shell.State.Find(id) != null).ToList(); }

        public override void Refresh()
        {
            refreshing = true;
            List<string> chosen = Chosen(), missing = Shell.State.MissingTools(chosen);
            needs.Children.Clear();
            needs.Children.Add(GameRow());
            needs.Children.Add(ToolsRow(chosen, missing));
            if (!Shell.State.CpuOk) needs.Children.Add(Ui.Row(Mark.Todo, "This PC's processor can't run MKW100", "It needs AVX2. Intel Core processors have that since 2013 and AMD processors since 2015, but many newer Pentium and Celeron models do not."));
            if (Shell.State.SmartAppControl) needs.Children.Add(Ui.Row(Mark.Todo, "Smart App Control is on in Windows",
                "Windows will probably stop MKW100, because it is built on your own PC and nobody has signed it."));
            RefreshTiles();
            string hindrance = Hindrance(missing);
            install.IsEnabled = hindrance == null;
            string room = Shell.State.NeedGb.HasValue && Shell.State.FreeGb.HasValue
                ? "Needs " + Texts.Gigabytes(Shell.State.NeedGb.Value) + ", you have " + Texts.Gigabytes(Shell.State.FreeGb.Value) + " free." : "";
            Ui.Write(beside, (hindrance != null ? "*" + hindrance + "*" : Shell.InstallTime(chosen)) + " " + room + "\nYou can add more versions later.");
            refreshing = false;
        }

        // Why the button can't be pressed yet.
        string Hindrance(List<string> missing)
        {
            if (!Shell.State.CpuOk) return "MKW100 can't run on this PC.";
            if (!Shell.GameFound) return Shell.State.WiiCompiledFound ? "First WiiCompiled has to be right, see above." : "First choose your WiiCompiled folder above.";
            if (!Shell.GameRight) return "First the right disc is needed, see above.";
            if (missing.Count > 0) return "First install " + Texts.List(missing.Select(AppState.ToolName).ToList()) + " above.";
            return Shell.State.DiskOk ? null : "There is not enough room on this drive.";
        }

        Border GameRow()
        {
            if (Shell.GameFound && Shell.GameRight)
                return Ui.Row(Mark.Ok, "Mario Kart Wii, European version", Shell.State.OwnGame ? "Unpacked from your own game file"
                    : Shell.Choice.WiiCompiledChosen ? "In " + Shell.Choice.WiiCompiled : "Found through your WiiCompiled");
            Button choose = Ui.Button("Button", "Choose folder", delegate { Shell.Go("main", Shell.ChooseWiiCompiled); }, "Choose the WiiCompiled folder");
            if (Shell.GameFound)
            {
                choose.Style = Ui.Style("LineButton");
                return Ui.Row(Mark.Todo, "Mario Kart Wii, European version", Shell.State.DiscProblem ?? "MKW100 needs the European disc (PAL, RMCP01).", choose,
                    Ui.Button("Button", "Choose your European game file", delegate { Shell.Go("main", Shell.ChooseGame); }));
            }
            // Then another WiiCompiled is no help, and nothing else on this page leads to a newer MKW100.
            if ((Shell.State.WiiCompiledProblem ?? "").Contains("newer than this MKW100"))
                return Ui.Row(Mark.Todo, "WiiCompiled with your own Mario Kart Wii disc", Shell.State.WiiCompiledProblem, choose,
                    Ui.Button("Button", "Update MKW100", delegate { Shell.Go("main", () => Shell.Update(Chosen())); }));
            return Ui.Row(Mark.Todo, "WiiCompiled with your own Mario Kart Wii disc",
                Shell.State.WiiCompiledProblem ?? "MKW100 is built on it and needs the European disc. It was not found on this PC.",
                Ui.Button("LineButton", "Get WiiCompiled", delegate { Shell.Go("open", () => Shell.OpenWebsite(Places.WiiCompiled)); }), choose);
        }

        Border ToolsRow(List<string> chosen, List<string> missing)
        {
            if (missing.Count == 0)
            {
                bool python = chosen.Any(Edition.NeedsPython);
                return Ui.Row(Mark.Ok, python ? "Git, .NET and Python" : "Git and .NET", python ? "All three are there" : "Both are there");
            }
            bool one = missing.Count == 1;
            string text = one ? "A free program. It is missing on this PC." : (missing.Count == 2 ? "Two" : "Three") + " free programs. They are missing on this PC.";
            if (missing.Contains("dotnet") && Shell.State.DotNetVersion != null)
                text = (one ? "" : "The other is missing. ") + "Your .NET is version " + Shell.State.DotNetVersion + ", and 8 or newer is needed.";
            return Ui.Row(Mark.Todo, Texts.List(missing.Select(AppState.ToolName).ToList()), text,
                Ui.Button("Button", one ? "Install it" : missing.Count == 2 ? "Install both" : "Install all three", delegate { Shell.Go("main", () => Shell.InstallTools(missing)); },
                    null, one ? "accepts its licence" : "accepts their licences"));
        }

        void RefreshTiles()
        {
            List<Edition> shown = Offered.Select(Shell.State.Find).Where(e => e != null).ToList();
            bool same = shown.Count == tiles.Children.Count && !shown.Where((e, i) => (string)((ToggleButton)tiles.Children[i]).Tag != e.Id).Any();
            if (!same)
            {
                tiles.Children.Clear();
                foreach (Edition edition in shown) tiles.Children.Add(NewTile(edition.Id));
            }
            for (int i = 0; i < shown.Count; i++) Fill((ToggleButton)tiles.Children[i], shown[i]);
        }

        ToggleButton NewTile(string id)
        {
            var tile = new ToggleButton { Style = Ui.Style("Tile"), Tag = id, Margin = new Thickness(0, 0, 9, 0), MinHeight = 106 };
            tile.Checked += delegate { if (!refreshing) Shell.Go("main", () => Shell.ChooseEdition(id, true)); };
            tile.Unchecked += delegate { if (!refreshing) Shell.Go("main", () => Shell.ChooseEdition(id, false)); };
            return tile;
        }

        void Fill(ToggleButton tile, Edition edition)
        {
            var words = new StackPanel();
            bool on = Shell.Choice.Editions.Contains(edition.Id);
            string about = About(edition);
            words.Children.Add(new TextBlock { Text = edition.Title, FontSize = 14.5, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 18, 0) });
            words.Children.Add(new TextBlock { Text = about, FontSize = 12.5, LineHeight = 16.5, Foreground = Ui.Brush("Softer"), TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 4, 0, 0) });
            string kind = Edition.Folders(edition.Id).Length == 1 ? Edition.Folders(edition.Id)[0] : null;
            if (kind != null && Shell.Choice.Folders.ContainsKey(kind))
            {
                Button other = Ui.Button("LinkButton", "Other folder", delegate { Shell.Go("main", () => Shell.ChooseOtherFolder(edition.Id)); }, "Choose another folder for " + edition.Title);
                other.Margin = new Thickness(0, 3, 0, 0);
                words.Children.Add(other);
            }
            tile.Content = words;
            tile.IsChecked = on;
            Ui.Name(tile, edition.Title + ". " + about);
            if (edition.Id == "base") tile.ToolTip = "Always part of it";
        }

        string About(Edition edition)
        {
            if (Shell.Checking == edition.Id) return "Looking at the folder...";
            if (edition.Id == "base") return "The normal game with up to " + Texts.Racers(edition.Racers ?? "10240") + " racers";
            if (edition.Id == "rrif") return "Retro Rewind with Item Fever's items";
            FolderCheck found;
            if (!Shell.Choice.Folders.TryGetValue(edition.Id, out found)) return edition.Id == "rr" ? "Choose your folder" : "Choose your download";
            if (!found.Ok) return found.Problem ?? "This folder can't be used";
            if (!found.Known) return "Version " + (found.Version ?? "unknown") + ", races stay at 12 racers";
            return found.Version == null ? "Found" : "Found: version " + found.Version;
        }
    }
}
