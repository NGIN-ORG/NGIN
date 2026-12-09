#include "AuthoredManifest.hpp"
#include "ActionDiagnostics.hpp"
#include "ManifestCli.hpp"
#include "ManifestArtifacts.hpp"
#include "ManifestFormatter.hpp"
#include "ManifestPaths.hpp"
#include "PackageModel.hpp"
#include "ProjectModel.hpp"
#include "Selection.hpp"
#include "TestSupport.hpp"
#include "WorkspaceModel.hpp"

namespace
{
    class ScopedStreamCapture
    {
      public:
        explicit ScopedStreamCapture(std::ostream &stream) : stream_(stream)
        {
            previous_ = stream.rdbuf(buffer_.rdbuf());
        }
        ~ScopedStreamCapture() { stream_.rdbuf(previous_); }
        [[nodiscard]] auto Text() const -> std::string { return buffer_.str(); }

      private:
        std::ostream &stream_;
        std::streambuf *previous_{};
        std::ostringstream buffer_{};
    };
} // namespace

TEST_CASE("superseded manifest forms are rejected without compatibility parsing")
{
    const std::vector<std::string> rejected{
        R"(<Project SchemaVersion="4" Name="Old" Type="Application" />)",
        R"(<Project Name="Old"><Application /></Project>)",
        R"(<Project Name="Old" Type="Application"><Profile Name="Debug" /></Project>)",
        R"(<Project Name="Old" Type="Application"><Runtime /></Project>)",
        R"(<Project Name="Old" Type="Module" />)",
        R"(<Project Name="Old" Type="Application"><Dependencies><Package Name="Core" Scope="Target" /></Dependencies></Project>)",
        R"(<Package Name="Old" Version="1.0.0"><Exports><Library Name="Core" /></Exports><Features /></Package>)"};
    for (const auto &source : rejected)
    {
        INFO(source);
        const auto parsed = ParseAuthoredManifestText(source, "rejections/legacy.nginproj");
        CHECK_FALSE(parsed.Succeeded());
    }
}

TEST_CASE("CLI authoring creates and edits only the direct model")
{
    TempDir temp{};
    REQUIRE(NewProject(temp.path(), "executable", "Hello") == 0);
    const auto projectPath = temp.path() / "Hello/Hello.nginproj";
    auto text = ReadFile(projectPath);
    REQUIRE_THAT(text, ContainsSubstring(R"(<Executable Name="Hello" />)"));
    REQUIRE_THAT(text, !ContainsSubstring("SchemaVersion"));

    CliArguments add{};
    add.projectPath = projectPath.string();
    add.packageName = "Example.Core";
    add.version = "1";
    add.exportSelections = {"Library:Core"};
    REQUIRE(AddPackage(temp.path(), add) == 0);
    text = ReadFile(projectPath);
    REQUIRE_THAT(text, ContainsSubstring(R"(<Package Name="Example.Core" Version="1">)"));
    REQUIRE_THAT(text, ContainsSubstring(R"(<Library Name="Core" />)"));
    REQUIRE(ParseAuthoredManifest(projectPath).Succeeded());

    CliArguments remove{};
    remove.projectPath = projectPath.string();
    remove.packageName = "Example.Core";
    REQUIRE(RemovePackage(temp.path(), remove) == 0);
    REQUIRE_THAT(ReadFile(projectPath), !ContainsSubstring("Example.Core"));
}

TEST_CASE("formatter preserves comments in direct manifests")
{
    const auto formatted = FormatManifestXml(
        R"(<Executable Name="App"><!-- rationale --><Build><Source Include="src/**/*.cpp" /></Build></Executable>)");
    REQUIRE_THAT(formatted, ContainsSubstring("<!--rationale-->"));
    REQUIRE_THAT(formatted, ContainsSubstring(R"(<Source Include="src/**/*.cpp" />)"));
}

TEST_CASE("manifest formatting is stable and check mode is non-mutating")
{
    TempDir temp{};
    const auto path = temp.path() / "App.nginproj";
    WriteFile(path, R"(<Executable Name="App"><Build><Source Include="src/**/*.cpp" /></Build></Executable>)");
    CliArguments arguments{};
    arguments.projectPath = path.string();
    arguments.check = true;
    ScopedStreamCapture errors{std::cerr};
    REQUIRE(FormatManifest(temp.path(), arguments) == 1);
    const auto original = ReadFile(path);
    CHECK_FALSE(original.ends_with('\n'));
    arguments.check = false;
    {
        ScopedStreamCapture output{std::cout};
        REQUIRE(FormatManifest(temp.path(), arguments) == 0);
    }
    const auto formatted = ReadFile(path);
    REQUIRE(formatted != original);
    arguments.check = true;
    REQUIRE(FormatManifest(temp.path(), arguments) == 0);
    CHECK(ReadFile(path) == formatted);
}

