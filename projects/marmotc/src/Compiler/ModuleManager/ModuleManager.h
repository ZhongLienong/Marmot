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

private:
	struct DiscoveryState;

	enum class StatementType { MODULE, EXPORT, IMPORT, USE };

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

	struct ImportSite
	{
		const ModuleName& m_name;
		const Token& m_token;
		const BuildGraph::BuildNode& m_importer;
	};

	TokenStream m_tokens;
	std::string m_file_name;
	std::vector<std::string> m_source_lines;

	ModuleManager(TokenStream tokens, std::string_view file_name, std::vector<std::string> source_lines);

	MarmotResult::Result<ModuleManager> LoadImportedModule(const std::filesystem::path& file_path, const CompilationInputs& inputs, int import_line) const;
	MarmotResult::VoidResult DiscoverModule(DiscoveryState& discovery, const ImportSite* import_site = nullptr);
	static MarmotResult::VoidResult CheckImportedName(const ImportSite& site, const ModuleDeclaration& declaration);

	std::vector<StatementSpan> ScanModuleStatements(const TokenStream& tokens);

	int ComputeStatementEnd(const TokenStream& tokens, int start, StatementType type);

	MarmotResult::Result<const StatementSpan*> FindModuleDeclaration(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const;

	MarmotResult::Result<std::string> ExtractModuleName(const TokenStream& tokens, const StatementSpan& module_span) const;

	MarmotResult::Result<ModuleDeclaration> ExtractModuleDeclaration(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const;

	MarmotResult::Result<std::vector<SourceImport>> ExtractImports(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const;

	MarmotResult::Result<std::vector<UseImport>> ExtractUseStatements(const TokenStream& tokens, const std::vector<StatementSpan>& spans);

	static void SkipWhiteSpace(const TokenStream& tokens, int& current_index);

	// Steps past a `{...}` block, nested braces included; false when none starts at `current_index`.
	static bool SkipBracedBlock(const TokenStream& tokens, int& current_index);

};
