using System;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace Mkw100.Window
{
    // One window for one MKW100 folder. A second start only brings the first window to the front, or has it copy a report.
    sealed class SingleCopy : IDisposable
    {
        readonly EventWaitHandle show, report;
        readonly RegisteredWaitHandle waiting, waitingForReport;

        SingleCopy(EventWaitHandle show, EventWaitHandle report, Action onShow, Action onReport)
        {
            this.show = show;
            this.report = report;
            waiting = ThreadPool.RegisterWaitForSingleObject(show, delegate { onShow(); }, null, Timeout.Infinite, false);
            waitingForReport = ThreadPool.RegisterWaitForSingleObject(report, delegate { onReport(); }, null, Timeout.Infinite, false);
        }

        // Null when this folder has a window already; it was told what to do.
        public static SingleCopy Take(string folder, Action onShow, Action onReport = null, bool wantsReport = false)
        {
            bool first, ignored;
            var show = new EventWaitHandle(false, EventResetMode.AutoReset, Name(folder), out first);
            var report = new EventWaitHandle(false, EventResetMode.AutoReset, Name(folder) + "-report", out ignored);
            if (first) return new SingleCopy(show, report, onShow, onReport ?? onShow);
            AllowSetForegroundWindow(-1);   // without this Windows only lets the other window blink
            (wantsReport ? report : show).Set();
            report.Dispose();
            show.Dispose();
            return null;
        }

        static string Name(string folder)
        {
            using (var sha = SHA256.Create())
            {
                byte[] hash = sha.ComputeHash(Encoding.UTF8.GetBytes((folder ?? "").TrimEnd('\\').ToUpperInvariant()));
                return @"Local\MKW100-window-" + BitConverter.ToString(hash, 0, 8).Replace("-", "");
            }
        }

        public void Dispose()
        {
            waiting.Unregister(null);
            waitingForReport.Unregister(null);
            show.Dispose();
            report.Dispose();
        }

        [DllImport("user32.dll")]
        static extern bool AllowSetForegroundWindow(int process);
    }
}
