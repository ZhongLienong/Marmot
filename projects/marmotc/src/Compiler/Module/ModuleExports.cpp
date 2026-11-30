#include "ModuleExports.h"
#include "Compiler/BuildGraph/BuildGraph.h"
#include "Compiler/Lowering/Lowering.h"
#include "Support/Expected.h"
#include "Support/Optional.h"

#include <format>
#include <algorithm>
#include <utility>

ModuleExports::ModuleExports(const ModuleDeclaration& declaration, std::filesystem::path file_path, TypeEnvironment types, TypeclassMetadataMap typeclasses, std::unordered_set<std::string> local_classes)
	: m_module_name(declaration.ModuleName()),
	m_file_path(std::move(file_path)),
	m_declarations(declaration.Exports()),
	m_types(std::move(types)),
	m_typeclasses(std::move(typeclasses)),
	m_local_classes(std::move(local_classes))
{
	for (const ModuleExport& exported : m_declarations)
	{
		m_names.insert(exported.m_symbol_name);
		const TypeclassMetadataMap::const_iterator typeclass = m_typeclasses.find(exported.m_symbol_name);
		if (typeclass != m_typeclasses.cend())
		{
			for (const std::string& method : typeclass->second.InstanceMethods())
			{
				m_names.insert(method);
			}
		}
	}
}

const std::string& ModuleExports::ModuleName() const
{
	return m_module_name;
}

const ModuleExportMetadata::ExportSet& ModuleExports::Names() const
{
	return m_names;
}

void ModuleExports::RecordInferredTypes(const TypeEnvironment& inferred)
{
	// Unannotated definitions only acquire their exported types after checking.
	for (const ModuleExport& exported : m_declarations)
	{
		if (m_types.contains(exported.m_symbol_name))
		{
			continue;
		}
		const TypeEnvironment::const_iterator type = inferred.find(exported.m_symbol_name);
		if (type != inferred.cend())
		{
			m_types[exported.m_symbol_name] = type->second;
		}
	}
}

MarmotCompiler::Expected<PublishedModuleExports, CompilerError> ModuleExports::Publish(LoweredModule& lowered, const ModuleImports& imports, std::span<const ModuleSourceFile> sources) &&
{
	std::unordered_set<std::string> defined;
	for (const LoweredExport& exported : lowered.m_exports)
	{
		defined.insert(exported.m_name);
	}
	for (const std::string& name : m_local_classes)
	{
		defined.insert(name);
		for (const std::string& method : m_typeclasses.at(name).InstanceMethods())
		{
			defined.insert(method);
		}
	}
	for (const auto& [name, type] : m_types)
	{
		defined.insert(name);
	}

	PublishedModuleExports published;
	// Source order fixes which invalid export is diagnosed first.
	for (const ModuleExport& exported : m_declarations)
	{
		const std::string& name = exported.m_symbol_name;
		if (exported.m_origin.empty() && defined.contains(name))
		{
			continue;
		}
		if (!exported.m_origin.empty() && imports.AccessFrom(exported.m_origin, name) == ImportedSymbolAccess::Accessible)
		{
			if (defined.contains(name))
			{
				const ModuleSourceFile& source = *std::ranges::find(sources, exported.m_token.m_file_name, &ModuleSourceFile::m_file_name);
				return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module,
					std::format("Re-export '{}' conflicts with a definition in '{}'.", name, m_module_name),
					exported.m_token, source.m_file_name, source.m_source_lines));
			}
			published.m_reexports[name] = exported.m_origin;
			imports.Reexport(name, exported.m_origin, m_types, lowered.m_generic_functions);
			continue;
		}
		const std::string message = exported.m_origin.empty()
			? std::format("Symbol '{}' is exported but not defined in module '{}'", name, m_module_name)
			: std::format("Symbol '{}' is not exported by module '{}'.", name, exported.m_origin);
		const ModuleSourceFile& source = *std::ranges::find(sources, exported.m_token.m_file_name, &ModuleSourceFile::m_file_name);
		return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module, message, exported.m_token, source.m_file_name, source.m_source_lines, MarmotCompiler::None, CompilerErrorCode::ModuleMissingExportedSymbol));
	}
	published.m_export_metadata = std::make_shared<const ModuleExportMetadata>(m_module_name, m_file_path, std::move(m_names), std::move(m_types), std::move(m_typeclasses), std::move(lowered.m_generic_functions));
	return published;
}
