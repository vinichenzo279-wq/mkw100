using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // What the "Play" page shows.
    enum View { Wait, Get, SetUp, Working, Ready, Trouble }

    // What the program was started with.
    sealed class Start
    {
        public string Repo;         // the MKW100 folder, or null
        public string JobScript;    // normally the folder's own; MKW100_WINDOW_JOBS names another one
        public bool HandOver;       // this program is not the folder's own window: build and start that one
        public string ProgramFile;
        public string Found;        // a folder from before 1.3, without scripts for this window
        public bool Report;         // the game had to close and the player wants the report: copy it as soon as there is a page
    }

    // Everything inside the window: the list on the left, the page, the question on top of it, and what goes on. It does not
    // know the window itself, so that the pictures and the self-test work without one.
    sealed partial class Shell
    {
        readonly IHost host;
        readonly Start start;
        readonly Dispatcher dispatcher = Dispatcher.CurrentDispatcher;
        readonly Dictionary<string, RadioButton> tabs = new Dictionary<string, RadioButton>();
        readonly Dictionary<string, Page> pages = new Dictionary<string, Page>();
        readonly HashSet<string> busy = new HashSet<string>();
        readonly TextBlock version;
        readonly ContentControl place;
        readonly Grid everything, question;
        readonly TextBlock questionTitle, questionText;
        readonly WrapPanel questionButtons;
        TaskCompletionSource<int> answer;
        int escape;                 // what Esc answers
        IInputElement focusBefore;
        bool choosing, minimised;
        Page shown;

        public readonly Grid Root;
        public View View { get; private set; }
        public string PageName { get; private set; }
        public bool Minimised { get { return minimised; } set { minimised = value; Refresh(); } }      // then nothing on the page moves

        public string Repo { get { return start.Repo; } }
        public AppState State { get; internal set; }
        public News News { get; internal set; }
        public Choice Choice = new Choice();
        public Work Work = new Work();
        public Trouble Trouble;
        public Target Target = new Target { Folder = Places.UsualFolder };
        public bool GitFound;
        public string Notice, ReportNote, ShortcutNote, Checking, Waiting = "MKW100 looks at what is on this PC.";
        public readonly Dictionary<string, string> ToolMessages = new Dictionary<string, string>();

        public Shell(IHost host, Start start)
        {
            this.host = host;
            this.start = start;
            Root = (Grid)Ui.Load("Main.xaml");
            everything = (Grid)Root.FindName("Everything");
            place = (ContentControl)Root.FindName("Page");
            version = (TextBlock)Root.FindName("Version");
            question = (Grid)Root.FindName("Question");
            questionTitle = (TextBlock)Root.FindName("QuestionTitle");
            questionText = (TextBlock)Root.FindName("QuestionText");
            questionButtons = (WrapPanel)Root.FindName("QuestionButtons");
            foreach (string name in new[] { "Play", "Race", "Mii", "Gecko", "Versions", "Help" })
            {
                string page = name;
                var tab = (RadioButton)Root.FindName(name);
                tabs[name] = tab;
                tab.Checked += delegate { if (!choosing) ShowPage(page); };
            }
            Root.PreviewKeyDown += OnKey;
            PageName = "Play";
            View = View.Wait;
            Refresh();
        }

        Page NewPage(string name)
        {
            switch (name)
            {
                case "Race": return new ToolPage(this, name, "Start a race", new[] {
                    "Choose the track, your driver, the number of racers, the laps and the items, and start right into the race.",
                    "Your choices are remembered, and you can keep them under a name of their own." }, "Choose a race", false, () => RunTool("Race", "start-race.ps1"));
                case "Mii": return new ToolPage(this, name, "My Mii", new[] {
                    "Race with your own Mii. MKW100 finds the Miis of Dolphin on this PC and opens Mii files from a Wii.",
                    "Afterwards choose it in the game: licence settings, Change Mii.", "Miis from a 3DS, Wii U or Switch don't work." }, "Choose a Mii", false, () => RunTool("Mii", "my-mii.ps1"));
                case "Gecko": return new ToolPage(this, name, "Gecko codes", new[] {
                    "Gecko codes are small changes to the game that other players have written. Open a list of codes that you have, and tick the ones you want.",
                    "MKW100 says which ones it can use and builds a version of the game with them. It gets its own Play button, and your normal game stays as it is." }, "Choose codes", true, ChooseCodes);
                case "Versions": return new VersionsPage(this);
                case "Help": return new HelpPage(this);
                case "Wait": return new WaitPage(this);
                case "Get": return new GetPage(this);
                case "SetUp": return new SetUpPage(this);
                case "Working": return new WorkingPage(this);
                case "Ready": return new ReadyPage(this);
                default: return new ErrorPage(this);
            }
        }

        public void ShowPage(string name)
        {
            if (!tabs[name].IsEnabled) name = "Play";
            PageName = name;
            ReportNote = ShortcutNote = null;
            Refresh();
            shown.ScrollToTop();
        }

        void SetView(View view)
        {
            View = view;
            if (view != View.Wait) PageName = PageName == "Help" && view == View.Working ? "Help" : "Play";
            ReportNote = ShortcutNote = null;
            Refresh();
            shown.ScrollToTop();
        }

        // For the pictures and the tests: a state, without anything being started.
        internal void Pose(View view, AppState state = null, string page = "Play")
        {
            if (state != null) { State = state; Choice.Fill(state); }
            if (GoodToKnow == null) GoodToKnow = InstallNote;
            SetView(view);
            ShowPage(page);
        }

        // Brings the whole window up to date. Cheap enough to call after every change.
        public void Refresh()
        {
            bool installed = State != null && State.Main != null && View != View.Working && View != View.Wait && View != View.Get;
            foreach (string name in new[] { "Race", "Mii", "Gecko", "Versions" }) tabs[name].IsEnabled = installed;
            if (!tabs[PageName].IsEnabled) PageName = "Play";
            choosing = true;
            tabs[PageName].IsChecked = true;
            choosing = false;
            Ui.Write(version, VersionText());
            string key = PageName == "Play" ? View.ToString() : PageName;
            Page page;
            if (!pages.TryGetValue(key, out page)) pages[key] = page = NewPage(key);
            page.Refresh();
            shown = page;
            if (place.Content != page.Root) place.Content = page.Root;
        }

        string VersionText()
        {
            string first = State != null && State.Version != null ? "Version " + Texts.Version(State.Version) : "Version 1.3";
            if (View == View.Working) return first + "\n" + Work.Doing;
            if (View == View.Wait) return first;
            if (State == null || State.Main == null) return first + "\nnot installed yet";
            if (News == null || News.Problem != null) return first;
            return first + "\n" + (News.Available ? News.Newest + " available" : "up to date");
        }

        // One thing at a time for each key, so a second click does nothing. Whatever goes wrong unexpectedly ends on the
        // error page.
        public async void Go(string key, Func<Task> work)
        {
            if (!busy.Add(key)) return;
            try
            {
                Refresh();
                await work();
            }
            catch (Exception e) { ShowCrash(e); }
            finally
            {
                busy.Remove(key);
                Refresh();
            }
        }

        public bool IsBusy(string key) { return busy.Contains(key); }

        // Something nobody thought of. The window stays, and the report says where it was.
        public void ShowCrash(Exception e)
        {
            Trouble = new Trouble
            {
                Headline = "Something unexpected happened", ForReport = Report.Describe(e), Log = Work.Log, Retry = LoadState,
                Failure = new Failure { Id = "window", Title = "This window made a mistake.", Hint = "Press Copy report and send it to us, please. Then try again, or close the window and open it anew.", Action = "retry" }
            };
            CloseQuestion();
            SetView(View.Trouble);
        }

        // A question on top of the page. The first button is the one for Enter, the last one is for Esc.
        public Task<int> Ask(string title, string text, params string[] buttons) { return Ask(buttons.Length - 1, title, text, buttons); }

        // Before something is stopped or lost, Esc must be the harmless button instead: onEscape is its number.
        public Task<int> Ask(int onEscape, string title, string text, params string[] buttons)
        {
            CloseQuestion();
            escape = onEscape;
            var mine = new TaskCompletionSource<int>();
            answer = mine;
            questionTitle.Text = title;
            Ui.Write(questionText, text);
            questionButtons.Children.Clear();
            for (int i = 0; i < buttons.Length; i++)
            {
                int number = i;
                Button button = Ui.Button(i == 0 ? "YellowButton" : "LineButton", buttons[i], delegate { Answer(number); });
                button.Margin = new Thickness(0, 0, 12, 0);
                button.IsDefault = i == 0;
                AutomationProperties.SetHelpText(button, title + ". " + text.Replace("*", ""));
                questionButtons.Children.Add(button);
            }
            if (question.Visibility != Visibility.Visible) focusBefore = Keyboard.FocusedElement;
            everything.IsEnabled = false;       // neither the mouse nor Tab nor Enter reach the page below
            question.Visibility = Visibility.Visible;
            dispatcher.BeginInvoke(DispatcherPriority.Input, (Action)delegate { if (questionButtons.Children.Count > 0) questionButtons.Children[0].Focus(); });
            return mine.Task;
        }

        public bool IsAsking { get { return answer != null; } }

        void Answer(int number)
        {
            TaskCompletionSource<int> open = answer;
            if (open == null) return;
            answer = null;
            question.Visibility = Visibility.Collapsed;
            questionButtons.Children.Clear();
            everything.IsEnabled = true;
            if (focusBefore is UIElement) ((UIElement)focusBefore).Focus();
            focusBefore = null;
            open.SetResult(number);
        }

        // Esc, or something else has happened meanwhile.
        void CloseQuestion() { if (answer != null) Answer(escape); }

        void OnKey(object sender, KeyEventArgs e)
        {
            if (e.Key == Key.Escape && IsAsking) { CloseQuestion(); e.Handled = true; }
            else if ((e.Key == Key.PageDown || e.Key == Key.PageUp) && !(e.OriginalSource is TextBox) && !IsAsking)
            {
                shown.ScrollBy(e.Key == Key.PageDown ? 1 : -1);
                e.Handled = true;
            }
        }
    }
}
