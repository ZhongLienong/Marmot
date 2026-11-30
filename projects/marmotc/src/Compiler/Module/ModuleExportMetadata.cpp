#include "ModuleExportMetadata.h"

#include <utility>

ModuleExportMetadata::ModuleExportMetadata(std::string module_name, std::filesystem::path file_path, ExportSet symbols, TypeEnvironment type_signatures, TypeclassMetadataMap typeclass_metadata, GenericFunctions generic_functions)
	: m_module_name(std::move(module_name)),
	m_file_path(std::move(file_path)),
	m_symbols(std::move(symbols)),
	m_type_signatures(std::move(type_signatures)),
	m_typeclass_metadata(std::move(typeclass_metadata)),
	m_generic_functions(std::move(generic_functions))
{
}
