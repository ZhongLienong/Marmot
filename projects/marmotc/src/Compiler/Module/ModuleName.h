#pragma once

#include "Support/Optional.h"

#include <compare>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

class ModuleName
{
public:
	struct Hash
	{
		size_t operator()(const ModuleName& name) const;
	};

	static MarmotCompiler::Optional<ModuleName> Parse(std::string_view spelling);

	const std::string& Spelling() const;
	ModuleName Namespace() const;
	std::filesystem::path SourcePath(bool within_namespace) const;

	auto operator<=>(const ModuleName&) const = default;

private:
	explicit ModuleName(std::string_view spelling);

	std::string m_spelling;
};
