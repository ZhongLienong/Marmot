#include "ModuleName.h"

#include "Module.h"

#include <algorithm>
#include <ranges>

ModuleName::ModuleName(std::string_view spelling)
	: m_spelling(spelling)
{
}

size_t ModuleName::Hash::operator()(const ModuleName& name) const
{
	return std::hash<std::string>{}(name.m_spelling);
}

MarmotCompiler::Optional<ModuleName> ModuleName::Parse(std::string_view spelling)
{
	const auto is_letter = [](char character)
	{
		return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || character == '_';
	};
	for (const auto part : spelling | std::views::split('.'))
	{
		const std::string_view segment(part.begin(), part.end());
		if (segment.empty() || !is_letter(segment.front()) || Token::KeywordName(segment).HasValue() ||
			!std::ranges::all_of(segment.substr(1), [&](char character) { return is_letter(character) || (character >= '0' && character <= '9'); }))
		{
			return MarmotCompiler::None;
		}
	}
	if (spelling.empty())
	{
		return MarmotCompiler::None;
	}
	return ModuleName(spelling);
}

const std::string& ModuleName::Spelling() const
{
	return m_spelling;
}

ModuleName ModuleName::Namespace() const
{
	return ModuleName(TopLevelNamespace(m_spelling));
}

std::filesystem::path ModuleName::SourcePath(bool within_namespace) const
{
	const size_t dot = m_spelling.find('.');
	std::string relative = within_namespace
		? (dot == std::string::npos ? std::string() : m_spelling.substr(dot + 1))
		: m_spelling;
	std::ranges::replace(relative, '.', '/');
	return std::filesystem::path(relative);
}
