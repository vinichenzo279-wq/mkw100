using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;

namespace Mkw100.Window
{
    // One program without a console window, with empty standard input, whose output arrives line by line.
    // Both callbacks come from background threads; "ended" comes exactly once.
    sealed class ChildProcess
    {
        const int LongestLine = 1 << 20;
        readonly ProcessStartInfo info;
        readonly bool wholeTree;
        readonly Action<string> line;
        readonly Action<int, string> ended;
        readonly object gate = new object();
        JobObject job;
        Process process;
        bool stopped;

        // wholeTree: what it starts ends with it. False for a script that starts the game and goes away.
        public ChildProcess(string file, IEnumerable<string> arguments, string folder, IDictionary<string, string> environment,
            bool wholeTree, Action<string> line, Action<int, string> ended)
        {
            this.wholeTree = wholeTree;
            this.line = line;
            this.ended = ended;
            var utf8 = new UTF8Encoding(false);
            info = new ProcessStartInfo(file, Join(arguments))
            {
                UseShellExecute = false, CreateNoWindow = true, ErrorDialog = false,
                RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = utf8, StandardErrorEncoding = utf8
            };
            if (!string.IsNullOrEmpty(folder)) info.WorkingDirectory = folder;
            if (environment == null) return;
            foreach (var pair in environment) info.EnvironmentVariables[pair.Key] = pair.Value;
        }

        public void Start() { new Thread(Run) { IsBackground = true, Name = "child process" }.Start(); }

        // Whether the program itself is there at this moment, and not only what it has left to read.
        public bool Running
        {
            get
            {
                lock (gate)
                {
                    try { return process != null && !process.HasExited; }
                    catch (InvalidOperationException) { return false; }
                    catch (Win32Exception) { return false; }
                }
            }
        }

        public void Kill()
        {
            lock (gate) { stopped = true; End(); }
        }

        // Only under the lock. The process may just have ended by itself.
        void End()
        {
            if (job != null) { job.Terminate(); return; }
            if (process == null) return;
            try { process.Kill(); } catch (InvalidOperationException) { } catch (Win32Exception) { }
        }

        void Run()
        {
            int code = -1;
            string problem = null;
            try { code = RunToTheEnd(); }
            catch (Exception e) { problem = e.Message; }
            ended(code, problem);
        }

        int RunToTheEnd()
        {
            using (JobObject own = wholeTree ? new JobObject() : null)
            using (var child = new Process { StartInfo = info })
            {
                child.Start();
                if (own != null)
                {
                    try { own.Add(child); }
                    catch (Win32Exception) { if (!child.WaitForExit(200)) { child.Kill(); throw; } }
                }
                lock (gate) { process = child; job = own; if (stopped) End(); }
                try
                {
                    try { child.StandardInput.Close(); } catch (IOException) { }
                    Thread output = Reader(child.StandardOutput), errors = Reader(child.StandardError);
                    child.WaitForExit();
                    // A helper that stays behind (a compiler server) keeps the pipes open: don't wait for it for ever.
                    if (!Ended(output, errors, own == null ? 1000 : 3000) && own != null)
                    {
                        own.Terminate();
                        Ended(output, errors, 2000);
                    }
                    return child.ExitCode;
                }
                finally { lock (gate) { process = null; job = null; } }
            }
        }

        static bool Ended(Thread first, Thread second, int milliseconds)
        {
            var watch = Stopwatch.StartNew();
            return first.Join(milliseconds) && second.Join((int)Math.Max(0, milliseconds - watch.ElapsedMilliseconds));
        }

        // Each stream has its own thread: reading one after the other stops for good when the other pipe is full.
        Thread Reader(StreamReader reader)
        {
            var thread = new Thread(delegate()
            {
                try { ReadLines(reader, line); }
                catch (IOException) { }
                catch (ObjectDisposedException) { }
            }) { IsBackground = true, Name = "child output" };
            thread.Start();
            return thread;
        }

        // Ends a line at \n, \r\n and at \r alone, with which git redraws its progress.
        internal static void ReadLines(TextReader reader, Action<string> line)
        {
            var buffer = new char[4096];
            var text = new StringBuilder();
            bool afterReturn = false, first = true;
            int count;
            while ((count = reader.Read(buffer, 0, buffer.Length)) > 0)
            {
                for (int i = 0; i < count; i++)
                {
                    char c = buffer[i];
                    if (first) { first = false; if (c == '\uFEFF') continue; }
                    if (c == '\n' && afterReturn) { afterReturn = false; continue; }
                    afterReturn = c == '\r';
                    if (c == '\n' || c == '\r') { line(text.ToString()); text.Length = 0; continue; }
                    text.Append(c);
                    if (text.Length >= LongestLine) { line(text.ToString()); text.Length = 0; }
                }
            }
            if (text.Length > 0) line(text.ToString());
        }

        public static string Join(IEnumerable<string> arguments)
        {
            var all = new StringBuilder();
            foreach (string argument in arguments)
            {
                if (all.Length > 0) all.Append(' ');
                all.Append(Quote(argument));
            }
            return all.ToString();
        }

        // The rules of CommandLineToArgvW: backslashes count double only in front of a quote, also the closing one.
        public static string Quote(string argument)
        {
            if (argument.Length > 0 && argument.IndexOfAny(new[] { ' ', '\t', '\n', '\v', '"' }) < 0) return argument;
            var text = new StringBuilder("\"");
            int slashes = 0;
            foreach (char c in argument)
            {
                if (c == '\\') { slashes++; continue; }
                text.Append('\\', c == '"' ? slashes * 2 + 1 : slashes);
                slashes = 0;
                text.Append(c);
            }
            return text.Append('\\', slashes * 2).Append('"').ToString();
        }
    }
}
