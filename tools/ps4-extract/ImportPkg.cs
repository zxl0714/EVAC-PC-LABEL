// Linux player helper. The launcher gives this process a fresh private staging directory.
// Read game files and metadata with the same LibOrbisPkg release as the Windows tool.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Linq;
using LibOrbisPkg.PFS;
using LibOrbisPkg.PKG;
using LibOrbisPkg.Util;

internal static class ImportPkg
{
    private sealed class Input : IDisposable
    {
        public readonly FileStream Stream;
        public readonly Pkg Package;
        public readonly string Passcode;
        public readonly string Category;

        public Input(string path, string passcode)
        {
            Stream = File.OpenRead(path);
            try
            {
                Package = new PkgReader(Stream).ReadPkg();
                Passcode = passcode;
                if (!Package.CheckPasscode(passcode))
                    throw new InvalidDataException("Incorrect PKG passcode for " + Path.GetFileName(path));
                Category = Package.ParamSfo.ParamSfo["CATEGORY"].ToString();
            }
            catch
            {
                Stream.Dispose();
                throw;
            }
        }

        public void Dispose() { Stream.Dispose(); }
    }

    private static string OutputFile(string directory, string relative)
    {
        if (relative.IndexOf('\\') >= 0 ||
            relative.Split('/').Any(part => part.Length == 0 || part == "." || part == ".."))
            throw new InvalidDataException("Invalid path in PKG");
        var output = Path.Combine(directory, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(output));
        return output;
    }

    // These are the sce_sys metadata entries restored by the Windows Extract-PS4 tool.
    private static readonly HashSet<uint> Metadata = new HashSet<uint> {
        0x400, 0x401, 0x402, 0x403, 0x409, 0x1000, 0x1001, 0x1002, 0x1003, 0x1004,
        0x1005, 0x1006, 0x1008, 0x100b, 0x1200, 0x1220, 0x1240, 0x1260, 0x1280, 0x12a0, 0x12c0, 0x1400
    };

    private static void ExtractMetadata(Input input, string directory)
    {
        var seen = new HashSet<EntryId>();
        foreach (var meta in input.Package.Metas.Metas)
        {
            if (!Metadata.Contains((uint)meta.id)) continue;
            if (!seen.Add(meta.id)) throw new InvalidDataException("Duplicate PKG metadata");
            long length = meta.Encrypted ? ((long)meta.DataSize + 15) & ~15L : meta.DataSize;
            if (length > input.Stream.Length - meta.DataOffset)
                throw new InvalidDataException("Truncated PKG metadata");
            input.Stream.Position = meta.DataOffset;
            var path = OutputFile(directory, "sce_sys/" + EntryNames.IdToName[meta.id]);
            using (var output = File.Create(path))
            {
                if (meta.Encrypted)
                {
                    var bytes = new byte[checked((int)length)];
                    int offset = 0;
                    while (offset < bytes.Length)
                    {
                        int count = input.Stream.Read(bytes, offset, bytes.Length - offset);
                        if (count == 0) throw new EndOfStreamException();
                        offset += count;
                    }
                    var plain = meta.KeyIndex == 3 ? Entry.Decrypt(bytes, input.Package, meta)
                        : Entry.Decrypt(bytes, input.Package.Header.content_id, input.Passcode, meta);
                    output.Write(plain, 0, checked((int)meta.DataSize));
                }
                else
                    new SubStream(input.Stream, meta.DataOffset, length).CopyTo(output);
            }
        }
        if (!seen.Contains(EntryId.PARAM_SFO)) throw new InvalidDataException("PKG has no param.sfo");
    }

    private static void Extract(Input input, string directory, int index, int count)
    {
        var header = input.Package.Header;
        var key = Crypto.ComputeKeys(header.content_id, input.Passcode, 1);
        using (var map = MemoryMappedFile.CreateFromFile(input.Stream, null, 0,
            MemoryMappedFileAccess.Read, HandleInheritability.None, true))
        using (var image = map.CreateViewAccessor(checked((long)header.pfs_image_offset),
            checked((long)header.pfs_image_size), MemoryMappedFileAccess.Read))
        {
            var outer = new PfsReader(image, header.pfs_flags, key);
            using (var compressed = new PFSCReader(outer.GetFile("pfs_image.dat").GetView()))
                ExtractFiles(new PfsReader(compressed), directory, index, count);
        }
        ExtractMetadata(input, directory);
    }

    private static void ExtractFiles(PfsReader inner, string directory, int index, int count)
    {
        var files = inner.GetAllFiles().ToArray();
        if (files.Length == 0) throw new InvalidDataException("PKG contains no game files");
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var buffer = new byte[65536];
        long total = files.Sum(f => f.size), done = 0;
        int last = -1;
        foreach (var file in files)
        {
            const string prefix = "/uroot/";
            if (file.size < 0 || !file.FullName.StartsWith(prefix, StringComparison.Ordinal) ||
                !seen.Add(file.FullName)) throw new InvalidDataException("Invalid PKG game file");
            var path = OutputFile(directory, file.FullName.Substring(prefix.Length));
            using (var view = file.GetView())
            using (var output = File.Create(path))
            {
                for (long pos = 0; pos < file.size;)
                {
                    int bytes = (int)Math.Min(buffer.Length, file.size - pos);
                    view.Read(pos, buffer, 0, bytes);
                    output.Write(buffer, 0, bytes);
                    pos += bytes;
                    done += bytes;
                    int percent = (int)((index + (double)done / total) * 100 / count);
                    if (last != percent) { Console.WriteLine(percent); last = percent; }
                }
            }
        }
    }

    public static int Main(string[] args)
    {
        var inputs = new List<Input>();
        try
        {
            if (args.Length < 2 || args.Length > 3)
                throw new ArgumentException("Expected output directory, game PKG and optional update PKG");
            string directory = Path.GetFullPath(args[0]);
            if (Directory.Exists(directory) || File.Exists(directory))
                throw new IOException("PKG output directory already exists");
            foreach (var path in args.Skip(1))
                inputs.Add(new Input(path, Console.ReadLine()));
            if (inputs.Count == 2)
            {
                if (inputs[0].Category == "gp") inputs.Reverse();
                if (inputs[0].Category != "gd" || inputs[1].Category != "gp" ||
                    inputs[0].Package.Header.content_id != inputs[1].Package.Header.content_id)
                    throw new InvalidDataException("Select the base PKG and an update for the same game");
            }
            Directory.CreateDirectory(directory);
            for (int i = 0; i < inputs.Count; ++i) Extract(inputs[i], directory, i, inputs.Count);
            return 0;
        }
        catch (Exception error) { Console.Error.WriteLine(error.Message); return 1; }
        finally { foreach (var input in inputs) input.Dispose(); }
    }
}