TEST_CASE("effective inspection exposes matching When implicit Run and selection provenance")
{
    TempDir temp{};
    const auto project = temp.path() / "App.nginproj";
    WriteFile(project, R"xml(<Executable Name="App">
  <When Configuration="Debug"><Build><Define Name="DEBUG_APP" /></Build></When>
</Executable>)xml");
    CliArguments arguments{};
    arguments.projectPath = project.string();
    arguments.effective = true;
    ScopedStreamCapture output{std::cout};
    REQUIRE(InspectComposition(temp.path(), arguments) == 0);
    CHECK_THAT(output.Text(), ContainsSubstring("\"kind\":\"NGIN.ManifestIR\""));
    CHECK_THAT(output.Text(), ContainsSubstring("\"reason\":\"matching authored When\""));
    CHECK_THAT(output.Text(), ContainsSubstring("\"reason\":\"built-in implicit Run\""));
    CHECK_THAT(output.Text(), ContainsSubstring("\"kind\":\"built-in\""));
}

TEST_CASE("Action diagnostics preserve tool identity and source ranges as structured JSON")
{
    const auto diagnostics = ParseActionDiagnostics(
        "C:\\work\\src\\main.cpp:8:16: warning: 42 is a magic number [readability-magic-numbers]\n"
        "/work/src/main.cpp:2:4: error: broken source\n",
        "NGIN.Tooling.ClangTidy::Analyze");
    REQUIRE(diagnostics.size() == 2);
    CHECK(diagnostics[0].file == "C:\\work\\src\\main.cpp");
    CHECK(diagnostics[0].startLine == 8);
    CHECK(diagnostics[0].startColumn == 16);
    CHECK(diagnostics[0].endColumn == 17);
    CHECK(diagnostics[0].code == "readability-magic-numbers");
    CHECK(diagnostics[0].source == "NGIN.Tooling.ClangTidy::Analyze");
    CHECK(diagnostics[1].severity == "error");

    const auto json = SerializeActionDiagnostics(diagnostics);
    CHECK_THAT(json, ContainsSubstring(R"("kind":"NGIN.ActionDiagnostics")"));
    CHECK_THAT(json, ContainsSubstring(R"("state":"complete")"));
    CHECK_THAT(json, ContainsSubstring(R"("line":8)"));
    CHECK_THAT(json, ContainsSubstring(R"("fixes":[])"));
}

TEST_CASE("VS Code ships the current generated manifest artifacts")
{
    for (const auto &[name, contents] : GenerateManifestArtifacts())
    {
        CAPTURE(name);
        REQUIRE(ReadFile(RepoRoot() / "Tools/NGIN.VSCode/schemas" / name) == contents);
    }
}

TEST_CASE("editor metadata carries authoritative enumeration choices")
{
    const auto metadata = GenerateManifestArtifacts().at("manifest-editor-metadata.json");
    CHECK_THAT(metadata, ContainsSubstring(R"("roots": ["Executable", "Library"])"));
    CHECK_THAT(metadata, ContainsSubstring(R"("name": "Kind", "type": "enumeration", "required": true, "values": ["Static", "Shared", "Interface", "Plugin"])"));
    CHECK_THAT(metadata, !ContainsSubstring(R"("Module")"));
    CHECK_THAT(metadata, !ContainsSubstring(R"("HeaderOnly")"));
}

