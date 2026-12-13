using System.IO.Compression;
using BuildTool.Installations;
using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal static class AndroidPackage
{
    private const string TargetSdk = "36";

    public static async Task<string> CreateAsync(EvaluatedProject project, string staging, string keyDirectory,
        AndroidNdkInstallation ndk, string library, string? content, CancellationToken cancellationToken)
    {
        var sdk = Home("ANDROID_HOME");
        var jdk = Path.Combine(Home("JAVA_HOME"), "bin");
        var tools = Path.Combine(sdk, "build-tools", "36.0.0");
        var platform = RequireFile(Path.Combine(sdk, "platforms", "android-" + TargetSdk, "android.jar"));
        var signer = RequireFile(Path.Combine(tools, "lib", "apksigner.jar"));
        var java = Executable(jdk, "java");
        var aapt = Executable(tools, "aapt2");
        var align = Executable(tools, "zipalign");
        var nm = Executable(Path.GetDirectoryName(ndk.Compiler)!, "llvm-nm");
        Directory.CreateDirectory(staging);

        Task<string> Run(string tool, params string[] arguments) =>
            new NativeCommand(tool, arguments, staging, new Dictionary<string, string>(), Utf8Output: true)
                .RunAsync(cancellationToken);

        // A shared library can link successfully even if it has only a console entry point.
        var exports = await Run(nm, "-D", "--defined-only", "--extern-only", "--just-symbol-name", library);
        if (!exports.Split(['\r', '\n']).Contains("ANativeActivity_onCreate", StringComparer.Ordinal))
        {
            throw new InvalidOperationException("Android NativeActivity requires an exported ANativeActivity_onCreate.");
        }

        var name = project.Manifest.Name;
        await File.WriteAllTextAsync(Path.Combine(staging, "AndroidManifest.xml"), $$"""
            <manifest xmlns:android="http://schemas.android.com/apk/res/android"
                package="dev.libe.{{name.ToLowerInvariant()}}" android:versionCode="1" android:versionName="1.0">
                <uses-sdk android:minSdkVersion="{{AndroidNdkInstallation.ApiLevel}}" android:targetSdkVersion="{{TargetSdk}}" />
                <application android:label="{{name}}" android:hasCode="false" android:extractNativeLibs="false"
                    android:debuggable="true" android:allowBackup="false">
                    <activity android:name="android.app.NativeActivity" android:exported="true">
                        <meta-data android:name="android.app.lib_name" android:value="main" />
                        <intent-filter>
                            <action android:name="android.intent.action.MAIN" />
                            <category android:name="android.intent.category.LAUNCHER" />
                        </intent-filter>
                    </activity>
                </application>
            </manifest>
            """, cancellationToken);

        await Run(aapt, "link", "-I", platform, "--manifest", "AndroidManifest.xml", "-o", "base.apk");
        using (var archive = ZipFile.Open(Path.Combine(staging, "base.apk"), ZipArchiveMode.Update))
        {
            await AddFileAsync(archive, "lib/arm64-v8a/libmain.so", library, cancellationToken);
            if (content is not null)
            {
                await AddContentAsync(archive, content, cancellationToken);
            }
        }
        await Run(align, "-f", "-P", "16", "4", "base.apk", "aligned.apk");

        var key = await GetDebugKeyAsync(jdk, keyDirectory, cancellationToken);
        var signed = project.Target.Name + "-development.apk";
        await Run(java, "-jar", signer, "sign", "--ks", key, "--ks-key-alias", "androiddebugkey",
            "--ks-pass", "pass:android", "--key-pass", "pass:android", "--v4-signing-enabled", "false",
            "--out", signed, "aligned.apk");
        await Run(java, "-jar", signer, "verify", signed);
        await Run(align, "-c", "-P", "16", "4", signed);
        return Path.Combine(staging, signed);
    }

    internal static async Task AddContentAsync(ZipArchive archive, string content, CancellationToken cancellationToken)
    {
        // The NDK asset manager cannot enumerate a directory tree recursively.
        var paths = new List<string>();
        foreach (var file in Directory.EnumerateFiles(content, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            var path = Path.GetRelativePath(content, file).Replace(Path.DirectorySeparatorChar, '/');
            if (path.IndexOfAny(['\r', '\n', '\\']) >= 0)
            {
                throw new InvalidDataException($"Unsupported Android asset path: {path}");
            }
            await AddFileAsync(archive, "assets/" + path, file, cancellationToken);
            paths.Add(path);
        }

        var index = archive.CreateEntry("assets/Content.txt", CompressionLevel.NoCompression);
        await using var writer = new StreamWriter(index.Open());
        await writer.WriteAsync(string.Join('\n', paths).AsMemory(), cancellationToken);
    }

    private static async Task AddFileAsync(ZipArchive archive, string path, string source, CancellationToken cancellationToken)
    {
        var entry = archive.CreateEntry(path, CompressionLevel.NoCompression);
        await using var output = entry.Open();
        await using var input = File.OpenRead(source);
        await input.CopyToAsync(output, cancellationToken);
    }

    // Share the test identity across clean builds and targets of this game.
    private static async Task<string> GetDebugKeyAsync(string jdk, string keyDirectory, CancellationToken cancellationToken)
    {
        var key = Path.Combine(keyDirectory, "debug.keystore");
        if (File.Exists(key))
        {
            return key;
        }

        Directory.CreateDirectory(keyDirectory);
        var temporary = key + "." + Guid.NewGuid().ToString("N");
        try
        {
            await new NativeCommand(Executable(jdk, "keytool"),
                ["-genkeypair", "-keystore", temporary, "-alias", "androiddebugkey",
                    "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", "CN=Android Debug,O=Android,C=US",
                    "-storepass", "android", "-keypass", "android", "-noprompt"],
                keyDirectory, new Dictionary<string, string>(), Utf8Output: true).RunAsync(cancellationToken);
            try
            {
                File.Move(temporary, key);
            }
            catch (IOException) when (File.Exists(key))
            {
                // Another target published its key first.
            }
        }
        finally
        {
            File.Delete(temporary);
        }

        return key;
    }

    private static string Home(string variable) =>
        Environment.GetEnvironmentVariable(variable) is { Length: > 0 } path && Directory.Exists(path)
            ? Path.GetFullPath(path) : throw new InvalidOperationException($"Set {variable} for Android APK packaging.");

    private static string Executable(string directory, string name) =>
        RequireFile(Path.Combine(directory, OperatingSystem.IsWindows() ? name + ".exe" : name));

    private static string RequireFile(string path) => File.Exists(path) ? path :
        throw new FileNotFoundException($"Missing Android packaging input: {path}");
}
