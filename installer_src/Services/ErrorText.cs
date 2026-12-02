using System.Runtime.InteropServices;

namespace SeasonsInstaller.Services;

/// <summary>
/// The exe is built with UseSystemResourceKeys (smaller), so .NET's own exception messages are bare resource keys,
/// e.g. "UnauthorizedAccess_IODenied_Path, C:\...". This turns them back into readable text, using Windows' own
/// wording for the error code ("Access is denied.") followed by the path. Our own messages are left as they are.
/// </summary>
internal static class ErrorText
{
    public static string Describe(Exception ex)
    {
        var message = ex.Message ?? "";
        var comma = message.IndexOf(", ", StringComparison.Ordinal);
        var key = comma > 0 ? message[..comma] : message;
        if (key.Length == 0 || key.Contains(' ') || !key.Contains('_')) return message;   // already readable

        var detail = comma > 0 ? message[(comma + 2)..] : "";
        var text = (ex.HResult & unchecked((int)0xFFFF0000)) == unchecked((int)0x80070000)   // a Windows error code
            ? Marshal.GetPInvokeErrorMessage(ex.HResult & 0xFFFF).Trim()
            : "Error: " + key;
        return detail.Length > 0 ? text + "\n" + detail : text;
    }

    /// <summary>Runs a file operation; when its error does not name the file (File.Move often does not), adds it.</summary>
    public static void WithPath(string path, Action action)
    {
        try
        {
            action();
        }
        catch (UnauthorizedAccessException ex) when (!ex.Message.Contains(path, StringComparison.OrdinalIgnoreCase))
        {
            throw new UnauthorizedAccessException(Describe(ex) + "\n" + path, ex);
        }
        catch (IOException ex) when (!ex.Message.Contains(path, StringComparison.OrdinalIgnoreCase))
        {
            throw new IOException(Describe(ex) + "\n" + path, ex) { HResult = ex.HResult };
        }
    }
}