TEST_CASE("editor protocol snapshots roles and plans context-aware minimal membership edits")
{
    TempDir temp{};
    const auto project = temp.path() / "App.nginproj";
    WriteFile(project, R"xml(<Executable Name="App">
  <Build>
    <Source Include="src/**/*.cpp" />
    <Header Include="include/App.hpp" />
  </Build>
  <Stage><File From="config/app.json" To="config/app.json" /></Stage>
</Executable>)xml");
    WriteFile(temp.path() / "src/main.cpp", "int main() { return 0; }\n");
    WriteFile(temp.path() / "include/App.hpp", "#pragma once\n");
    WriteFile(temp.path() / "config/app.json", "{}\n");

    CliArguments arguments{};
    arguments.projectPath = project.string();
    ScopedStreamCapture snapshotOutput{std::cout};
    REQUIRE(PrintEditorProductSnapshot(temp.path(), arguments) == 0);
    const auto snapshot = snapshotOutput.Text();
    CHECK_THAT(snapshot, ContainsSubstring(R"("kind":"NGIN.EditorProductSnapshot")"));
    CHECK_THAT(snapshot, ContainsSubstring(R"("version":1)"));
    CHECK_THAT(snapshot, ContainsSubstring(R"("role":"Build")"));
    CHECK_THAT(snapshot, ContainsSubstring(R"("role":"StageInput")"));

    ScopedStreamCapture workspaceOutput{std::cout};
    REQUIRE(PrintEditorWorkspaceSnapshot(temp.path(), arguments) == 0);
    CHECK_THAT(workspaceOutput.Text(), ContainsSubstring(R"("kind":"NGIN.EditorWorkspaceSnapshot")"));
    CHECK_THAT(workspaceOutput.Text(), ContainsSubstring(R"("standaloneProjects":[{"artifactKind":"Executable")"));
    CHECK_THAT(workspaceOutput.Text(), ContainsSubstring(R"("projectSystem":"Ngin")"));
    CHECK_THAT(workspaceOutput.Text(), ContainsSubstring(R"("version":2)"));

    const auto plan = [&](std::string intent, std::vector<std::string> items = {},
                          std::optional<std::string> from = std::nullopt,
                          std::optional<std::string> to = std::nullopt,
                          std::optional<std::string> precondition = std::nullopt) {
        CliArguments request{};
        request.projectPath = project.string();
        request.editorIntent = std::move(intent);
        request.editorItems = std::move(items);
        request.fromPath = std::move(from);
        request.toPath = std::move(to);
        request.precondition = std::move(precondition);
        ScopedStreamCapture output{std::cout};
        REQUIRE(PlanEditorAuthoring(temp.path(), request) == 0);
        return output.Text();
    };

    const auto covered = plan("CreateItems", {"Source||src/Renderer.cpp"});
    CHECK_THAT(covered, ContainsSubstring(R"("selected":true)"));
    CHECK_THAT(covered, ContainsSubstring(R"("textEdits":[])"));

    const auto invalid = plan("IncludeItems", {"Header|Public|public/Renderer.hpp"});
    CHECK_THAT(invalid, ContainsSubstring(R"("state":"rejected")"));
    CHECK_THAT(invalid, ContainsSubstring(R"("code":"NGIN3000")"));
    CHECK_THAT(invalid, ContainsSubstring(R"("textEdits":[])"));
    const auto exact = plan("IncludeItems", {"Header|Private|public/Renderer.hpp"});
    CHECK_THAT(exact, ContainsSubstring(R"(<Header Include=\"public/Renderer.hpp\" Visibility=\"Private\" />)"));
    CHECK_THAT(exact, ContainsSubstring(R"("state":"ready")"));

    const auto stale = plan("IncludeItems", {"Header||include/Stale.hpp"}, std::nullopt, std::nullopt,
                            "sha256:stale");
    CHECK_THAT(stale, ContainsSubstring(R"("code":"NGIN9001")"));
    CHECK_THAT(stale, ContainsSubstring(R"("state":"rejected")"));

    const auto rename = plan("RenameItems", {"Header||include/App.hpp"}, "include/App.hpp",
                             "include/Application.hpp");
    CHECK_THAT(rename, ContainsSubstring(R"("operation":"rename")"));
    CHECK_THAT(rename, ContainsSubstring(R"("text":"include/Application.hpp")"));
    CHECK_THAT(rename, ContainsSubstring(R"("state":"ready")"));

    const auto unsafeDelete = plan("DeleteItems", {"Resource||config/app.json"});
    CHECK_THAT(unsafeDelete, ContainsSubstring(R"("code":"NGIN9005")"));
    CHECK_THAT(unsafeDelete, ContainsSubstring("Stage input"));
    CHECK_THAT(unsafeDelete, ContainsSubstring(R"("state":"rejected")"));

    CliArguments packageRequest{};
    packageRequest.projectPath = project.string();
    packageRequest.editorIntent = "AddPackage";
    packageRequest.packageName = "Example.Package";
    packageRequest.version = "1.2.3";
    ScopedStreamCapture packageOutput{std::cout};
    REQUIRE(PlanEditorAuthoring(temp.path(), packageRequest) == 0);
    CHECK_THAT(packageOutput.Text(), ContainsSubstring(R"("intent":"AddPackage")"));
    CHECK_THAT(packageOutput.Text(),
               ContainsSubstring(R"(<Package Name=\"Example.Package\" Version=\"1.2.3\" />)"));
    CHECK_THAT(packageOutput.Text(), ContainsSubstring(R"("state":"ready")"));

    packageRequest.exportSelections = {"Library:Widgets"};
    REQUIRE(PlanEditorAuthoring(temp.path(), packageRequest) == 0);
    CHECK_THAT(packageOutput.Text(), ContainsSubstring(R"(<Library Name=\"Widgets\" /></Package>)"));

    const auto emptyProject = temp.path() / "Empty.nginproj";
    WriteFile(emptyProject, R"xml(<Executable Name="Empty" />)xml");
    CliArguments emptyRequest{};
    emptyRequest.projectPath = emptyProject.string();
    emptyRequest.editorIntent = "CreateItems";
    emptyRequest.editorItems = {"Source||main.cpp"};
    ScopedStreamCapture emptyOutput{std::cout};
    REQUIRE(PlanEditorAuthoring(temp.path(), emptyRequest) == 0);
    CHECK_THAT(emptyOutput.Text(), !ContainsSubstring(R"(<Convention Name=\"NGIN.Cxx.Sources\" Enabled=\"true\" />)"));
    CHECK_THAT(emptyOutput.Text(), ContainsSubstring(R"(<Source Include=\"main.cpp\" />)"));
}

