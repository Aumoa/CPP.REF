using System.Diagnostics;
using System.Reflection;
using System.Runtime.Loader;
using System.Runtime.InteropServices;
using System.Xml.Linq;

namespace BuildTool.ProjectModel;

internal static class RuleCompiler
{
    public static Assembly Compile(string root, Manifest manifest)
    {
        var directory = Path.Combine(root, "Artifacts", "Obj", "Rules", RuntimeInformation.RuntimeIdentifier);
        Directory.CreateDirectory(directory);
        var sources = manifest.Modules.Select(m => Manifest.InputPath(root, m.Rules)).Distinct().ToArray();
        foreach (var source in sources)
        {
            if (!File.Exists(source))
            {
                throw new InvalidOperationException($"Missing rules file: {source}");
            }
        }

        var project = new XElement("Project", new XAttribute("Sdk", "Microsoft.NET.Sdk"),
            new XElement("PropertyGroup",
                new XElement("TargetFramework", "net11.0"),
                new XElement("AssemblyName", "LibeProjectRules"),
                new XElement("EnableDefaultCompileItems", false),
                new XElement("ImplicitUsings", "enable"),
                new XElement("Nullable", "enable"),
                new XElement("OutputPath", "bin/")),
            new XElement("ItemGroup", sources.Select(s => new XElement("Compile", new XAttribute("Include", s)))),
            new XElement("ItemGroup", new XElement("Reference", new XAttribute("Include", "BuildTool"),
                new XElement("HintPath", typeof(Rules.ModuleRules).Assembly.Location),
                new XElement("Private", false))));
        var projectPath = Path.Combine(directory, "Rules.csproj");
        var content = project.ToString();
        if (!File.Exists(projectPath) || File.ReadAllText(projectPath) != content)
        {
            File.WriteAllText(projectPath, content);
        }

        var start = new ProcessStartInfo("dotnet")
        {
            UseShellExecute = false,
            WorkingDirectory = directory,
        };
        foreach (var arg in new[]
        {
            "build", projectPath,
            "--nologo",
            "--verbosity", "quiet",
            "--configuration", "Release",
            "-p:ImportDirectoryBuildProps=false",
            "-p:ImportDirectoryBuildTargets=false",
        })
        {
            start.ArgumentList.Add(arg);
        }

        using var process = Process.Start(start) ?? throw new InvalidOperationException("Could not start dotnet for module rules.");
        process.WaitForExit();
        if (process.ExitCode != 0)
        {
            throw new InvalidOperationException("Module rule compilation failed. See compiler diagnostics above.");
        }

        return AssemblyLoadContext.Default.LoadFromAssemblyPath(Path.Combine(directory, "bin", "net11.0", "LibeProjectRules.dll"));
    }
}
