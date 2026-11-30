#include <catch2/catch_test_macros.hpp>
#include <format>

#include "Compiler/BuildGraph/BuildGraph.h"
#include "Compiler/Lexer/Lexer.h"
#include "Compiler/ModuleManager/ModuleManager.h"
#include "Compiler/Token/Token.h"
#include "Utility/Driver/MarmotDriver.h"
#include "support/CompileHelpers.h"
#include "support/DiagnosticMatchers.h"
#include "support/SourceFixture.h"
#include "support/TempProject.h"
#include "Support/Expected.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	MarmotResult::Result<BuildGraph> GenerateBuildGraphFromFile(const std::filesystem::path& file_path)
	{
		return ModuleManager::GenerateBuildGraph(file_path.parent_path(), MarmotDriver::EnvironmentCompilationInputs(file_path));
	}

	void CheckDiagnosticLocation(const CompilerError& error, const std::filesystem::path& expected_file_path, int expected_line)
	{
		REQUIRE(error.m_location.HasValue());
		CHECK(error.m_location->m_file_name == expected_file_path.string());
		CHECK(error.m_location->m_line == expected_line);
	}

	void RequireErrorMatches(const CompilerError& error, const MarmotTest::ErrorExpectation& expectation)
	{
		std::string mismatch;
		const bool matched = MarmotTest::Matches(error, expectation, &mismatch);
		CAPTURE(mismatch);
		REQUIRE(matched);
	}
}

TEST_CASE("Discovery attributes an unresolved import to the first importer", "[module][discovery]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile("Main/Main.mmt", "\nimport { Nested, Directory }\n"),
		MarmotTest::TempProjectFile("Nested/Nested.mmt", "\nimport { Directory }\n")
	});
	std::filesystem::create_directory(project.Path("Directory"));
	const std::filesystem::path main = std::filesystem::weakly_canonical(project.Path("Main/Main.mmt"));
	MarmotResult::ModuleManagerResult graph = GenerateBuildGraphFromFile(main);
	REQUIRE(!graph.HasValue());
	REQUIRE(graph.Error().m_code == CompilerErrorCode::ModuleImportResolutionFailed);
	CheckDiagnosticLocation(graph.Error(), std::filesystem::weakly_canonical(project.Path("Nested/Nested.mmt")), 2);
}

TEST_CASE("BuildGraph computes deterministic compilation tiers for shared dependencies", "[module][graph]")
{
	BuildGraph graph;

	BuildGraph::BuildNode core_node(ModuleName::Parse("Core").Value(), "Core");
	graph.m_files_by_module.emplace(core_node.m_name, core_node.m_file_name);
	graph.m_nodes.emplace(core_node.m_file_name, core_node);

	BuildGraph::BuildNode lib_node(ModuleName::Parse("Lib").Value(), "Lib");
	graph.m_files_by_module.emplace(lib_node.m_name, lib_node.m_file_name);
	lib_node.m_dependencies = { ModuleName::Parse("Core").Value() };
	graph.m_nodes.emplace(lib_node.m_file_name, lib_node);

	BuildGraph::BuildNode util_node(ModuleName::Parse("Util").Value(), "Util");
	graph.m_files_by_module.emplace(util_node.m_name, util_node.m_file_name);
	util_node.m_dependencies = { ModuleName::Parse("Core").Value() };
	graph.m_nodes.emplace(util_node.m_file_name, util_node);

	BuildGraph::BuildNode main_node(ModuleName::Parse("Main").Value(), "Main");
	graph.m_files_by_module.emplace(main_node.m_name, main_node.m_file_name);
	main_node.m_dependencies = { ModuleName::Parse("Lib").Value(), ModuleName::Parse("Util").Value() };
	graph.m_nodes.emplace(main_node.m_file_name, main_node);

	const std::vector<std::vector<std::string>> expected_tiers
	{
		{ "Core" },
		{ "Lib", "Util" },
		{ "Main" }
	};

	REQUIRE(graph.GetCompilationTiers() == expected_tiers);
}

