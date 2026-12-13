using BuildTool.Installations;
using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal static class IosPackage
{
    public static async Task<string> CreateAsync(EvaluatedProject project, string staging, string executable,
        string? content, CancellationToken cancellationToken)
    {
        var simulator = project.Platform == "iOSSimulator";
        var name = project.Manifest.Name;
        var identifier = "dev.libe." + name.ToLowerInvariant().Replace('_', '-');
        var bundle = Path.Combine(staging, project.Target.Name + ".app");
        Directory.CreateDirectory(bundle);
        if (content is not null)
        {
            Directory.Move(content, Path.Combine(bundle, "Content"));
        }
        File.Copy(executable, Path.Combine(bundle, name));
        await File.WriteAllTextAsync(Path.Combine(bundle, "Info.plist"), $$"""
            <?xml version="1.0" encoding="UTF-8"?>
            <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
            <plist version="1.0">
            <dict>
                <key>CFBundleIdentifier</key><string>{{identifier}}</string>
                <key>CFBundleExecutable</key><string>{{name}}</string>
                <key>CFBundleName</key><string>{{name}}</string>
                <key>CFBundlePackageType</key><string>APPL</string>
                <key>CFBundleVersion</key><string>1</string>
                <key>CFBundleShortVersionString</key><string>1.0</string>
                <key>CFBundleSupportedPlatforms</key>
                <array><string>{{(simulator ? "iPhoneSimulator" : "iPhoneOS")}}</string></array>
                <key>MinimumOSVersion</key><string>{{AppleClangInstallation.IosMinimumVersion}}</string>
                <key>UIDeviceFamily</key><array><integer>1</integer><integer>2</integer></array>
                <key>UILaunchScreen</key><dict/>
                <key>UIApplicationSceneManifest</key>
                <dict>
                    <key>UIApplicationSupportsMultipleScenes</key><false/>
                    <key>UISceneConfigurations</key><dict/>
                </dict>
                <key>UISupportedInterfaceOrientations</key>
                <array>
                    <string>UIInterfaceOrientationPortrait</string>
                    <string>UIInterfaceOrientationLandscapeLeft</string>
                    <string>UIInterfaceOrientationLandscapeRight</string>
                    <string>UIInterfaceOrientationPortraitUpsideDown</string>
                </array>
            </dict>
            </plist>
            """, cancellationToken);

        if (simulator)
        {
            Task<string> Codesign(params string[] arguments) =>
                new NativeCommand("/usr/bin/codesign", arguments, staging, new Dictionary<string, string>())
                    .RunAsync(cancellationToken);
            await Codesign("--force", "--sign", "-", "--timestamp=none", bundle);
            await Codesign("--verify", "--strict", bundle);
        }
        return bundle;
    }
}