TEST_CASE("editor workspace protocol reports mixed projects and package development links")
{
    TempDir temp{};
    WriteFile(temp.path() / "App/App.nginproj", R"xml(<Executable Name="App">
  <Uses><Package Name="Math" Version="1" /></Uses>
  <Run Name="Default" />
</Executable>)xml");
    WriteFile(temp.path() / "Libraries/Math/CMakeLists.txt",
              "cmake_minimum_required(VERSION 3.20)\nproject(Math)\nadd_library(Math INTERFACE)\n");
    WriteFile(temp.path() / "Packages/Math/Math.nginpkg", R"xml(<Package Name="Math" Version="1.0.0">
  <Development Project="../../Libraries/Math" />
  <Library Name="Math" />
</Package>)xml");
    const auto workspace = temp.path() / "Demo.ngin";
    WriteFile(workspace, R"xml(<Workspace Name="Demo">
  <Discover>
    <Projects Include="App/App.nginproj" />
    <Projects Include="Libraries/Math" System="CMake" />
    <Packages Include="Packages/**/*.nginpkg" />
  </Discover>
</Workspace>)xml");

    CliArguments arguments{};
    arguments.workspacePath = workspace.string();
    ScopedStreamCapture output{std::cout};
    REQUIRE(PrintEditorWorkspaceSnapshot(temp.path(), arguments) == 0);
    const auto json = output.Text();
    CHECK_THAT(json, ContainsSubstring(R"("version":2)"));
    CHECK_THAT(json, ContainsSubstring(R"("projectSystem":"Ngin")"));
    CHECK_THAT(json, ContainsSubstring(R"("projectSystem":"CMake")"));
    CHECK_THAT(json, ContainsSubstring(R"("BuildTarget")"));
    CHECK_THAT(json, ContainsSubstring(R"("name":"Math")"));
    CHECK_THAT(json, !ContainsSubstring(R"("developmentProjectId":"")"));
    CHECK_THAT(json, !ContainsSubstring(R"("consumingProjectIds":[])"));
    CHECK_THAT(json, ContainsSubstring(R"("exportedTargets":["Math"])"));
}

TEST_CASE("portable path and glob authoring is rooted deterministic and "
          "traversal-safe")
{
    const auto current = NormalizePortablePath(".", PortablePathBase::Manifest);
    REQUIRE(current.Succeeded());
    REQUIRE(current.value->value == ".");

    TempDir temp{};
    WriteFile(temp.path() / "src/z.cpp", "");
    WriteFile(temp.path() / "src/nested/a.cpp", "");
    WriteFile(temp.path() / "outside.cpp", "");
    const auto expanded = ExpandPortableGlob(temp.path(), "src/**/*.cpp", false);
    REQUIRE(expanded.Succeeded());
    REQUIRE(expanded.matches.size() == 2);
    REQUIRE(expanded.matches[0].value == "src/nested/a.cpp");
    REQUIRE(expanded.matches[1].value == "src/z.cpp");
    REQUIRE_FALSE(ExpandPortableGlob(temp.path(), "../*.cpp", false).Succeeded());
}