TEST_CASE("ModuleManager preserves dependency metadata and strips module statements from nodes", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"Main/Main.mmt",
			"\n"
			"import { Lib, Util }\n"
			"use Lib.{PrintLine, Parse}\n"
			"def main = fn() -> Int => 0;\n"
		),
		MarmotTest::TempProjectFile
		(
			"Lib/Lib.mmt",
			"\n"
			"export { PrintLine, Parse, }\n"
			"def PrintLine = fn() -> Int => 0;\n"
			"def Parse = fn() -> Int => 0;\n"
		),
		MarmotTest::TempProjectFile
		(
			"Util/Util.mmt",
			"\n"
			"def value = 1;\n"
		)
	});

	const std::filesystem::path main_file_path = std::filesystem::weakly_canonical(project.Path("Main/Main.mmt"));
	const std::filesystem::path lib_file_path = std::filesystem::weakly_canonical(project.Path("Lib/Lib.mmt"));
	const std::filesystem::path util_file_path = std::filesystem::weakly_canonical(project.Path("Util/Util.mmt"));

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(main_file_path);
	if (!graph_result.HasValue())
	{
		FAIL(std::string(graph_result.Error().Rendered()));
	}

	const BuildGraph& graph = graph_result.Value();
	REQUIRE(graph.m_nodes.size() == 3);
	REQUIRE(graph.m_nodes.contains(main_file_path.parent_path().string()));
	REQUIRE(graph.m_nodes.contains(lib_file_path.parent_path().string()));
	REQUIRE(graph.m_nodes.contains(util_file_path.parent_path().string()));

	const BuildGraph::BuildNode& main_node = graph.m_nodes.at(main_file_path.parent_path().string());
	REQUIRE(main_node.m_dependencies == std::vector<ModuleName>{ ModuleName::Parse("Lib").Value(), ModuleName::Parse("Util").Value() });

	REQUIRE(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports.size() == 2);
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[0].m_module_name == "Lib");
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[0].m_symbol_name == "PrintLine");
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[1].m_module_name == "Lib");
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[1].m_symbol_name == "Parse");

	REQUIRE(graph.m_module_declarations.at(main_file_path.parent_path().string()).ModuleName() == "Main");
	REQUIRE(graph.m_module_declarations.at(lib_file_path.parent_path().string()).ModuleName() == "Lib");
	REQUIRE(graph.m_module_declarations.at(lib_file_path.parent_path().string()).HasExport("PrintLine"));
	REQUIRE(graph.m_module_declarations.at(lib_file_path.parent_path().string()).HasExport("Parse"));

	const std::vector<Token::Name> remaining_tokens = MarmotTest::CollectTokenNames(main_node.m_sources.front().m_tokens);
	CHECK(std::ranges::find(remaining_tokens, Token::Name::MODULE) == remaining_tokens.end());
	CHECK(std::ranges::find(remaining_tokens, Token::Name::IMPORT) == remaining_tokens.end());
	CHECK(std::ranges::find(remaining_tokens, Token::Name::USE) == remaining_tokens.end());
	CHECK(std::ranges::find(remaining_tokens, Token::Name::DEF) != remaining_tokens.end());

	const std::vector<std::vector<std::string>> expected_tiers
	{
		{ lib_file_path.parent_path().string(), util_file_path.parent_path().string() },
		{ main_file_path.parent_path().string() }
	};
	REQUIRE(graph.GetCompilationTiers() == expected_tiers);
}

TEST_CASE("ModuleManager rejects malformed export lists", "[module][discovery]")
{
	struct ExportSyntaxCase
	{
		std::string_view m_export;
		std::string_view m_message;
	};
	const ExportSyntaxCase cases[]
	{
		{ "public export", "Expected '{' after 'export'." },
		{ "export {}", "Expected at least one name in export list." },
		{ "private export { Value Other }", "Expected ',' or '}' in export list." },
		{ "export { Value,, 42 }", "Expected identifier in export list." },
		{ "export { Value, 42 }", "Expected identifier in export list." },
		{ "export { Value", "Expected '}' to close export list." }
	};

	for (const ExportSyntaxCase& test_case : cases)
	{
		CAPTURE(test_case.m_export);
		const MarmotTest::SourceFixture source(std::format("\ndef Value = 1;\ndef Other = 2;\n{}\n", test_case.m_export));
		MarmotResult::LexerResult tokens = Lexer(std::string(source.SourceCode()), source.FileName()).Lex();
		REQUIRE(tokens.HasValue());
		MarmotResult::ModuleManagerResult graph = ModuleManager::GenerateBuildGraph(std::move(tokens).Value(), source.FileName(), source.SourceLines(), CompilationInputs());
		REQUIRE_FALSE(graph.HasValue());
		CHECK(graph.Error().m_stage == CompilerStage::Module);
		CHECK(graph.Error().m_message == test_case.m_message);
		REQUIRE(graph.Error().m_location.HasValue());
		CHECK(graph.Error().m_location->m_line == 4);
	}
}

