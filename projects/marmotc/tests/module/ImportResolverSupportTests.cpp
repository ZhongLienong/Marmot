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
		MarmotTest::TempProjectFile("Main/ain.mmt", "\n"),
		MarmotTest::TempProjectFile("stdlib/Std/IO/IO.mmt", "\n")
	});

	const std::filesystem::path module_file_path = std::filesystem::weakly_canonical(project.Path("stdlib/Std/IO"));
	const MarmotTest::ScopedEnvVar marmot_path("MARMOT_PATH", project.Path("stdlib").string());

	const CompilationInputs inputs = MarmotDriver::EnvironmentCompilationInputs();
	const ImportResolver resolver(inputs);
	const auto resolved_import = resolver.Resolve(ModuleName::Parse("Std.IO").Value());

	REQUIRE(resolved_import.HasValue());
	REQUIRE(resolved_import.Value() == module_file_path);
}