TEST_CASE("profiles expand concrete inputs without becoming a selection dimension")
{
    const Profile profile{
        .name = "release",
        .selection = SelectionRequest{
            .configuration = "Release", .target = "host", .toolchain = "auto", .options = {{"Tracing", "false"}}}};
    const auto expanded = ExpandProfile(profile, SelectionRequest{});
    REQUIRE(expanded.Succeeded());
    REQUIRE(expanded.value->configuration == "Release");
    REQUIRE(expanded.value->target == "host");
    REQUIRE(expanded.value->options.at("Tracing") == "false");
    REQUIRE_FALSE(ExpandProfile(profile, SelectionRequest{.configuration = "Debug"}).Succeeded());
}

TEST_CASE("CLI accepts an explicit Run selection for run workflows")
{
    std::vector<std::string> storage{"ngin", "run", "--project", "App.nginproj", "--run", "diagnostics"};
    std::vector<char *> arguments{};
    arguments.reserve(storage.size());
    for (auto &value : storage) arguments.push_back(value.data());
    const auto parsed = ParseCliArguments(static_cast<int>(arguments.size()), arguments.data(), 2);
    REQUIRE(parsed.projectPath == "App.nginproj");
    REQUIRE(parsed.run == "diagnostics");
}

TEST_CASE("CMake lifecycle output preserves progress and redacts secret assignments")
{
    TempDir temp{};
    WriteFile(temp.path() / "CMakeLists.txt", R"cmake(cmake_minimum_required(VERSION 3.20)
project(Progress NONE)
message("  BUILD_TOKEN=fixture-secret")
message(STATUS "Checking build inputs")
)cmake");
    WriteFile(temp.path() / "CMakePresets.json", R"json({
      "version": 3,
      "configurePresets": [{"name":"dev","generator":"Ninja","binaryDir":"${sourceDir}/out"}]
    })json");
    CliArguments args{};
    args.projectPath = temp.path().string();
    args.configurePreset = "dev";
    ScopedStreamCapture output{std::cout};
    REQUIRE(ConfigureProject(temp.path(), args) == 0);
    CHECK_THAT(output.Text(), ContainsSubstring("  BUILD_TOKEN=<redacted>"));
    CHECK_THAT(output.Text(), !ContainsSubstring("fixture-secret"));
    CHECK_THAT(output.Text(), ContainsSubstring("-- Checking build inputs"));
}

TEST_CASE("CLI accepts explicit CMake lifecycle selections")
{
    std::vector<std::string> storage{"ngin", "test", "--project", "Library", "--configure-preset", "tests",
                                     "--configuration", "Debug", "--test-preset", "focused",
                                     "--test-name", "Math.addition", "--test-name", "Math.subtract"};
    std::vector<char *> arguments{};
    for (auto &value : storage) arguments.push_back(value.data());
    const auto parsed = ParseCliArguments(static_cast<int>(arguments.size()), arguments.data(), 2);
    CHECK(parsed.configurePreset == "tests");
    CHECK(parsed.configuration == "Debug");
    CHECK(parsed.testPreset == "focused");
    CHECK(parsed.tests == std::vector<std::string>{"Math.addition", "Math.subtract"});
}

TEST_CASE("superseded CLI authoring and selection options are rejected")
{
    for (const auto option : {"--launch", "--preset", "--compatible"})
    {
        std::vector<std::string> storage{"ngin", "build", option, "legacy"};
        std::vector<char *> arguments{};
        for (auto &value : storage) arguments.push_back(value.data());
        REQUIRE_THROWS(ParseCliArguments(static_cast<int>(arguments.size()), arguments.data(), 2));
    }
    TempDir temp{};
    REQUIRE_THROWS(NewProject(temp.path(), "app", "Legacy"));
    REQUIRE_THROWS(NewProject(temp.path(), "tool", "Legacy"));
}

TEST_CASE("project Refinements apply selected payloads with deterministic "
          "specificity")
{
    const auto authored = ParseAuthoredManifest(RepoRoot() / "Examples/Hello.Native/Hello.Native.nginproj");
    REQUIRE(authored.Succeeded());
    const auto project = ParseSemanticProject(std::get<AuthoredProjectManifest>(*authored.value));
    REQUIRE(project.Succeeded());

    SelectionFacts selection{};
    selection.configuration.name = "Debug";
    auto refined = ApplyProjectRefinements(*project.value, selection);
    REQUIRE(refined.Succeeded());
    REQUIRE(std::ranges::any_of(refined.value->build.declarations, [](const BuildItemDeclaration &item) {
        return item.kind == BuildItemKind::Define && item.pattern == "HELLO_NATIVE_LOCAL_DEBUG";
    }));

    selection.configuration.name = "Release";
    refined = ApplyProjectRefinements(*project.value, selection);
    REQUIRE(refined.Succeeded());
    REQUIRE_FALSE(std::ranges::any_of(refined.value->build.declarations, [](const BuildItemDeclaration &item) {
        return item.kind == BuildItemKind::Define && item.pattern == "HELLO_NATIVE_LOCAL_DEBUG";
    }));
}