TEST_CASE("ModuleManager preserves dotted module names in use imports", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"Main/Main.mmt",
			"\n"
			"import { Math.Vector }\n"
			"use Math.Vector.{add, sub,}\n"
			"def main = fn() -> Int => 0;\n"
		),
		MarmotTest::TempProjectFile
		(
			"Math/Vector/Vector.mmt",
			"\n"
			"export { add, sub }\n"
			"def add = 1;\n"
			"def sub = 0;\n"
		)
	});

	const std::filesystem::path main_file_path = std::filesystem::weakly_canonical(project.Path("Main/Main.mmt"));

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(main_file_path);
	if (!graph_result.HasValue())
	{
		FAIL(std::string(graph_result.Error().Rendered()));
	}

	const BuildGraph& graph = graph_result.Value();
	REQUIRE(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports.size() == 2u);
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[0].m_module_name == "Math.Vector");
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[0].m_symbol_name == "add");
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[1].m_module_name == "Math.Vector");
	CHECK(graph.m_nodes.at(main_file_path.parent_path().string()).m_sources.front().m_use_imports[1].m_symbol_name == "sub");
}

TEST_CASE("ModuleManager returns a diagnostic for malformed dotted use syntax", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"InvalidUse/InvalidUse.mmt",
			"\n"
			"use Math..{add}\n"
			"def value = 1;\n"
		)
	});

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(project.Path("InvalidUse/InvalidUse.mmt"));
	REQUIRE_FALSE(graph_result.HasValue());

	const CompilerError& error = graph_result.Error();
	MarmotTest::ErrorExpectation expectation;
	expectation.m_stage = CompilerStage::Module;
	expectation.m_rendered_substrings = { "use statement" };
	RequireErrorMatches(error, expectation);
}

TEST_CASE("ModuleManager requires braced use lists without a semicolon", "[module][graph]")
{
	struct UseSyntaxCase
	{
		std::string_view m_statement;
		std::string_view m_message;
	};
	const UseSyntaxCase cases[]
	{
		{ "use Math.add", "Expected a braced list after the module name in a use statement." },
		{ "use Math.Vector.add", "Expected a braced list after the module name in a use statement." },
		{ "use Math.Vector.{add};", "A use statement ends at '}'. Remove the trailing ';'." }
	};

	for (const UseSyntaxCase& test_case : cases)
	{
		CAPTURE(test_case.m_statement);
		const MarmotTest::SourceFixture source(std::format("\n{}\ndef value = 1;\n", test_case.m_statement));
		MarmotResult::LexerResult tokens = Lexer(std::string(source.SourceCode()), source.FileName()).Lex();
		REQUIRE(tokens.HasValue());
		MarmotResult::ModuleManagerResult graph = ModuleManager::GenerateBuildGraph(std::move(tokens).Value(), source.FileName(), source.SourceLines(), CompilationInputs());
		REQUIRE_FALSE(graph.HasValue());
		CHECK(graph.Error().m_stage == CompilerStage::Module);
		CHECK(graph.Error().m_message == test_case.m_message);
		REQUIRE(graph.Error().m_location.HasValue());
		CHECK(graph.Error().m_location->m_line == 2);
	}
}

TEST_CASE("ModuleManager returns a diagnostic for import statements without braces", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"InvalidImport/InvalidImport.mmt",
			"\n"
			"import IO\n"
			"def value = 1;\n"
		)
	});

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(project.Path("InvalidImport/InvalidImport.mmt"));
	REQUIRE_FALSE(graph_result.HasValue());

	const CompilerError& error = graph_result.Error();
	CheckDiagnosticLocation(error, std::filesystem::weakly_canonical(project.Path("InvalidImport/InvalidImport.mmt")), 2);

	MarmotTest::ErrorExpectation expectation;
	expectation.m_stage = CompilerStage::Module;
	expectation.m_line = 2;
	expectation.m_message_substrings = { "Expected '{' after 'import'." };
	expectation.m_rendered_substrings = { "import IO", "import { IO }" };
	RequireErrorMatches(error, expectation);
}

