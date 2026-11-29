#include "ImportResolver.h"

ImportResolver::ImportResolver(const CompilationInputs& inputs)
	: m_inputs(inputs)
{
}

MarmotCompiler::Optional<std::filesystem::path> ImportResolver::FindSource(const std::filesystem::path& path) const
{
	if (!std::filesystem::is_regular_file(path) && m_inputs.SourceOverlay(path) == nullptr)
	{
		return MarmotCompiler::None;
	}
	return std::filesystem::weakly_canonical(path);
}

MarmotCompiler::Optional<std::filesystem::path> ImportResolver::Resolve(const ModuleName& name) const
{
	const CompilationInputs::ModuleLocations& files = m_inputs.ModuleFiles();
	if (const auto file = files.find(name); file != files.end())
	{
		return FindSource(file->second);
	}

	const CompilationInputs::ModuleLocations& roots = m_inputs.ModuleRoots();
	if (const auto root = roots.find(name.Namespace()); root != roots.end())
	{
		return FindSource(root->second / name.SourcePath(true));
	}

	const std::filesystem::path relative = name.SourcePath(false);
	for (const std::filesystem::path& root : m_inputs.SearchPaths())
	{
		if (MarmotCompiler::Optional<std::filesystem::path> source = FindSource(root / relative))
		{
			return source;
		}
	}

	return MarmotCompiler::None;
}