TEST_CASE("overlapping When writes conflict regardless of selector specificity")
{
    const auto parseProject = [](const std::string_view source) {
        const auto authored = ParseAuthoredManifestText(std::string(source), "refinements/App.nginproj");
        REQUIRE(authored.Succeeded());
        return ParseSemanticProject(std::get<AuthoredProjectManifest>(*authored.value));
    };
    SelectionFacts selection{};
    selection.configuration.name = "Debug";
    selection.target.name = "host";
    selection.target.operatingSystem = "windows";

    const auto conflicting = parseProject(R"(<Executable Name="App">
  <When Configuration="Debug"><Build><Define Name="MODE" Value="one" /></Build></When>
  <When Configuration="Debug"><Build><Define Name="MODE" Value="two" /></Build></When>
</Executable>)");
    REQUIRE(conflicting.Succeeded());
    const auto conflict = ApplyProjectRefinements(*conflicting.value, selection);
    REQUIRE_FALSE(conflict.Succeeded());
    REQUIRE(std::ranges::any_of(conflict.diagnostics,
                                [](const ManifestDiagnostic &diagnostic) { return diagnostic.code == "NGIN2006"; }));

    const auto specific = parseProject(R"(<Executable Name="App">
  <When Configuration="Debug"><Build><Define Name="MODE" Value="one" /></Build></When>
  <When Configuration="Debug" OS="windows"><Build><Define Name="MODE" Value="two" /></Build></When>
</Executable>)");
    REQUIRE(specific.Succeeded());
    const auto overlap = ApplyProjectRefinements(*specific.value, selection);
    REQUIRE_FALSE(overlap.Succeeded());
}

TEST_CASE("every checked-in authored manifest uses the direct grammar")
{
    std::vector<fs::path> manifests{RepoRoot() / "NGIN.ngin", RepoRoot() / "Tools/NGIN.CLI/NGIN.CLI.nginproj"};
    for (const auto &relative : {"Examples", "Packages", "Tools/NGIN.CLI/tests/fixtures", "docs/examples"})
    {
        const auto count = manifests.size();
        for (const auto &entry : fs::recursive_directory_iterator(RepoRoot() / relative))
        {
            if (!entry.is_regular_file()) continue;
            const auto extension = entry.path().extension();
            if (extension == ".ngin" || extension == ".nginproj" || extension == ".nginpkg")
                manifests.push_back(entry.path());
        }
        CAPTURE(relative);
        REQUIRE(manifests.size() > count);
    }
    std::ranges::sort(manifests);
    manifests.erase(std::unique(manifests.begin(), manifests.end()), manifests.end());
    for (const auto &path : manifests)
    {
        INFO(path.string());
        const auto authored = ParseAuthoredManifest(path);
        REQUIRE(authored.Succeeded());
        std::visit(
            [&](const auto &manifest) {
                using T = std::decay_t<decltype(manifest)>;
                if constexpr (std::is_same_v<T, AuthoredProjectManifest>)
                    REQUIRE(ParseSemanticProject(manifest).Succeeded());
                else if constexpr (std::is_same_v<T, AuthoredPackageManifest>)
                    REQUIRE(ParseSemanticPackage(manifest).Succeeded());
                else
                    REQUIRE(ParseSemanticWorkspace(manifest).Succeeded());
            },
            *authored.value);
    }
}

