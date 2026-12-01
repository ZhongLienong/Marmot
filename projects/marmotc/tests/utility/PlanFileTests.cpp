#include <catch2/catch_test_macros.hpp>

#include "Utility/BuildPlan/BuildPlan.h"
#include "Utility/Driver/MarmotDriver.h"
#include "support/ScopedEnvVar.h"
#include "support/CompileHelpers.h"
#include "support/TempProject.h"
#include "Support/Optional.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace
{
	MarmotTest::TempProject PlanProject()
	{
		return MarmotTest::TempProject
		({
			MarmotTest::TempProjectFile("src/Main/Main.mmt", "\nimport { Greeting }\ndef main = fn() -> Int => Greeting::Answer();\n"),
			MarmotTest::TempProjectFile("lib/Greeting/Greeting.mmt", "\nexport { Answer }\ndef Answer = fn() -> Int => 42;\n"),
			MarmotTest::TempProjectFile("native/bin/native.dll", "not a library\n"),
		});
	}

	std::string CheckError(std::string_view json, const std::filesystem::path& base)
	{
		const MarmotBuildPlan::PlanResult plan = MarmotBuildPlan::Parse(json, base);
		REQUIRE_FALSE(plan.HasValue());
		return plan.Error();
	}
}

TEST_CASE("A build plan resolves its paths against the plan's directory", "[plan]")
{
	const MarmotTest::TempProject project = PlanProject();
	const MarmotBuildPlan::PlanResult plan = MarmotBuildPlan::Parse(R"({
		"version": 1,
		"entry": "src/Main/Main.mmt",
		"search_paths": ["lib"],
		"module_roots": { "Vendor": "lib/../src" },
		"native_libraries": [
			{ "name": "native", "thread_safe": true, "checksum": "sha256:00" },
			{ "name": "plain" }
		]
	})", project.Root());
	REQUIRE(plan.HasValue());

	CHECK(plan->m_entry == MarmotCompiler::Optional<std::filesystem::path>(project.Path("src/Main/Main.mmt")));
	REQUIRE(plan->m_inputs.SearchPaths().size() == 1u);
	CHECK(plan->m_inputs.SearchPaths().front() == std::filesystem::weakly_canonical(project.Path("lib")));
	CHECK(plan->m_inputs.ModuleRoots().at(ModuleName::Parse("Vendor").Value()) == std::filesystem::canonical(project.Path("src")));

	REQUIRE(plan->m_inputs.NativeLibraryPolicies().size() == 2u);
	const NativeLibraryPolicy& native = plan->m_inputs.NativeLibraryPolicies().at("native");
	CHECK(native.m_thread_safe);
	CHECK(native.m_checksum == MarmotCompiler::Optional<std::string>("sha256:00"));
	const NativeLibraryPolicy& plain = plan->m_inputs.NativeLibraryPolicies().at("plain");
	CHECK_FALSE(plain.m_thread_safe);
	CHECK_FALSE(plain.m_checksum.HasValue());
}

TEST_CASE("A build plan rejects what it does not understand", "[plan]")
{
	const MarmotTest::TempProject project = PlanProject();
	const std::filesystem::path base = project.Root();

	CHECK(CheckError(R"([])", base) == "the plan must be a JSON object, found array");
	CHECK(CheckError(R"({"entry": "src/Main/Main.mmt"})", base) == "plan: missing \"version\"");
	CHECK(CheckError(R"({"version": 2, "entry": "src/Main/Main.mmt"})", base) == "version: this compiler reads plan version 1; the plan says 2");
	const MarmotBuildPlan::PlanResult without_entry = MarmotBuildPlan::Parse(R"({"version": 1, "search_paths": ["lib"]})", base);
	REQUIRE(without_entry.HasValue());
	CHECK_FALSE(without_entry->m_entry.HasValue());
	CHECK(CheckError(R"({"version": 1, "entry": "src/Missing/Missing.mmt"})", base).starts_with("entry: no such module directory: "));
	CHECK(CheckError(R"({"version": 1, "entry": "src/Main/Main.mmt", "serach_paths": []})", base) == "plan: unknown member \"serach_paths\"");
	CHECK(CheckError(R"({"version": 1, "entry": "src/Main/Main.mmt", "search_paths": ["lib", 3]})", base) == "search_paths[1]: expected a string, found number");
	CHECK(CheckError(R"({"version": 1, "entry": "src/Main/Main.mmt", "search_paths": ["nowhere"]})", base).starts_with("search_paths[0]: not a directory: "));
	CHECK(CheckError(R"({"version": 1, "native_libraries": [{"checksum": "sha256:00"}]})", base) == "native_libraries[0]: missing \"name\"");
	// Where a library's file is belongs to the machine that runs the program.
	CHECK(CheckError(R"({"version": 1, "native_libraries": [{"name": "n", "path": "n.dll"}]})", base)
		== "native_libraries[0]: unknown member \"path\"");
	CHECK(CheckError(R"({"version": 1, "library_paths": ["lib"]})", base) == "plan: unknown member \"library_paths\"");
	CHECK(CheckError(R"({"version": 1, "native_libraries": [{"name": "n", "threadsafe": true}]})", base)
		== "native_libraries[0]: unknown member \"threadsafe\"");
	CHECK(CheckError(R"({"version": 1, "native_libraries": [{"name": "n"}, {"name": "n"}]})", base)
		== "native_libraries[1]: a second library named \"n\"");
	CHECK(CheckError(R"({"version": 1, "native_packages": []})", base) == "plan: unknown member \"native_packages\"");
	CHECK(CheckError(R"({"version": 1,)", base).starts_with("line 1, column "));
}
