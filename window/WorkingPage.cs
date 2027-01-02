using System;
using System.Collections.Generic;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // A job under way: how far it is, its steps, and its text when the player wants to see it.
    sealed class WorkingPage : Page
    {
        readonly TextBlock title = Ui.Text("H1", ""), progress = Ui.Text("P", ""), time = Ui.Text("P", "");
        readonly TextBlock slow = Ui.Text("P", "This step takes long. MKW100 is still working on it.");
        readonly WorkBar bar = new WorkBar { Margin = new Thickness(0, 20, 0, 9) };
        readonly DispatcherTimer second = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
        readonly StackPanel calm = new StackPanel();
        readonly UniformGrid steps = new UniformGrid { Columns = 2 };
        readonly TextBlock stepsTitle = Ui.Text("H2", "Steps"), good = Ui.Text("P", "");
        readonly LogView details = new LogView(280);
        readonly Button show, cancel;
        string stepsShown;

        public WorkingPage(Shell shell) : base(shell)
        {
            Ui.Name(bar, "Progress");
            time.Foreground = Ui.Brush("Softer");
            time.Margin = new Thickness(24, 0, 0, 0);
            DockPanel.SetDock(time, Dock.Right);
            var line = new DockPanel();
            line.Children.Add(time);
            line.Children.Add(progress);
            slow.Margin = new Thickness(0, 4, 0, 0);
            foreach (UIElement one in new UIElement[] { title, bar, line, slow, calm, details.Root }) Body.Children.Add(one);
            second.Tick += delegate { RefreshTime(); };
            Root.IsVisibleChanged += delegate { RefreshTime(); };
            calm.Children.Add(stepsTitle);
            calm.Children.Add(steps);
            TextBlock known = Ui.Text("H2", "Good to know");
            known.Margin = new Thickness(0, 10, 0, 8);
            calm.Children.Add(known);
            calm.Children.Add(good);
            show = Ui.Button("LineButton", "Show details", delegate { details.Toggle(); Refresh(); });
            cancel = Ui.Button("LineButton", "Cancel", delegate { Shell.Go("cancel", Shell.AskCancel); });
            SetFoot(show, cancel);
        }

        public override void Refresh()
        {
            Work work = Shell.Work;
            Ui.Write(title, work.Title);
            bar.Value = work.Fraction;
            string text = work.Stopping ? "Stopping..." : "*" + Math.Floor(work.Fraction * 100) + " %*   "
                + ((work.Text ?? "Starting") + (work.Text == null ? "..." : "")).Replace('*', ' ');
            if (!work.Stopping) text = Texts.WithStop(text) + " " + Texts.TimeLeft(work.SecondsLeft);
            Ui.Write(progress, text);
            RefreshTime();
            RefreshSteps(work);
            Ui.Write(good, Shell.GoodToKnow);
            calm.Visibility = details.Open ? Visibility.Collapsed : Visibility.Visible;
            details.Refresh(work.Log);
            show.Content = details.Open ? "Hide details" : "Show details";
            Ui.Name(show, (string)show.Content);
            cancel.IsEnabled = !work.Stopping;
        }

        // The clock, which also runs while the job has nothing new to say. It needs no time when nobody can see the page.
        void RefreshTime()
        {
            second.IsEnabled = Root.IsVisible && !Shell.Minimised;
            bar.Resting = Shell.Minimised;
            string now = Texts.Running(Shell.Work.Seconds());
            if (time.Text != now) time.Text = now;
            slow.Visibility = Shell.Work.Slow ? Visibility.Visible : Visibility.Collapsed;
        }

        void RefreshSteps(Work work)
        {
            string now = work.Step + "/" + string.Join("|", work.Steps.ConvertAll(s => s.Title));
            if (now == stepsShown) return;
            stepsShown = now;
            stepsTitle.Visibility = work.Steps.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            steps.Children.Clear();
            for (int i = 0; i < work.Steps.Count; i++) steps.Children.Add(Ui.Step(work.Steps[i].Title, i < work.Step, i == work.Step));
        }

        public void CloseDetails() { if (details.Open) details.Toggle(); }
    }

    // The text behind "Show details". It is only written while it is open, and a few times a second at most.
    sealed class LogView
    {
        public readonly TextBox Root = new TextBox { Style = Ui.Style("LogBox"), Margin = new Thickness(0, 18, 0, 0), Visibility = Visibility.Collapsed };
        readonly DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(250) };
        Log log;
        int shown = -1;

        public LogView(double height) { Root.Height = height; timer.Tick += delegate { timer.Stop(); Write(); }; }

        public bool Open { get { return Root.Visibility == Visibility.Visible; } }

        public void Toggle()
        {
            Root.Visibility = Open ? Visibility.Collapsed : Visibility.Visible;
            shown = -1;
        }

        public void Refresh(Log now)
        {
            if (log != now) { log = now; shown = -1; }
            if (!Open || log == null || shown == log.Written) return;
            if (shown < 0) Write();
            else if (!timer.IsEnabled) timer.Start();
        }

        void Write()
        {
            if (log == null) return;
            bool atEnd = shown < 0 || Root.VerticalOffset + Root.ViewportHeight >= Root.ExtentHeight - 20;
            shown = log.Written;
            string text = log.All;
            Root.Text = text.Length == 0 ? "Nothing yet." : text;
            // After the box has measured its new text, or it has no end to go to yet.
            if (atEnd) Root.Dispatcher.BeginInvoke(DispatcherPriority.Loaded, (Action)Root.ScrollToEnd);
        }
    }
}
