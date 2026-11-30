#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Compiler/AbstractSyntaxTree/Type.h"
#include "Compiler/Token/Token.h"

// `Math.Vector` lives in the `Math` namespace; a module with no dots is its own.
[[nodiscard]] std::string_view TopLevelNamespace(std::string_view module_name);

struct ModuleExport
{
	std::string m_symbol_name;
	// The name in the export list, where a diagnostic about it points.
	Token m_token;
	std::string m_origin;

	explicit ModuleExport(Token token);
};

// Represents a symbol imported via 'use' statement
// e.g., "use IO.{Print, PrintLine}" creates UseImport entries for Print and PrintLine
struct UseImport
{
	std::string m_module_name;      // The module name (e.g., "IO")
	std::string m_symbol_name;      // The symbol name (e.g., "Print")

	UseImport(std::string_view module_name, std::string_view symbol_name);
};

struct ModuleDeclaration
{
	using ExportList = std::vector<ModuleExport>;

	explicit ModuleDeclaration(std::string_view module_name, ExportList exports);

	[[nodiscard]] const std::string& ModuleName() const;

	[[nodiscard]] const ExportList& Exports() const;

	bool HasExport(std::string_view symbol_name) const;

private:
	std::string m_module_name;
	ExportList m_exports;
};
