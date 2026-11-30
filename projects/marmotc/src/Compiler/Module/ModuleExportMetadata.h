#pragma once

#include "Compiler/Module/Module.h"
#include "Compiler/Module/TypeclassMetadata.h"
#include "Compiler/Module/GenericFunctionInfo.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

struct ModuleExportMetadata
{
	using TypeEnvironment = std::unordered_map<std::string, std::shared_ptr<MarmotType>>;
	using ExportSet = std::unordered_set<std::string>;
	std::string m_module_name;
	std::filesystem::path m_file_path;
	ExportSet m_symbols;
	TypeEnvironment m_type_signatures;
	TypeclassMetadataMap m_typeclass_metadata;
	GenericFunctions m_generic_functions;

	ModuleExportMetadata(std::string module_name, std::filesystem::path file_path, ExportSet symbols, TypeEnvironment type_signatures, TypeclassMetadataMap typeclass_metadata, GenericFunctions generic_functions);
};
