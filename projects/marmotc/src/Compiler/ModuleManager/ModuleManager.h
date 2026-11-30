#pragma once

#include "Compiler/BuildGraph/BuildGraph.h"
#include "Compiler/CompilationInputs/CompilationInputs.h"
#include "Compiler/Module/Module.h"
#include "Compiler/Result/Result.h"
#include "Compiler/Token/Token.h"

#include <string>
#include <vector>

namespace MarmotResult
{
	using ModuleManagerResult = Result<BuildGraph>;
}

class ModuleManager
{
public:
	static MarmotResult::ModuleManagerResult GenerateBuildGraph(TokenStream tokens, std::string_view file_name, std::vector<std::string> source_lines, const CompilationInputs& inputs);
	static MarmotResult::ModuleManagerResult GenerateBuildGraph(const std::filesystem::path& directory, const CompilationInputs& inputs);

private:
	struct DiscoveryState;

	enum class StatementType { EXPORT, IMPORT, USE };

	struct StatementSpan
	{
		StatementType m_type;
		int m_start;
		int m_end;
		int m_line;
	};

	struct SourceImport
	{
		ModuleName m_name;
		Token m_token;
	};

	TokenStream m_tokens;
	std::string m_file_name;
	std::vector<std::string> m_source_lines;

	ModuleManager(TokenStream tokens, std::string_view file_name, std::vector<std::string> source_lines);

	static MarmotResult::ModuleManagerResult GenerateBuildGraph(const std::filesystem::path& directory, const CompilationInputs& inputs, ModuleManager* entry_source);
	static MarmotResult::Result<ModuleManager> LoadSourceFile(const std::filesystem::path& file_path, const CompilationInputs& inputs);
	static MarmotResult::VoidResult DiscoverModule(DiscoveryState& discovery, const std::filesystem::path& directory, const ModuleName& name, ModuleManager* entry_source = nullptr);

	std::vector<StatementSpan> ScanModuleStatements(const TokenStream& tokens);

	int ComputeStatementEnd(const TokenStream& tokens, int start, StatementType type);

	MarmotResult::Result<std::vector<ModuleExport>> ExtractExports(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const;

	MarmotResult::Result<std::vector<SourceImport>> ExtractImports(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const;

	MarmotResult::Result<std::vector<UseImport>> ExtractUseStatements(const TokenStream& tokens, const std::vector<StatementSpan>& spans);

	static void SkipWhiteSpace(const TokenStream& tokens, int& current_index);

	// Steps past a `{...}` block, nested braces included; false when none starts at `current_index`.
	static bool SkipBracedBlock(const TokenStream& tokens, int& current_index);

};
