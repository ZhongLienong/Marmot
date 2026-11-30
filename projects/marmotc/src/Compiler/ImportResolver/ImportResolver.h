#pragma once

#include "Compiler/CompilationInputs/CompilationInputs.h"

#include <filesystem>

#include "Support/Optional.h"
#include "Support/Expected.h"

class ImportResolver
{
private:
	const CompilationInputs& m_inputs;

public:
	explicit ImportResolver(const CompilationInputs& inputs);

	MarmotCompiler::Expected<std::filesystem::path, std::string> Resolve(const ModuleName& name) const;
	MarmotCompiler::Expected<ModuleName, std::string> NameForDirectory(const std::filesystem::path& directory) const;
};
