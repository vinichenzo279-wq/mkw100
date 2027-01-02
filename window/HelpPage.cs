using System.Windows;
using System.Windows.Controls;

namespace Mkw100.Window
{
    // The report to send, the folders, and the few things a new player has to know.
    sealed class HelpPage : Page
    {
        readonly TextBlock copied = Ui.Text("P", ""), shortcut = Ui.Text("P", "");
        readonly StackPanel folders = new StackPanel();
        readonly WrapPanel folderButtons = new WrapPanel();

        public HelpPage(Shell shell) : base(shell)
        {
            Body.Margin = new Thickness(30, 22, 30, 22);
            Body.Children.Add(Ui.Text("H1", "Help"));
            Body.Children.Add(Ui.Text("H2", "Something does not work?"));
            Body.Children.Add(Ui.Text("P", "Press *Copy report*, then *Write to us*, and paste it there. It has your version, your PC and the end of the log, but not your user name."));
            var report = new WrapPanel { Margin = new Thickness(0, 6, 0, 0) };
            Button copy = Ui.Button("YellowButton", "Copy report", delegate { Shell.Go("report", Shell.CopyReport); });
            Add(report, copy);
            Add(report, Ui.Button("Button", "Save as file", delegate { Shell.Go("report", Shell.SaveReport); }, "Save the report as a file"));
            Add(report, WriteToUs(Shell));
            Body.Children.Add(report);
            copied.Margin = new Thickness(0, 10, 0, 0);
            Body.Children.Add(copied);

            folders.Children.Add(Ui.Text("H2", "Folders and shortcut"));
            Folder("Saves", "saves");
            Folder("Recordings", "recordings");
            Folder("Game logs", "logs");
            Folder("My Stuff", "mystuff");
            Folder("Game folder", "folder");
            Add(folderButtons, Ui.Button("LineButton", "Shortcut on the desktop", delegate { Shell.Go("shortcut", Shell.AddShortcut); }, "Make a shortcut on the desktop"));
            folderButtons.Margin = new Thickness(0, -8, 0, 0);
            folders.Children.Add(folderButtons);
            shortcut.Margin = new Thickness(0, 10, 0, 0);
            folders.Children.Add(shortcut);
            Body.Children.Add(folders);

            Body.Children.Add(Ui.Text("H2", "Good to know"));
            Body.Children.Add(Ui.Text("P", "*F10* in the game opens the menu for racers, items and everything else.\n"
                + "Your own tracks, textures and music go into the folder *My Stuff*, with the names of the game's files. The game uses them from its next start on.\n"
                + "Start with about 100 racers. More need a faster PC.\n"
                + "The first start after an installation takes one to three minutes.\n"
                + "In the game, first create a licence. Your saves from Dolphin are not changed.\n"
                + "Online with friends (still being tested): press *F10* in the main menu, then Online. Everybody needs the same version."));
            Main = copy;
        }

        void Folder(string text, string what) { Add(folderButtons, Ui.Button("LineButton", text, delegate { Shell.Go("open", () => Shell.Open(what)); }, "Open the folder: " + text)); }

        // The page for reports on GitHub: here and where something went wrong.
        public static Button WriteToUs(Shell shell)
        {
            return Ui.Button("LineButton", "Write to us", delegate { shell.Go("open", () => shell.OpenWebsite(Places.Website + "/issues/new/choose")); }, "Open the page for problems and questions on GitHub");
        }

        static void Add(Panel line, FrameworkElement one)
        {
            one.Margin = new Thickness(0, 8, 12, 0);
            line.Children.Add(one);
        }

        public override void Refresh()
        {
            folders.Visibility = Shell.State == null ? Visibility.Collapsed : Visibility.Visible;
            Show(copied, Shell.ReportNote);
            Show(shortcut, Shell.ShortcutNote);
        }

        static void Show(TextBlock block, string note)
        {
            Ui.Write(block, note);
            block.Visibility = string.IsNullOrEmpty(note) ? Visibility.Collapsed : Visibility.Visible;
        }
    }
}