TEST_CASE("ModuleManager preserves imported child lexer diagnostics across recursive imports", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"Main/Main.mmt",
			"\n"
			"import { Parent }\n"
			"def main = fn() -> Int => 0;\n"
		),
		MarmotTest::TempProjectFile
		(
			"Parent/Parent.mmt",
			"\n"
			"import { Broken }\n"
			"def value = 1;\n"
		),
		MarmotTest::TempProjectFile
		(
			"Broken/Broken.mmt",
			"\n"
			"def value = @;\n"
		)
	});

	const std::filesystem::path main_file_path = std::filesystem::weakly_canonical(project.Path("Main/Main.mmt"));
	const std::filesystem::path parent_file_path = std::filesystem::weakly_canonical(project.Path("Parent/Parent.mmt"));
	const std::filesystem::path broken_file_path = std::filesystem::weakly_canonical(project.Path("Broken/Broken.mmt"));

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(main_file_path);
	REQUIRE_FALSE(graph_result.HasValue());

	const CompilerError& error = graph_result.Error();
	CHECK(error.m_stage == CompilerStage::Lexer);
	CheckDiagnosticLocation(error, broken_file_path, 2);
	CHECK(error.m_message.find("Invalid character: @") != std::string::npos);
	CHECK(error.m_location->m_file_name != main_file_path.parent_path().string());
	CHECK(error.m_location->m_file_name != parent_file_path.string());
}

TEST_CASE("ModuleManager tags unresolved imports with a stable diagnostic code", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"Main/Main.mmt",
			"\n"
			"import { Missing }\n"
			"def main = fn() -> Int => 0;\n"
		)
	});

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(project.Path("Main/Main.mmt"));
	REQUIRE_FALSE(graph_result.HasValue());

	MarmotTest::ErrorExpectation expectation;
	expectation.m_stage = CompilerStage::Module;
	expectation.m_code = CompilerErrorCode::ModuleImportResolutionFailed;
	expectation.m_line = 2;
	expectation.m_message_substrings = { "Could not resolve import" };
	RequireErrorMatches(graph_result.Error(), expectation);
}

TEST_CASE("ModuleManager tags circular dependencies with a stable diagnostic code", "[module][graph]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile
		(
			"Main/Main.mmt",
			"\n"
			"import { A }\n"
			"def main = fn() -> Int => 0;\n"
		),
		MarmotTest::TempProjectFile
		(
			"A/A.mmt",
			"\n"
			"import { B }\n"
			"def value = 1;\n"
		),
		MarmotTest::TempProjectFile
		(
			"B/B.mmt",
			"\n"
			"import { A }\n"
			"def value = 2;\n"
		)
	});

	MarmotResult::Result<BuildGraph> graph_result = GenerateBuildGraphFromFile(project.Path("Main/Main.mmt"));
	REQUIRE_FALSE(graph_result.HasValue());

	MarmotTest::ErrorExpectation expectation;
	expectation.m_stage = CompilerStage::Module;
	expectation.m_code = CompilerErrorCode::ModuleCircularDependency;
	expectation.m_message_substrings = { "Import cycle: A -> B -> A." };
	RequireErrorMatches(graph_result.Error(), expectation);
}

TEST_CASE("Discovery names each cycle at the import that closes it", "[module][discovery]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile("Main/Main.mmt", "\nimport { A }\n"),
		MarmotTest::TempProjectFile("A/A.mmt", "\nimport { B }\n"),
		MarmotTest::TempProjectFile("B/B.mmt", "\nimport { C }\n")
	});
	std::string chain = "B -> C -> B";

	SECTION("A nested cycle starts at its nearest ancestor")
	{
		static_cast<void>(project.WriteSourceFile("C/C.mmt", "\nimport { B }\n"));
	}
	SECTION("A cycle through the entry starts at the entry")
	{
		static_cast<void>(project.WriteSourceFile("C/C.mmt", "\nimport { Main }\n"));
		chain = "Main -> A -> B -> C -> Main";
	}
	SECTION("A self import is a cycle of one module")
	{
		static_cast<void>(project.WriteSourceFile("C/C.mmt", "\nimport { C }\n"));
		chain = "C -> C";
	}

	MarmotResult::ModuleManagerResult graph = GenerateBuildGraphFromFile(project.Path("Main/Main.mmt"));
	REQUIRE(!graph.HasValue());
	REQUIRE(graph.Error().m_code == CompilerErrorCode::ModuleCircularDependency);
	CHECK(graph.Error().m_message == std::format("Import cycle: {}.", chain));
	CheckDiagnosticLocation(graph.Error(), std::filesystem::weakly_canonical(project.Path("C/C.mmt")), 2);
}

