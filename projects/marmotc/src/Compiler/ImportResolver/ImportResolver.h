#pragma once

#include "Compiler/CompilationInputs/CompilationInputs.h"

#include <filesystem>

#include "Support/Optional.h"

class ImportResolver
{
private:
	const CompilationInputs& m_inputs;

public:
	explicit ImportResolver(const CompilationInputs& inputs);

	MarmotCompiler::Optional<std::filesystem::path> Resolve(const ModuleName& name) const;

private:
	MarmotCompiler::Optional<std::filesystem::path> FindSource(const std::filesystem::path& path) const;
};
