#include <catch2/catch_test_macros.hpp>

#include "Compiler/ImportResolver/ImportResolver.h"
#include "Utility/Driver/MarmotDriver.h"
#include "support/ScopedEnvVar.h"
#include "support/TempProject.h"
#include "Support/Optional.h"

TEST_CASE("TempProject and ScopedEnvVar make system import resolution deterministic", "[module][support]")
{
	const MarmotTest::TempProject project
	({
		MarmotTest::TempProjectFile("Main.mmt", "module Main\n"),
		MarmotTest::TempProjectFile("stdlib/Std/IO.mmt", "module Std.IO\n")
	});

	const std::filesystem::path module_file_path = std::filesystem::weakly_canonical(project.Path("stdlib/Std/IO.mmt"));
	const MarmotTest::ScopedEnvVar marmot_path("MARMOT_PATH", project.Path("stdlib").string());

	const CompilationInputs inputs = MarmotDriver::EnvironmentCompilationInputs();
	const ImportResolver resolver(inputs);
	const MarmotCompiler::Optional<std::filesystem::path> resolved_import = resolver.Resolve(ModuleName::Parse("Std.IO").Value());

	REQUIRE(resolved_import.HasValue());
	REQUIRE(resolved_import.Value() == module_file_path);
}