TEST_CASE("project references contribute child composition identity and reject "
          "cycles")
{
    SECTION("resolved child fingerprint")
    {
        CliArguments arguments{};
        arguments.projectPath = (RepoRoot() / "Tools/NGIN.CLI/tests/fixtures/ProjectRef.Config/Root/"
                                              "ProjectRef.Config.Root.nginproj")
                                    .string();
        arguments.format = "json";
        ScopedStreamCapture output{std::cout};
        REQUIRE(InspectComposition(RepoRoot(), arguments) == 0);
        REQUIRE_THAT(output.Text(), ContainsSubstring("Project:ProjectRef.Config.Library@sha256:"));
    }

    SECTION("cycle")
    {
        TempDir temp{};
        const auto first = temp.path() / "First.nginproj";
        const auto second = temp.path() / "Second.nginproj";
        WriteFile(
            first,
            R"(<Library Name="First" Kind="Static"><Uses><Project Path="Second.nginproj" /></Uses></Library>)");
        WriteFile(
            second,
            R"(<Library Name="Second" Kind="Static"><Uses><Project Path="First.nginproj" /></Uses></Library>)");
        CliArguments arguments{};
        arguments.projectPath = first.string();
        ScopedStreamCapture errors{std::cerr};
        REQUIRE(InspectComposition(temp.path(), arguments) == 1);
        REQUIRE_THAT(errors.Text(), ContainsSubstring("Project dependency cycle"));
    }
}

TEST_CASE("Workspace package discovery supplies a Directory provider")
{
    TempDir temp{};
    const auto project = temp.path() / "App/App.nginproj";
    const auto workspace = temp.path() / "Workspace.ngin";
    WriteFile(
        project,
        R"(<Executable Name="App"><Uses><Package Name="Example" Exact="1.2.3" /></Uses><Build><Source Include="src/**/*.cpp" /></Build></Executable>)");
    WriteFile(temp.path() / "App/src/main.cpp", "int main() { return 0; }");
    WriteFile(temp.path() / "Packages/Example/CMakeLists.txt",
              "add_library(Example::Core INTERFACE IMPORTED GLOBAL)\n");
    WriteFile(
        temp.path() / "Packages/Example/Example.nginpkg",
        R"(<Package xmlns:cmake="urn:ngin:adapter:cmake" Name="Example" Version="1.2.3"><Library Name="Core" /><Adapters><cmake:Manual Source="."><cmake:Target Export="Core" Name="Example::Core" /></cmake:Manual></Adapters></Package>)");
    WriteFile(
        workspace,
        R"(<Workspace Name="Fixture"><Discover><Projects Include="App/App.nginproj" /><Packages Include="Packages/**/*.nginpkg" /></Discover></Workspace>)");

    CliArguments arguments{};
    arguments.projectPath = project.string();
    arguments.workspacePath = workspace.string();
    arguments.format = "json";
    ScopedStreamCapture output{std::cout};
    REQUIRE(InspectComposition(temp.path(), arguments) == 0);
    REQUIRE_THAT(output.Text(), ContainsSubstring(R"("providerKind":"Directory")"));
    REQUIRE_THAT(output.Text(), ContainsSubstring(R"("source":"workspace")"));
}

TEST_CASE("explain resolves project-relative files in the selected configuration")
{
    TempDir temp{};
    const auto project = temp.path() / "App.nginproj";
    WriteFile(project, R"xml(<Executable Name="App">
  <Build><Source Include="code/**/*.cpp" Exclude="code/disabled.cpp" /></Build>
  <When Configuration="Debug"><Build><Source Include="extras/debug.cpp" /></Build></When>
</Executable>)xml");
    for (const auto file : {"code/main.cpp", "code/disabled.cpp", "extras/debug.cpp", "notes.txt"})
        WriteFile(temp.path() / file, "");
    CliArguments arguments{};
    arguments.projectPath = project.string();
    arguments.configuration = "Release";
    const auto explain = [&](const std::string &file) {
        arguments.positional = {file};
        ScopedStreamCapture output{std::cout};
        REQUIRE(ExplainComposition(temp.path(), arguments) == 0);
        return output.Text();
    };
    CHECK_THAT(explain("code/main.cpp"), ContainsSubstring("Included in Release"));
    CHECK_THAT(explain("code/disabled.cpp"), ContainsSubstring("excluded by code/disabled.cpp"));
    CHECK_THAT(explain("extras/debug.cpp"), ContainsSubstring("inactive When Configuration=Debug"));
    CHECK_THAT(explain("notes.txt"), ContainsSubstring("no matching Build rule"));
    arguments.configuration = "Debug";
    CHECK_THAT(explain("extras/debug.cpp"), ContainsSubstring("Included in Debug"));
}

