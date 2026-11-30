#include "ImportResolver.h"

#include <algorithm>
#include <format>
#include <set>

ImportResolver::ImportResolver(const CompilationInputs& inputs)
	: m_inputs(inputs)
{
}

MarmotCompiler::Expected<std::filesystem::path, std::string> ImportResolver::Resolve(const ModuleName& name) const
{
	std::set<std::filesystem::path> matches;
	const auto consider = [&](const std::filesystem::path& directory)
	{
		std::error_code error;
		for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
		{
			if (it->path().extension() == ".mmt" && it->is_regular_file())
			{
				matches.insert(std::filesystem::weakly_canonical(directory));
				break;
			}
		}
	};

	if (const auto root = m_inputs.ModuleRoots().find(name.Namespace()); root != m_inputs.ModuleRoots().end())
	{
		consider(root->second / name.SourcePath(true));
	}
	else
	{
		for (const std::filesystem::path& search_path : m_inputs.SearchPaths())
		{
			consider(search_path / name.SourcePath(false));
		}
	}

	if (matches.empty())
	{
		return MarmotCompiler::Failure(std::format("Could not resolve import: {}", name.Spelling()));
	}
	if (matches.size() > 1u)
	{
		return MarmotCompiler::Failure(std::format("Import '{}' matches more than one module directory.", name.Spelling()));
	}
	return *matches.begin();
}

MarmotCompiler::Expected<ModuleName, std::string> ImportResolver::NameForDirectory(const std::filesystem::path& directory) const
{
	std::set<std::string> names;
	std::ptrdiff_t owning_root_depth = -1;
	const auto consider = [&](const std::filesystem::path& root, std::string prefix)
	{
		const std::filesystem::path relative = directory.lexically_relative(root);
		if (relative.empty() || *relative.begin() == "..")
		{
			return;
		}
		const std::ptrdiff_t depth = std::distance(root.begin(), root.end());
		if (depth < owning_root_depth)
		{
			return;
		}
		if (depth > owning_root_depth)
		{
			owning_root_depth = depth;
			names.clear();
		}
		if (relative != ".")
		{
			for (const std::filesystem::path& component : relative)
			{
				const std::string segment = component.string();
				if (segment.contains('.') || !ModuleName::Parse(segment))
				{
					names.emplace();
					return;
				}
				if (!prefix.empty())
				{
					prefix += '.';
				}
				prefix += segment;
			}
		}
		names.insert(std::move(prefix));
	};
	for (const auto& [prefix, root] : m_inputs.ModuleRoots())
	{
		consider(root, prefix.Spelling());
	}
	for (const std::filesystem::path& root : m_inputs.SearchPaths())
	{
		consider(root, {});
	}
	if (names.size() > 1u)
	{
		return MarmotCompiler::Failure(std::format("Source roots give '{}' more than one module name.", directory.string()));
	}
	const std::string spelling = names.empty() ? directory.filename().string() : *names.begin();
	if (const MarmotCompiler::Optional<ModuleName> name = ModuleName::Parse(spelling); name.HasValue())
	{
		return *name;
	}
	return MarmotCompiler::Failure(std::format("Module directory '{}' needs a valid module name.", directory.string()));
}
