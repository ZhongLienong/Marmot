#include "Module.h"

#include <algorithm>
#include <utility>

std::string_view TopLevelNamespace(std::string_view module_name)
{
	const size_t dot_position = module_name.find('.');
	return dot_position != std::string_view::npos ? module_name.substr(0u, dot_position) : module_name;
}

ModuleExport::ModuleExport(Token token)
	: m_symbol_name(token.m_lexeme),
	m_token(std::move(token))
{
}

UseImport::UseImport(std::string_view module_name, std::string_view symbol_name)
	: m_module_name(module_name),
	m_symbol_name(symbol_name)
{
}

ModuleDeclaration::ModuleDeclaration(std::string_view module_name, ExportList exports)
	: m_module_name(module_name),
	m_exports(std::move(exports))
{
}

const std::string& ModuleDeclaration::ModuleName() const
{
	return m_module_name;
}

const ModuleDeclaration::ExportList& ModuleDeclaration::Exports() const
{
	return m_exports;
}

bool ModuleDeclaration::HasExport(std::string_view symbol_name) const
{
	return std::ranges::any_of(m_exports, [symbol_name](const ModuleExport& exported)
	{
		return exported.m_symbol_name == symbol_name;
	});
}
