// Build tiny packages from authored data to exercise the player importer in CI.
using System;
using System.Text;
using LibOrbisPkg.GP4;
using LibOrbisPkg.PFS;
using LibOrbisPkg.PKG;
using LibOrbisPkg.SFO;

internal static class BuildImportFixture
{
    private static void Add(FSDir parent, string name, string text)
    {
        byte[] bytes = Encoding.UTF8.GetBytes(text);
        parent.Files.Add(new FSFile(stream => stream.Write(bytes, 0, bytes.Length), name, bytes.Length) { Parent = parent });
    }

    public static void Main(string[] args)
    {
        string category = args[1], id = args[2], passcode = args[3];
        var sfo = ParamSfo.DefaultGD;
        sfo["CATEGORY"] = new Utf8Value("CATEGORY", category, 4);
        sfo["CONTENT_ID"] = new Utf8Value("CONTENT_ID", id, 48);
        var root = new FSDir();
        var metadata = new FSDir { Parent = root, name = "sce_sys" };
        root.Dirs.Add(metadata);
        metadata.Files.Add(new FSFile(sfo.Write, "param.sfo", sfo.FileSize) { Parent = metadata });
        if (category == "gd") Add(root, "base-only", "base");
        Add(root, "overlaid", category == "gd" ? "long original value" : "short");
        new PkgBuilder(new PkgProperties {
            VolumeType = VolumeType.pkg_ps4_app, ContentId = id, Passcode = passcode,
            TimeStamp = new DateTime(2020, 1, 1), RootDir = root
        }).Write(args[0], message => {});
    }
}
