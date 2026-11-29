#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "Compiler/Analysis/DefinitionAnalysis.h"
#include "Compiler/CompilationInputs/CompilationInputs.h"
#include "Compiler/Result/CompilationResult.h"
#include "Utility/BuildPlan/BuildPlan.h"
#include "Support/Expected.h"

namespace MarmotDriver
{
	struct DriverError
	{
		MarmotResult::CompilerReport m_report;
		bool m_is_compilation_failure = false;

		static DriverError Compilation(MarmotResult::CompilerReport report);

		[[nodiscard]] std::string Rendered() const;
	};

	using CompileFileWithReportResult = MarmotCompiler::Expected<MarmotResult::CompiledProgram, DriverError>;

	[[nodiscard]] bool ShouldEmitMachineReadableWarnings();
	// What marmotc compiles with when it is given a file and no build plan:
	// The entry directory and MARMOT_PATH supply named imports for standalone files.
	[[nodiscard]] CompilationInputs EnvironmentCompilationInputs(const std::filesystem::path& entry = {});
	// Compiles with EnvironmentCompilationInputs().
	[[nodiscard]] MarmotResult::CompiledProgramReportResult CompileSourceWithReport(std::string source_code, std::string file_name);
	[[nodiscard]] MarmotResult::CompiledProgramReportResult CompileSourceWithReport(std::string source_code, std::string file_name, CompilationInputs inputs);
	// Compiles with EnvironmentCompilationInputs().
	[[nodiscard]] CompileFileWithReportResult CompileFileWithReport(const std::filesystem::path& file_path);
	// Compiles with exactly `inputs` (a build plan's).
	[[nodiscard]] CompileFileWithReportResult CompileFileWithReport(const std::filesystem::path& file_path, CompilationInputs inputs);
	[[nodiscard]] EditorAnalysis AnalyzeFile(const std::filesystem::path& file_path, CompilationInputs inputs);
}
