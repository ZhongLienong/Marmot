#include "support/SourceFixture.h"

#include <filesystem>
#include <sstream>
#include <utility>

namespace MarmotTest
{
	std::string SnippetPath(std::string file_name)
	{
		const std::filesystem::path path(file_name);
		return path.has_parent_path() ? file_name : (path.stem() / path).generic_string();
	}

	SourceFixture::SourceFixture(std::string source_code, std::string file_name)
		: m_source_code(std::move(source_code)),
		m_file_name(SnippetPath(std::move(file_name))),
		m_source_lines(SplitSourceLines(m_source_code))
	{
	}

	const std::string& SourceFixture::SourceCode() const
	{
		return m_source_code;
	}

	const std::string& SourceFixture::FileName() const
	{
		return m_file_name;
	}

	const std::vector<std::string>& SourceFixture::SourceLines() const
	{
		return m_source_lines;
	}

	std::vector<std::string> SourceFixture::SplitSourceLines(const std::string& source_code)
	{
		std::vector<std::string> source_lines;
		std::istringstream stream(source_code);
		std::string line;
		while (std::getline(stream, line))
		{
			source_lines.emplace_back(line);
		}

		return source_lines;
	}
}
