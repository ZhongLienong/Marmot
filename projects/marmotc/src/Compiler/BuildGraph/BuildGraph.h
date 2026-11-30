#pragma once

#include "Compiler/CompilationInputs/CompilationInputs.h"
#include "Compiler/Token/Token.h"
#include "Compiler/Module/Module.h"

#include <string>
#include <unordered_map>
#include <vector>

struct ModuleSourceFile
{
	std::string m_file_name;
	TokenStream m_tokens;
	std::vector<std::string> m_source_lines;
	std::vector<UseImport> m_use_imports;
	std::vector<ModuleName> m_imports;
};

struct BuildGraph
{
	struct BuildNode
	{
		BuildNode(ModuleName name, std::string file_name);

		ModuleName m_name;
		std::string m_file_name;
		std::vector<ModuleSourceFile> m_sources;
		std::vector<ModuleName> m_dependencies;
		// Each dependency's first import, where a diagnostic about it points.
		std::unordered_map<ModuleName, Token, ModuleName::Hash> m_import_tokens;
	};

	std::string m_entry;
	std::unordered_map<std::string, BuildNode> m_nodes;
	std::unordered_map<std::string, ModuleDeclaration> m_module_declarations;
	std::unordered_map<ModuleName, std::string, ModuleName::Hash> m_files_by_module;

	std::vector<std::vector<std::string>> GetCompilationTiers() const;
	std::vector<ModuleName> GetInitializationOrder() const;
};
