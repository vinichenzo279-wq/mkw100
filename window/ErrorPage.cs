using System;
using System.Windows;
using System.Windows.Controls;

namespace Mkw100.Window
{
    // What went wrong, for the error page.
    sealed class Trouble
    {
        public string Headline;             // "The installation stopped"
        public Failure Failure;
        public Func<System.Threading.Tasks.Task> Retry;
        public Log Log;
        public string ForReport = "";       // what only the report needs, like the text of an exception
    }

    // One plain sentence, and the button that helps.
    sealed class ErrorPage : Page
    {
        readonly TextBlock title = Ui.Text("H1", ""), calm = Ui.Text("P", "");
        readonly StackPanel what = new StackPanel(), words = new StackPanel();
        readonly LogView details = new LogView(204);
        readonly TextBlock copied = Ui.Text("P", "");
        Button show;
        Trouble shownTrouble;
        string shownFoot;

        public ErrorPage(Shell shell) : base(shell)
        {
            var head = new DockPanel();
            head.Children.Add(Ui.ErrorSign());
            var lines = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            lines.Children.Add(title);
            lines.Children.Add(calm);
            head.Children.Add(lines);
            Body.Children.Add(head);
            Body.Children.Add(Ui.Text("H2", "What happened"));
            Body.Children.Add(what);
            words.Children.Add(Ui.Text("H2", "Does it happen again?"));
            words.Children.Add(Ui.Text("P", "Press *Copy report*, then *Write to us*, and paste it there. It has the version, the reason and the end of the log, but not your user name."));
            Button write = HelpPage.WriteToUs(shell);
            write.HorizontalAlignment = HorizontalAlignment.Left;
            write.Margin = new Thickness(0, 8, 0, 0);
            words.Children.Add(write);
            Body.Children.Add(words);
            copied.Margin = new Thickness(0, 10, 0, 0);
            Body.Children.Add(copied);
            Body.Children.Add(details.Root);
        }

        public override void Refresh()
        {
            Trouble trouble = Shell.Trouble;
            Failure failure = trouble.Failure;
            // On a new PC there is no game that could work, and the folder's scripts say so with "game_ok" as well.
            bool installed = (Shell.State != null && Shell.State.Main != null) || Shell.CanGoBack != null;
            Ui.Write(title, trouble.Headline);
            Ui.Write(calm, !installed ? "Nothing was lost. You can try again at any time."
                : failure.GameOk ? "Your game still works, nothing was lost." : "The game may not start until this is done. Your saves are safe.");
            if (shownTrouble != trouble)
            {
                shownTrouble = trouble;
                if (details.Open) details.Toggle();
                ScrollToTop();
            }
            what.Children.Clear();
            what.Children.Add(Ui.Row(Mark.None, failure.Title, failure.Hint));
            string foot = failure.Id + "|" + failure.Action + "|" + failure.GameOk + "|" + installed + "|" + (Shell.CanGoBack ?? "") + "|" + string.Join(" ", Shell.UpdateRest);
            if (foot != shownFoot) { shownFoot = foot; BuildFoot(failure); }
            Ui.Write(copied, Shell.ReportNote);
            copied.Visibility = string.IsNullOrEmpty(Shell.ReportNote) ? Visibility.Collapsed : Visibility.Visible;
            words.Visibility = details.Open ? Visibility.Collapsed : Visibility.Visible;
            details.Refresh(trouble.Log);
            show.Content = details.Open ? "Hide details" : "Show details";
            Ui.Name(show, (string)show.Content);
            show.Visibility = trouble.Log != null && trouble.Log.Written > 0 ? Visibility.Visible : Visibility.Collapsed;
        }

        void BuildFoot(Failure failure)
        {
            Button main = HelpingButton(failure.Action), other = null;
            bool back = main == null;
            if (back) main = Ui.Button("MiddleButton", "Back", Shell.LeaveTrouble);
            if (failure.Action == "get_wiicompiled")
                other = Ui.Button("Button", "Choose folder", delegate { Shell.Go("main", Shell.ChooseWiiCompiledAndRetry); }, "Choose the WiiCompiled folder");
            if (failure.Id == "wrong-disc" && failure.Action == "choose_game")
                other = Ui.Button("Button", "Other WiiCompiled", delegate { Shell.Go("main", Shell.ChooseWiiCompiledAndRetry); }, "Choose another WiiCompiled folder");
            if (failure.Action == "choose_mod" && Shell.UpdateRest.Count > 0)
                other = Ui.Button("Button", "Update without it", delegate { Shell.Go("main", () => Shell.Update(Shell.UpdateRest)); });
            Main = main;
            // Where another button says what helps, it would only be in the way.
            bool previous = Shell.CanGoBack != null && failure.Action != "previous" && (!failure.GameOk || back || failure.Action == "retry");
            show = Ui.Button("LineButton", "Show details", delegate { details.Toggle(); Refresh(); });
            SetFoot(main, other,
                Ui.Button("Button", "Copy report", delegate { Shell.Go("report", Shell.CopyReport); }), show,
                previous ? Ui.Button("LineButton", "Previous version", delegate { Shell.Go("main", () => Shell.GoBack(Shell.CanGoBack)); }) : null,
                back ? null : Ui.Button("LineButton", "Back", Shell.LeaveTrouble));
        }

        // The "action" of a failed event. Null: nothing here helps, only the hint.
        Button HelpingButton(string action)
        {
            switch (action)
            {
                case "retry":
                case "close_game":
                case "free_space": return Help("Try again", Shell.Retry);
                case "choose_wiicompiled": return Help("Choose WiiCompiled folder", Shell.ChooseWiiCompiledAndRetry);
                case "get_wiicompiled": return Help("Get WiiCompiled", () => Shell.OpenWebsite(Places.WiiCompiled));
                case "choose_game": return Help("Choose your European game file", Shell.ChooseGameAndRetry);
                case "install_tools": return Help("Install what is missing", Shell.InstallToolsAndRetry, "accepts the licences");
                case "choose_mod": return Help("Choose another folder", Shell.ChooseModAndRetry);
                case "update": return Help("Update MKW100", () => Shell.Update(null));
                case "previous": return Shell.CanGoBack == null ? null : Help("Previous version", () => Shell.GoBack(Shell.CanGoBack));
                case "download_again": return Help("Download MKW100 again", Shell.DownloadAgain);
                default: return null;
            }
        }

        Button Help(string text, Func<System.Threading.Tasks.Task> work, string under = null) { return Ui.Button("MiddleButton", text, delegate { Shell.Go("main", work); }, null, under); }
    }
}
