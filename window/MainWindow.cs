using System;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Threading;

namespace Mkw100.Window
{
    // The window around the shell.
    sealed class MainWindow : System.Windows.Window
    {
        readonly Shell shell;
        readonly WindowsHost host;
        bool ending;

        public MainWindow(Start start)
        {
            Title = "MKW100";
            Width = 1000;
            Height = 560;
            MinWidth = 860;
            MinHeight = 520;
            WindowStartupLocation = WindowStartupLocation.CenterScreen;
            Background = Ui.Brush("Back");
            host = new WindowsHost(this);
            shell = new Shell(host, start);
            Content = shell.Root;
            SourceInitialized += delegate { DarkFrame(); };
            ContentRendered += delegate { shell.Go("main", shell.Begin); };
            Activated += delegate { shell.Go("look", shell.LookAgain); };
            StateChanged += delegate { shell.Minimised = WindowState == WindowState.Minimized; };
            Closing += delegate(object sender, System.ComponentModel.CancelEventArgs e) { if (!ending && !host.Closing && !shell.MayClose()) e.Cancel = true; };
            Closed += delegate { shell.StopEverything(); };
            Application.Current.SessionEnding += delegate { ending = true; };     // never keep Windows from shutting down
        }

        public Shell Shell { get { return shell; } }

        public void BringToFront()
        {
            Dispatcher.BeginInvoke(DispatcherPriority.Normal, (Action)delegate
            {
                if (WindowState == WindowState.Minimized) WindowState = WindowState.Normal;
                Activate();
                SetForegroundWindow(new WindowInteropHelper(this).Handle);
            });
        }

        // The game had to close, and the player said yes to a report there.
        public void CopyReport()
        {
            BringToFront();
            Dispatcher.BeginInvoke(DispatcherPriority.Normal, (Action)delegate { shell.Go("report", shell.ReportNow); });
        }

        // Windows draws the title bar; it only gets the colour of the list below it. Older Windows ignores what it doesn't know.
        void DarkFrame()
        {
            IntPtr window = new WindowInteropHelper(this).Handle;
            int dark = 1, colour = 0x1A1310, words = 0xC3B3AA;      // blue, green, red
            if (DwmSetWindowAttribute(window, 20, ref dark, 4) != 0) DwmSetWindowAttribute(window, 19, ref dark, 4);
            DwmSetWindowAttribute(window, 35, ref colour, 4);
            DwmSetWindowAttribute(window, 36, ref words, 4);
        }

        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr window, int attribute, ref int value, int size);

        [DllImport("user32.dll")]
        static extern bool SetForegroundWindow(IntPtr window);
    }
}
