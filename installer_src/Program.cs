using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Avalonia;
using SeasonsInstaller.Services;

namespace SeasonsInstaller;

internal static partial class Program
{
    public static Payload? Payload { get; private set; }
    public static string? PayloadError { get; private set; }

    [STAThread]
    public static int Main(string[] args)
    {
        Payload = Payload.TryOpen(out var error);
        PayloadError = error;

        if (args.Length > 0 && args[0] == "--cli")
            return Cli.Run(args[1..]);

        PrepareNativeLibraries();
        return BuildAvaloniaApp().StartWithClassicDesktopLifetime(args);
    }

    public static AppBuilder BuildAvaloniaApp() =>
        AppBuilder.Configure<App>()
            .UsePlatformDetect()
            .WithInterFont()
            .LogToTrace();

    // Avalonia's native libraries (Skia, HarfBuzz, ANGLE) are unpacked from the payload and loaded from disk. Setup
    // runs as administrator and %TEMP% is writable by every program of the user, so nothing found there is trusted:
    // every run unpacks into a new folder with a random name (a file that is already there makes Setup stop). Each
    // file is then reopened so that nobody else can change, delete or rename it, compared with what was written, and
    // only then loaded (from then on Windows itself keeps it from being changed). Folders of earlier runs are removed.
    private static void PrepareNativeLibraries()
    {
        if (!OperatingSystem.IsWindows() || Payload is null) return;
        var entries = Payload.RuntimeEntries.ToList();
        if (entries.Count == 0) return;

        var temp = Path.GetTempPath();
        foreach (var old in Directory.EnumerateDirectories(temp, "SeasonsSetup-runtime*"))
            try { Directory.Delete(old, recursive: true); } catch (Exception) { }   // in use by a running Setup: keep

        var dir = Path.Combine(temp, "SeasonsSetup-runtime-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        var open = new List<FileStream>();
        try
        {
            foreach (var entry in entries)
            {
                var path = Path.Combine(dir, entry.Name);
                byte[] written;
                using (var src = entry.Open())
                using (var dst = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                using (var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
                {
                    var buffer = new byte[1 << 16];
                    int read;
                    while ((read = src.Read(buffer, 0, buffer.Length)) > 0)
                    {
                        hash.AppendData(buffer, 0, read);
                        dst.Write(buffer, 0, read);
                    }
                    written = hash.GetHashAndReset();
                }
                // the DLL loader shares only reading, so no handle may keep write access: reopen read-only, locked
                var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
                open.Add(file);
                if (!SHA256.HashData(file).AsSpan().SequenceEqual(written))
                    throw new IOException("A file of Setup was changed while it was being unpacked:\n" + path);
            }
            SetDllDirectoryW(dir);
            foreach (var file in open.Where(f => f.Name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase)))
                NativeLibrary.TryLoad(file.Name, out _);
        }
        finally
        {
            foreach (var file in open) file.Dispose();
        }
    }

    [LibraryImport("kernel32.dll", StringMarshalling = StringMarshalling.Utf16)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool SetDllDirectoryW(string path);
}