TEST_CASE("launch plans preserve argument boundaries and select one native test")
{
    TempDir temp{};
    const auto project = temp.path() / "App.nginproj";
    WriteFile(project, R"xml(<Executable Name="App">
  <Run Name="local"><Argument>two words</Argument><Environment Name="MODE" Value="local" /></Run>
  <Test Name="first"><Argument>one</Argument></Test>
  <Test Name="second"><Argument>two</Argument></Test>
</Executable>)xml");
    WriteFile(temp.path() / "src/main.cpp", "int main() { return 17; }");
    CliArguments args{};
    args.projectPath = project.string();
    args.launchPlan = true;
    args.run = "local";
    args.trailing = {"", "--help"};
    {
        ScopedStreamCapture output{std::cout};
        REQUIRE(RunProject(temp.path(), args) == 0);
        CHECK(output.Text().starts_with('{'));
        CHECK_THAT(output.Text(), ContainsSubstring(R"("args":["two words","","--help"])"));
        CHECK_THAT(output.Text(), ContainsSubstring(R"("MODE":"local")"));
    }
    args.run.reset();
    args.trailing.clear();
    args.noStage = true;
    REQUIRE_THROWS_WITH(TestProject(temp.path(), args), ContainsSubstring("select one test registration"));
    args.positional = {"second"};
    ScopedStreamCapture output{std::cout};
    REQUIRE(TestProject(temp.path(), args) == 0);
    CHECK_THAT(output.Text(), ContainsSubstring(R"("args":["two"])"));
}

TEST_CASE("scaffolding rejects invalid layout roots before creating files")
{
    TempDir temp;
    CliArguments args;
    args.layout = "custom";
    args.headerRoot = "../outside";
    REQUIRE_THROWS(NewProject(temp.path(), "static", "Demo", args));
    CHECK_FALSE(fs::exists(temp.path() / "Demo"));
}

TEST_CASE("native output directory follows effective build selection and explicit overrides")
{
    TempDir temp;
    REQUIRE(NewProject(temp.path(), "executable", "App") == 0);
    auto project = temp.path() / "App/App.nginproj";
    WriteFile(project, R"(<Executable Name="App"><Options><Boolean Name="Trace" Default="false" /></Options></Executable>)");
    CliArguments args;
    args.projectPath = project.string();
    const auto context = [&] {
        ScopedStreamCapture output{std::cout};
        REQUIRE(PrintBuildContext(temp.path(), args) == 0);
        return output.Text();
    };
    const auto baseline = context();
    args.optionAssignments = {"Trace=false"};
    CHECK(context() == baseline);
    args.optionAssignments = {"Trace=true"};
    CHECK(context() != baseline);
    args.optionAssignments.clear();
    WriteFile(project.parent_path() / "src/main.cpp", "int main() { return 0; }\n");
    CHECK(context() == baseline);
    args.configuration = "Release";
    CHECK(context() != baseline);
    args.outputPath = (temp.path() / "explicit").string();
    CHECK_THAT(context(), ContainsSubstring((temp.path() / "explicit").generic_string()));
}

TEST_CASE("workspace catalog searches capabilities and indexes explicit export references")
{
    ScopedStreamCapture output{std::cout};
    CliArguments args;
    args.workspacePath = (RepoRoot() / "NGIN.ngin").string();
    args.format = "json";
    args.positional = {"ngin.ui.backend"};
    REQUIRE(WorkspaceCatalog(RepoRoot(), args, false) == 0);
    CHECK_THAT(output.Text(), ContainsSubstring("NGIN.UI.Backend.SDL3"));
    CHECK_THAT(output.Text(), ContainsSubstring("\"capabilities\":[\"NGIN.UI.Backend\"]"));
    CHECK_THAT(output.Text(), !ContainsSubstring("NGIN.Tooling.ClangTidy"));
    args.positional.clear();
    REQUIRE(WorkspaceCatalog(RepoRoot(), args, true) == 0);
    CHECK_THAT(output.Text(), ContainsSubstring("Hello.IO.nginproj"));
    CHECK_THAT(output.Text(), ContainsSubstring("NGIN.Base.nginpkg"));
}

TEST_CASE("doctor reports missing CMake preset and native debug launch prerequisites")
{
    TempDir temp;
    WriteFile(temp.path() / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(Demo)\n");
    CliArguments args;
    args.projectPath = temp.path().string();
    args.format = "json";
    ScopedStreamCapture output{std::cout};
    REQUIRE(Doctor(temp.path(), args) == 1);
    CHECK_THAT(output.Text(), ContainsSubstring("Select a CMake configure preset"));
    REQUIRE(NewProject(temp.path(), "interface", "Headers") == 0);
    args.projectPath = (temp.path() / "Headers/Headers.nginproj").string();
    args.positional = {"debug"};
    REQUIRE(Doctor(temp.path(), args) == 1);
    CHECK_THAT(output.Text(), ContainsSubstring("\"id\":\"launch\""));
}
