"""Integration checks for the public generate command. Requires Python 3 and .NET 11."""
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
TOOL_PROJECT = ROOT / "Source/Tools/BuildTool/BuildTool.csproj"
TOOL = ROOT / "Artifacts/Bin/Tools/BuildTool/Debug/net11.0/BuildTool.dll"
TEST_ROOT = ROOT / "Artifacts/Tests/BuildTool"
NS = {"m": "http://schemas.microsoft.com/developer/msbuild/2003"}


def run(*args, cwd=ROOT):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace")


class GenerationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        result = run("dotnet", "build", str(TOOL_PROJECT), "--nologo", "--verbosity", "quiet")
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        TEST_ROOT.mkdir(parents=True, exist_ok=True)

    def setUp(self):
        # Spaces in the project path exercise command argument and MSBuild path handling.
        self.root = Path(tempfile.mkdtemp(prefix="project with spaces ", dir=TEST_ROOT))
        self.manifest = {
            "schemaVersion": 1, "name": "TestEngine", "owner": "Engine",
            "modules": [], "tools": [],
            "targets": [{"name": "Test", "outputKind": "StaticLibrary", "modules": ["test.Entry"]}],
        }

    def tearDown(self):
        # Only remove the fixture created by this test, never arbitrary project paths.
        if not self.root.resolve().is_relative_to(TEST_ROOT.resolve()):
            raise RuntimeError("Fixture escaped the test directory")
        shutil.rmtree(self.root)

    def module(self, name, settings="", role="Runtime"):
        directory = self.root / "Source/Runtime" / name
        (directory / "Include").mkdir(parents=True)
        (directory / "Private").mkdir()
        (directory / "Include" / f"{name}.h").write_text("#pragma once\n", encoding="utf-8")
        (directory / "Private" / f"{name}.cpp").write_text(f"#include <{name}.h>\n", encoding="utf-8")
        rule = directory / f"{name}.Module.cs"
        rule.write_text(
            "using BuildTool.Rules;\nnamespace TestRules;\n"
            f"public sealed class {name} : ModuleRules\n{{\n"
            "    public override ModuleDefinition Evaluate(BuildContext context) => new()\n"
            "    {\n"
            f'        Id = "test.{name}",\n        Role = ModuleRole.{role},\n        {settings}\n'
            "    };\n}\n", encoding="utf-8")
        self.manifest["modules"].append({"rules": rule.relative_to(self.root).as_posix(), "type": f"TestRules.{name}"})
        return rule

    def generate(self, *args):
        path = self.root / "libe.project.json"
        path.write_text(json.dumps(self.manifest), encoding="utf-8")
        return run("dotnet", str(TOOL), "generate", "--project", str(path), "--target", "Test", *args,
                   cwd=ROOT.parent)  # Resolution must be relative to definitions, not cwd.

    def project(self, name):
        return self.root / f"Artifacts/Projects/Test/test.{name}/test.{name}.vcxproj"

    def assert_failure(self, result, message):
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(message.lower(), (result.stdout + result.stderr).lower())

    def test_generation_is_stable_and_uses_configuration_context(self):
        self.module("Entry", 'PrivateDefinitions = context.Configuration == BuildConfiguration.Debug ? ["ENTRY_DEBUG"] : ["ENTRY_RELEASE"],')
        self.module("Unused")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse(self.project("Unused").exists())
        files = [p for p in (self.root / "Artifacts/Projects").rglob("*") if p.is_file()] + [self.root / "TestEngine.sln"]
        before = {p: (p.read_bytes(), p.stat().st_mtime_ns) for p in files}
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(before, {p: (p.read_bytes(), p.stat().st_mtime_ns) for p in files})
        xml = ET.parse(self.project("Entry"))
        groups = xml.findall("m:ItemDefinitionGroup", NS)
        self.assertIn("ENTRY_DEBUG", groups[0].findtext("m:ClCompile/m:PreprocessorDefinitions", namespaces=NS))
        self.assertIn("ENTRY_RELEASE", groups[1].findtext("m:ClCompile/m:PreprocessorDefinitions", namespaces=NS))
        self.assertEqual(xml.findtext("m:ItemDefinitionGroup/m:ClCompile/m:LanguageStandard", namespaces=NS), "stdcpp23")
        self.assertIn('= "Runtime"', (self.root / "TestEngine.sln").read_text())
        self.assertNotIn('= "Editor"', (self.root / "TestEngine.sln").read_text())

    def test_ide_items_are_unconditional_unique_and_match_filters(self):
        self.module("Leaf")
        self.module("Entry", 'PrivateDependencies = ["test.Leaf"], SourceDirectories = context.Configuration == BuildConfiguration.Debug ? ["Private", "DebugOnly"] : ["Private"],')
        debug_directory = self.root / "Source/Runtime/Entry/DebugOnly"
        debug_directory.mkdir()
        (debug_directory / "Debug.cpp").write_text("int debugOnly = 0;\n", encoding="utf-8")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        project = ET.parse(self.project("Entry"))
        filters = ET.parse(str(self.project("Entry")) + ".filters")
        project_items = []
        for group in project.findall("m:ItemGroup", NS):
            for item in group:
                if item.tag.rsplit("}", 1)[-1] in ("ClCompile", "ClInclude", "None", "ProjectReference"):
                    self.assertNotIn("Condition", group.attrib)
                    self.assertNotIn("Condition", item.attrib)
                    project_items.append((item.tag, item.attrib["Include"]))
        self.assertEqual(len(project_items), len(set(project_items)))
        filter_items = [
            (item.tag, item.attrib["Include"])
            for group in filters.findall("m:ItemGroup", NS)
            for item in group if item.tag.rsplit("}", 1)[-1] != "Filter"
        ]
        self.assertCountEqual(
            [(kind, path) for kind, path in project_items if not kind.endswith("ProjectReference")],
            filter_items)
        self.assertTrue(any(path.endswith("Entry.Module.cs") for _, path in project_items))
        self.assertTrue(any(path.endswith("libe.project.json") for _, path in project_items))
        definitions = filters.findall("m:ItemGroup/m:None", NS)
        self.assertEqual(len(definitions), 2)
        self.assertTrue(all(item.find("m:Filter", NS) is None for item in definitions))
        self.assertNotIn("Build", [item.attrib["Include"]
                                   for item in filters.findall("m:ItemGroup/m:Filter", NS)])

        debug_source = next(item for item in project.findall("m:ItemGroup/m:ClCompile", NS)
                            if item.attrib["Include"].endswith("Debug.cpp"))
        exclusions = debug_source.findall("m:ExcludedFromBuild", NS)
        self.assertEqual(len(exclusions), 1)
        self.assertIn("Release|x64", exclusions[0].attrib["Condition"])
        self.assertEqual(exclusions[0].text, "true")

    def test_public_dependency_exports_and_private_boundary(self):
        self.module("Leaf", 'PublicDefinitions = ["LEAF_PUBLIC"], PrivateDefinitions = ["LEAF_PRIVATE"],')
        self.module("Middle", 'PublicDependencies = ["test.Leaf"], PublicDefinitions = ["MIDDLE_PUBLIC"],')
        self.module("Hidden", 'PublicDefinitions = ["HIDDEN_PUBLIC"],')
        self.module("Entry", 'PrivateDependencies = ["test.Middle", "test.Hidden"],')
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        xml = ET.parse(self.project("Entry"))
        defines = xml.findtext("m:ItemDefinitionGroup/m:ClCompile/m:PreprocessorDefinitions", namespaces=NS)
        self.assertIn("LEAF_PUBLIC", defines)
        self.assertIn("MIDDLE_PUBLIC", defines)
        self.assertIn("HIDDEN_PUBLIC", defines)
        self.assertNotIn("LEAF_PRIVATE", defines)
        # Private dependency exports must not flow through Middle to Entry.
        rule = self.root / "Source/Runtime/Middle/Middle.Module.cs"
        rule.write_text(rule.read_text().replace("PublicDependencies", "PrivateDependencies"), encoding="utf-8")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        xml = ET.parse(self.project("Entry"))
        defines = xml.findtext("m:ItemDefinitionGroup/m:ClCompile/m:PreprocessorDefinitions", namespaces=NS)
        self.assertNotIn("LEAF_PUBLIC", defines)
        includes = xml.findtext("m:ItemDefinitionGroup/m:ClCompile/m:AdditionalIncludeDirectories", namespaces=NS)
        self.assertNotIn("Leaf\\Include", includes)
        self.assertTrue(self.project("Leaf").exists())

    def test_cycle_preserves_previous_solution(self):
        self.module("Entry", 'PrivateDependencies = ["test.Other"],')
        self.module("Other", 'PrivateDependencies = ["test.Entry"],')
        solution = self.root / "TestEngine.sln"
        solution.write_text("previous solution", encoding="utf-8")
        self.assert_failure(self.generate(), "cycle")
        self.assertEqual(solution.read_text(), "previous solution")
        self.assertFalse(self.project("Entry").exists())

    def test_unknown_dependency_and_runtime_editor_are_rejected(self):
        rule = self.module("Entry", 'PrivateDependencies = ["test.Missing"],')
        self.assert_failure(self.generate(), "unknown dependency")
        self.module("Editor", role="Editor")
        rule.write_text(rule.read_text().replace("test.Missing", "test.Editor"), encoding="utf-8")
        self.assert_failure(self.generate(), "cannot depend on Editor")
        self.module("Bridge", 'PrivateDependencies = ["test.Editor"],', role="Tool")
        rule.write_text(rule.read_text().replace("test.Editor", "test.Bridge"), encoding="utf-8")
        self.assert_failure(self.generate(), "transitively")

    def test_invalid_manifest_and_unsupported_platform_are_rejected(self):
        self.module("Entry")
        self.manifest["typo"] = True
        self.assert_failure(self.generate(), "typo")
        del self.manifest["typo"]
        self.assert_failure(self.generate("--platform", "Linux"), "only")
        self.manifest["targets"][0]["modules"] = ["test.Unknown"]
        self.assert_failure(self.generate(), "Unknown target entry")

    def test_duplicate_ids_and_configuration_graph_changes_are_rejected(self):
        self.module("Entry")
        other = self.module("Other")
        original = other.read_text()
        other.write_text(original.replace("test.Other", "test.Entry"), encoding="utf-8")
        self.assert_failure(self.generate(), "Duplicate module ID")
        other.write_text(original, encoding="utf-8")
        entry = self.root / "Source/Runtime/Entry/Entry.Module.cs"
        entry.write_text(entry.read_text().replace("Role = ModuleRole.Runtime,",
            'Role = ModuleRole.Runtime, PrivateDependencies = context.Configuration == BuildConfiguration.Debug ? ["test.Other"] : [],'), encoding="utf-8")
        self.assert_failure(self.generate(), "must remain stable")

    def test_rule_compiler_diagnostics_and_binding_request(self):
        rule = self.module("Entry", "this is invalid C#,")
        self.assert_failure(self.generate(), "compilation failed")
        rule.write_text(rule.read_text().replace("this is invalid C#,", "GenerateBindings = true,"), encoding="utf-8")
        self.assert_failure(self.generate(), "binding generation is not implemented")


if __name__ == "__main__":
    unittest.main(verbosity=2)
