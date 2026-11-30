#pragma once

#include "Compiler/Analysis/DefinitionAnalysis.h"
#include "Compiler/CompilationInputs/CompilationInputs.h"
#include "Compiler/Result/CompilationResult.h"
#include <string>
#include <vector>

class CompilationTimings;

class Compiler
{
private:
	std::string m_source_code;
	std::string m_file_name;
	std::vector<std::string> m_source_lines;
	CompilationInputs m_inputs;
	bool m_entry_is_directory = false;

	MarmotResult::CompiledProgramReportResult CompileWithTimings(CompilationTimings& timings);

public:
	Compiler(std::string&& source_code, std::string&& file_name, CompilationInputs inputs = {});
	Compiler(const std::filesystem::path& directory, CompilationInputs inputs);

	MarmotResult::CompiledProgramReportResult CompileWithReport();
	EditorAnalysis Analyze();
	MarmotResult::ExecutableDiagnosticsResult Compile();
};
