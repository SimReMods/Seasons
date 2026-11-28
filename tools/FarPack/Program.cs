// FarPack - pack a flat folder into a The Sims 1 FAR v1a archive.
//
//   dotnet run --project tools/FarPack -c Release -- <folder> <out.far>
//
// Same layout as Maxis ExpansionPack7.far:
//   header   "FAR!byAZ", u32 version = 1, u32 manifest offset            (16 bytes, little-endian)
//   data     every file back to back from offset 16, no padding
//   manifest u32 count, then per file: u32 size, u32 size, u32 offset, u32 name length, name (Latin-1, flat)
// Order: ordinal (byte-wise) sort of the file names.
// Hidden files (".*") and OS clutter are skipped; subfolders are an error. The archive is written to a temp file,
// re-read and compared member by member with the sources, then renamed into place.

using System.Buffers.Binary;
using System.Text;

static class FarPack
{
    static readonly HashSet<string> Ignored = new(StringComparer.OrdinalIgnoreCase) { "Thumbs.db", "desktop.ini" };
    static readonly Encoding Latin1 = Encoding.Latin1;

    static int Main(string[] args)
    {
        if (args.Length != 2)
        {
            Console.Error.WriteLine("usage: FarPack <folder> <out.far>");
            return 2;
        }
        try
        {
            Pack(Path.GetFullPath(args[0]), Path.GetFullPath(args[1]));
            return 0;
        }
        catch (Exception e)
        {
            Console.Error.WriteLine("FarPack: " + e.Message);
            return 1;
        }
    }

    static void Pack(string folder, string outPath)
    {
        if (!Directory.Exists(folder)) throw new Exception($"no folder {folder}");
        if (Directory.EnumerateDirectories(folder).FirstOrDefault() is { } sub)
            throw new Exception($"subfolder {sub}: a FAR v1a holds flat names only");

        var names = Directory.EnumerateFiles(folder)
            .Select(Path.GetFileName)
            .Select(n => n!)
            .Where(n => !n.StartsWith('.') && !Ignored.Contains(n))
            .OrderBy(n => n, StringComparer.Ordinal)
            .ToList();
        if (names.Count == 0) throw new Exception($"no files in {folder}");
        foreach (var n in names)
            if (!Latin1.GetString(Latin1.GetBytes(n)).Equals(n, StringComparison.Ordinal))
                throw new Exception($"file name is not Latin-1: {n}");
        var clash = names.GroupBy(n => n, StringComparer.OrdinalIgnoreCase).FirstOrDefault(g => g.Count() > 1);
        if (clash != null) throw new Exception($"names differ only in case: {string.Join(", ", clash)}");

        var tmp = outPath + ".tmp";
        var entries = new List<(string Name, uint Size, uint Offset)>();
        Directory.CreateDirectory(Path.GetDirectoryName(outPath)!);
        using (var f = new FileStream(tmp, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20))
        {
            f.Write("FAR!byAZ"u8);
            WriteU32(f, 1);
            WriteU32(f, 0);                                   // manifest offset, patched below
            foreach (var n in names)
            {
                long off = f.Position;
                using var src = File.OpenRead(Path.Combine(folder, n));
                src.CopyTo(f);
                long size = f.Position - off;
                if (f.Position > uint.MaxValue) throw new Exception("archive exceeds 4 GB");
                entries.Add((n, (uint)size, (uint)off));
            }
            long man = f.Position;
            WriteU32(f, (uint)entries.Count);
            foreach (var (n, size, off) in entries)
            {
                var nb = Latin1.GetBytes(n);
                WriteU32(f, size);
                WriteU32(f, size);
                WriteU32(f, off);
                WriteU32(f, (uint)nb.Length);
                f.Write(nb);
            }
            if (f.Position > uint.MaxValue) throw new Exception("archive exceeds 4 GB");
            f.Position = 12;
            WriteU32(f, (uint)man);
        }

        Verify(tmp, folder, names);
        File.Move(tmp, outPath, overwrite: true);
        Console.WriteLine($"{outPath}: {names.Count} files, {new FileInfo(outPath).Length} bytes, round-trip verified");
    }

    // Re-read the archive with an independent parser and compare every member with its source file.
    static void Verify(string farPath, string folder, List<string> names)
    {
        var raw = File.ReadAllBytes(farPath);
        if (!raw.AsSpan(0, 8).SequenceEqual("FAR!byAZ"u8)) throw new Exception("verify: bad signature");
        if (U32(raw, 8) != 1) throw new Exception("verify: bad version");
        int p = (int)U32(raw, 12);
        uint count = U32(raw, p); p += 4;
        if (count != names.Count) throw new Exception($"verify: {count} entries for {names.Count} files");
        for (int i = 0; i < count; i++)
        {
            uint size = U32(raw, p), size2 = U32(raw, p + 4), off = U32(raw, p + 8), len = U32(raw, p + 12);
            p += 16;
            var name = Latin1.GetString(raw, p, (int)len);
            p += (int)len;
            if (size != size2) throw new Exception($"verify: {name}: size fields differ");
            if (name != names[i]) throw new Exception($"verify: entry {i} is {name}, expected {names[i]}");
            var src = File.ReadAllBytes(Path.Combine(folder, name));
            if (!raw.AsSpan((int)off, (int)size).SequenceEqual(src)) throw new Exception($"verify: {name} differs from its source");
        }
        if (p != raw.Length) throw new Exception("verify: trailing bytes after the manifest");
    }

    static void WriteU32(Stream s, uint v)
    {
        Span<byte> b = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(b, v);
        s.Write(b);
    }

    static uint U32(byte[] b, int at) => BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(at, 4));
}
