using System.Collections.Immutable;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.Loader;
using System.Runtime.InteropServices;
using System.Xml.Linq;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record CompiledModuleRule(string FilePath, Type Type);

internal static class RuleCompiler
{
    public static ImmutableArray<CompiledModuleRule> Load(string root, ImmutableArray<string> sources)
    {
        var assembly = Compile(root, sources);
        var types = assembly.GetTypes()
            .Where(type => !type.IsAbstract && typeof(ModuleRules).IsAssignableFrom(type))
            .OrderBy(type => type.FullName, StringComparer.Ordinal)
            .ToArray();
        var rules = ImmutableArray.CreateBuilder<CompiledModuleRule>();
        foreach (var source in sources)
        {
            var name = Path.GetFileName(source)[..^".Module.cs".Length];
            var candidates = types.Where(type => type.Name == name).ToArray();
            if (candidates.Length != 1)
            {
                throw new InvalidOperationException($"Rule file {source} requires exactly one concrete ModuleRules type named '{name}'; found {candidates.Length}.");
            }

            var type = candidates[0];
            if (!type.IsVisible || type.ContainsGenericParameters || type.GetConstructor(Type.EmptyTypes) is null)
            {
                throw new InvalidOperationException($"Rule type '{type.FullName}' must be public, non-generic, and have a public parameterless constructor.");
            }

            rules.Add(new(source, type));
        }

        if (rules.Select(rule => rule.Type).Distinct().Count() != types.Length ||
            rules.Select(rule => rule.Type).Distinct().Count() != rules.Count)
        {
            throw new InvalidOperationException("Each concrete ModuleRules type must correspond to exactly one matching *.Module.cs file; use unique rule class names within the project.");
        }

        return rules.ToImmutable();
    }

    private static Assembly Compile(string root, ImmutableArray<string> sources)
    {
        var directory = Path.Combine(root, "Artifacts", "Obj", "Rules", RuntimeInformation.RuntimeIdentifier);
        Directory.CreateDirectory(directory);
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