TEST_CASE("Discovery preserves cycle error precedence within and after its owning module", "[module][discovery]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile("Main/Main.mmt", "\nimport { A }\n"),
		MarmotTest::TempProjectFile("A/A.mmt", "\nimport { B }\n"),
		MarmotTest::TempProjectFile("B/B.mmt", "\nimport { A }\n")
	});
	CompilerErrorCode code = CompilerErrorCode::ModuleCircularDependency;
	std::filesystem::path file = project.Path("B/B.mmt");
	SECTION("An error inside the cycle's owner takes precedence")
	{
		static_cast<void>(project.WriteSourceFile("A/A.mmt", "\nimport { B, Missing }\n"));
		code = CompilerErrorCode::ModuleImportResolutionFailed;
		file = project.Path("A/A.mmt");
	}
	SECTION("An error after the cycle's owner does not take precedence")
	{
		static_cast<void>(project.WriteSourceFile("Main/Main.mmt", "\nimport { A, Missing }\n"));
	}

	MarmotResult::ModuleManagerResult graph = GenerateBuildGraphFromFile(project.Path("Main/Main.mmt"));
	REQUIRE(!graph.HasValue());
	REQUIRE(graph.Error().m_code == code);
	CheckDiagnosticLocation(graph.Error(), std::filesystem::weakly_canonical(file), 2);
}

TEST_CASE("Discovery retains shared and duplicate import edges once", "[module][discovery]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile("Main/Main.mmt", "\nimport { Left, Right, Left }\n"),
		MarmotTest::TempProjectFile("Left/Left.mmt", "\nimport { Shared }\n"),
		MarmotTest::TempProjectFile("Right/Right.mmt", "\nimport { Shared, Left }\n"),
		MarmotTest::TempProjectFile("Shared/Shared.mmt", "\nexport { Value }\ndef Value = 1;\n")
	});
	const std::string main = std::filesystem::weakly_canonical(project.Path("Main/Main.mmt")).string();
	const std::string left = std::filesystem::weakly_canonical(project.Path("Left/Left.mmt")).string();
	const std::string right = std::filesystem::weakly_canonical(project.Path("Right/Right.mmt")).string();
	const std::string shared = std::filesystem::weakly_canonical(project.Path("Shared/Shared.mmt")).string();
	MarmotResult::ModuleManagerResult graph = GenerateBuildGraphFromFile(main);
	REQUIRE(graph.HasValue());
	REQUIRE(graph->m_nodes.size() == 4u);
	REQUIRE(graph->m_module_declarations.size() == 4u);
	REQUIRE(graph->m_nodes.at(std::filesystem::path(main).parent_path().string()).m_dependencies == std::vector<ModuleName>{ ModuleName::Parse("Left").Value(), ModuleName::Parse("Right").Value() });
	REQUIRE(graph->m_nodes.at(std::filesystem::path(right).parent_path().string()).m_dependencies == std::vector<ModuleName>{ ModuleName::Parse("Shared").Value(), ModuleName::Parse("Left").Value() });
	REQUIRE(graph->m_module_declarations.at(std::filesystem::path(shared).parent_path().string()).HasExport("Value"));
	REQUIRE(graph->GetCompilationTiers() == std::vector<std::vector<std::string>>{ { std::filesystem::path(shared).parent_path().string() }, { std::filesystem::path(left).parent_path().string() }, { std::filesystem::path(right).parent_path().string() }, { std::filesystem::path(main).parent_path().string() } });
}

TEST_CASE("Compiler tags missing exported symbols with a stable module diagnostic code", "[module][graph]")
{
	const std::string source_code =
		R"(
export { missing }
def main = fn() -> Int => 0;
)";

	MarmotResult::ExecutableDiagnosticsResult compile_result = MarmotTest::CompileSnippet(source_code, "MissingExport.mmt");
	REQUIRE_FALSE(compile_result.HasValue());

	MarmotTest::ErrorExpectation expectation;
	expectation.m_stage = CompilerStage::Module;
	expectation.m_code = CompilerErrorCode::ModuleMissingExportedSymbol;
	expectation.m_message_substrings = { "exported but not defined", "missing" };
	RequireErrorMatches(compile_result.Error().First(), expectation);
}
