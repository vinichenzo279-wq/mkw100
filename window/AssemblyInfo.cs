using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.Versioning;

// The framework's csc.exe does not add the target by itself; without it WPF is not sharp on a second screen.
[assembly: TargetFramework(".NETFramework,Version=v4.8", FrameworkDisplayName = ".NET Framework 4.8")]
[assembly: AssemblyTitle("MKW100")]
[assembly: AssemblyProduct("MKW100")]
[assembly: AssemblyDescription("Installs, updates and starts MKW100")]
[assembly: AssemblyVersion("1.3.3.0")]
[assembly: AssemblyFileVersion("1.3.3.0")]
[assembly: RuntimeCompatibility(WrapNonExceptionThrows = true)]
