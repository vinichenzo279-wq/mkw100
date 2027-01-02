using System;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Interop;

namespace Mkw100.Window
{
    // What the pages need from Windows outside their own window. Tests put their own in place.
    interface IHost
    {
        string PickFolder(string title, string start);      // null: the player closed the question
        string PickGame(string title);                       // the same: a disc as a file
        string PickFileToSave(string name);
        Task Copy(string text);
        void OpenFolder(string folder);                      // these three: not on the window's thread
        void OpenWebsite(string address);
        void StartProgram(string file, string arguments, string folder);
        void Close();
    }

    sealed class WindowsHost : IHost
    {
        readonly System.Windows.Window window;
        public bool Closing { get; private set; }

        public WindowsHost(System.Windows.Window window) { this.window = window; }

        public string PickFolder(string title, string start) { return FolderPicker.Show(new WindowInteropHelper(window).Handle, title, start); }

        public string PickGame(string title)
        {
            var dialog = new Microsoft.Win32.OpenFileDialog
            {
                Title = title, CheckFileExists = true, RestoreDirectory = true, Filter = "Mario Kart Wii|*.iso;*.wbfs;*.rvz;*.wia;*.ciso;*.gcm;*.gcz|All files|*.*"
            };
            return dialog.ShowDialog(window) == true ? dialog.FileName : null;
        }

        public string PickFileToSave(string name)
        {
            var dialog = new Microsoft.Win32.SaveFileDialog { FileName = name, DefaultExt = ".txt", Filter = "Text|*.txt", OverwritePrompt = true };
            return dialog.ShowDialog(window) == true ? dialog.FileName : null;
        }

        // On a thread of its own: Windows waits up to a second when another program has the clipboard open.
        public Task Copy(string text)
        {
            var done = new TaskCompletionSource<bool>();
            var thread = new Thread(delegate()
            {
                try
                {
                    Clipboard.SetDataObject(text, true);
                    done.SetResult(true);
                }
                catch (Exception e) { done.SetException(e); }
            }) { IsBackground = true };
            thread.SetApartmentState(ApartmentState.STA);
            thread.Start();
            return done.Task;
        }

        // Folders only: a path that a script names is never started as a program.
        public void OpenFolder(string folder)
        {
            if (!Directory.Exists(folder)) throw new DirectoryNotFoundException();
            using (Process.Start(new ProcessStartInfo(folder + "\\") { UseShellExecute = true })) { }
        }

        public void OpenWebsite(string address)
        {
            if (!address.StartsWith("https://", StringComparison.Ordinal)) throw new ArgumentException(address);
            using (Process.Start(new ProcessStartInfo(address) { UseShellExecute = true })) { }
        }

        public void StartProgram(string file, string arguments, string folder)
        {
            using (Process.Start(new ProcessStartInfo(file, arguments) { UseShellExecute = false, WorkingDirectory = folder })) { }
        }

        public void Close() { Closing = true; window.Close(); }
    }

    // The folder window of today's Windows. WPF of .NET Framework has none.
    static class FolderPicker
    {
        const uint PickFolders = 0x20, FileSystemOnly = 0x40, KeepCurrentFolder = 0x8, MustExist = 0x800;
        const uint PathName = 0x80058000;

        public static string Show(IntPtr owner, string title, string start)
        {
            IFileDialog dialog = Create(title, start);
            try
            {
                if (dialog.Show(owner) != 0) return null;
                IShellItem item;
                dialog.GetResult(out item);
                string path;
                item.GetDisplayName(PathName, out path);
                return path;
            }
            finally { Marshal.FinalReleaseComObject(dialog); }
        }

        internal static IFileDialog Create(string title, string start)
        {
            var dialog = (IFileDialog)new FileOpenDialog();
            uint options;
            dialog.GetOptions(out options);
            dialog.SetOptions(options | PickFolders | FileSystemOnly | KeepCurrentFolder | MustExist);
            dialog.SetTitle(title);
            IShellItem item;
            Guid kind = typeof(IShellItem).GUID;
            if (!string.IsNullOrEmpty(start) && SHCreateItemFromParsingName(start, IntPtr.Zero, ref kind, out item) == 0) dialog.SetFolder(item);
            return dialog;
        }

        [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
        static extern int SHCreateItemFromParsingName(string path, IntPtr context, ref Guid kind, out IShellItem item);

        [ComImport, Guid("DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7")]
        class FileOpenDialog { }

        [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        internal interface IShellItem
        {
            void BindToHandler(IntPtr context, ref Guid handler, ref Guid kind, out IntPtr found);
            void GetParent(out IShellItem parent);
            void GetDisplayName(uint form, [MarshalAs(UnmanagedType.LPWStr)] out string name);
        }

        // In the order of Windows' own table, down to the last one used.
        [ComImport, Guid("42F85136-DB7E-439C-85F1-E4075D135FC8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        internal interface IFileDialog
        {
            [PreserveSig] int Show(IntPtr owner);
            void SetFileTypes(uint count, IntPtr types);
            void SetFileTypeIndex(uint index);
            void GetFileTypeIndex(out uint index);
            void Advise(IntPtr events, out uint cookie);
            void Unadvise(uint cookie);
            void SetOptions(uint options);
            void GetOptions(out uint options);
            void SetDefaultFolder(IShellItem item);
            void SetFolder(IShellItem item);
            void GetFolder(out IShellItem item);
            void GetCurrentSelection(out IShellItem item);
            void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
            void GetFileName([MarshalAs(UnmanagedType.LPWStr)] out string name);
            void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
            void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string text);
            void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string text);
            void GetResult(out IShellItem item);
        }
    }
}
