#include "ModuleManager.h"
#include "Compiler/Error/CompilerError.h"
#include "Compiler/ImportResolver/ImportResolver.h"
#include "Compiler/Lexer/Lexer.h"
#include "Compiler/Source/Source.h"
#include "Compiler/Token/Token.h"
#include "Support/Expected.h"
#include "Support/Optional.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <ranges>
#include <set>
#include <unordered_set>
#include <sstream>
#include <unordered_map>

using namespace std::string_literals;

namespace
{
	// `A -> B -> A`, by module name, pointing at the import that closes it.
	CompilerError ImportCycleError(std::ranges::subrange<std::vector<ModuleName>::const_iterator> cycle, const Token& import_token, const ModuleSourceFile& importer)
	{
		const std::string chain = cycle
			| std::views::transform(&ModuleName::Spelling)
			| std::views::join_with(std::string_view(" -> "))
			| std::ranges::to<std::string>();
		return CompilerError::WithToken
		(
			CompilerStage::Module,
			std::format("Import cycle: {} -> {}.", chain, cycle.front().Spelling()),
			import_token,
			importer.m_file_name,
			importer.m_source_lines,
			"A module cannot import itself, directly or through the modules it imports.",
			CompilerErrorCode::ModuleCircularDependency
		);
	}
}

struct ModuleManager::DiscoveryState
{
	const CompilationInputs& m_inputs;
	BuildGraph m_build_graph;
	std::vector<ModuleName> m_active_modules;
	// Report a cycle after finishing the imports of the module it leads back to.
	std::unordered_map<ModuleName, CompilerError, ModuleName::Hash> m_cycles;

	explicit DiscoveryState(const CompilationInputs& inputs)
		: m_inputs(inputs)
	{
	}
};

ModuleManager::ModuleManager(TokenStream tokens, std::string_view file_name, std::vector<std::string> source_lines)
	: m_tokens(std::move(tokens)),
	m_file_name(file_name),
	m_source_lines(std::move(source_lines))
{
}

MarmotResult::ModuleManagerResult ModuleManager::GenerateBuildGraph(TokenStream tokens, std::string_view file_name, std::vector<std::string> source_lines, const CompilationInputs& inputs)
{
	ModuleManager entry(std::move(tokens), file_name, std::move(source_lines));
	return GenerateBuildGraph(std::filesystem::absolute(entry.m_file_name).parent_path(), inputs, &entry);
}

MarmotResult::ModuleManagerResult ModuleManager::GenerateBuildGraph(const std::filesystem::path& directory, const CompilationInputs& inputs)
{
	return GenerateBuildGraph(directory, inputs, nullptr);
}

MarmotResult::ModuleManagerResult ModuleManager::GenerateBuildGraph(const std::filesystem::path& directory, const CompilationInputs& inputs, ModuleManager* entry_source)
{
	const std::filesystem::path canonical = std::filesystem::weakly_canonical(directory);
	DiscoveryState discovery(inputs);
	discovery.m_build_graph.m_entry = canonical.string();
	const auto name = ImportResolver(inputs).NameForDirectory(canonical);
	if (!name)
	{
		return MarmotCompiler::Failure(CompilerError::WithFile(CompilerStage::Module, name.Error(), canonical.string()));
	}
	return DiscoverModule(discovery, canonical, *name, entry_source).Transform([&]()
	{
		return std::move(discovery.m_build_graph);
	});
}

MarmotResult::Result<ModuleManager> ModuleManager::LoadSourceFile(const std::filesystem::path& file_path, const CompilationInputs& inputs)
{
	std::string source;
	if (const std::string* overlay = inputs.SourceOverlay(file_path); overlay != nullptr)
	{
		source = *overlay;
	}
	else
	{
		std::ifstream file(file_path, std::ios::binary);
		// Linux opens a directory as a stream that reads nothing.
		if (std::filesystem::is_directory(file_path) || !file.is_open())
		{
			return MarmotCompiler::Failure(CompilerError::WithFile(CompilerStage::Module, "Could not open source file", file_path.string(), CompilerErrorCode::ModuleImportFileOpenFailed));
		}
		std::ostringstream buffer;
		buffer << file.rdbuf();
		source = std::move(buffer).str();
	}

	MarmotSource::RemoveByteOrderMark(source);
	std::vector<std::string> source_lines;
	std::istringstream stream(source);
	std::string line;
	while (std::getline(stream, line))
	{
		source_lines.push_back(std::move(line));
	}
	MarmotResult::LexerResult lexed = Lexer(std::move(source), file_path.string()).Lex();
	if (!lexed.HasValue())
	{
		return MarmotCompiler::Failure(std::move(lexed.Error()));
	}
	return ModuleManager(std::move(lexed).Value(), file_path.string(), std::move(source_lines));
}

MarmotResult::VoidResult ModuleManager::DiscoverModule(DiscoveryState& discovery, const std::filesystem::path& directory, const ModuleName& name, ModuleManager* entry_source)
{
	const std::string directory_key = directory.string();
	BuildGraph& graph = discovery.m_build_graph;
	std::set<std::filesystem::path> files;
	std::error_code error;
	for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
	{
		if (it->path().extension() == ".mmt" && it->is_regular_file())
		{
			files.insert(it->path());
		}
	}
	if (error && error != std::errc::no_such_file_or_directory)
	{
		return MarmotCompiler::Failure(CompilerError::WithFile(CompilerStage::Module, error.message(), directory_key));
	}
	if (entry_source != nullptr)
	{
		files.insert(std::filesystem::weakly_canonical(entry_source->m_file_name));
	}
	if (files.empty())
	{
		return MarmotCompiler::Failure(CompilerError::WithFile(CompilerStage::Module, "Module directory contains no .mmt files.", directory_key));
	}

	const auto [location, inserted] = graph.m_files_by_module.try_emplace(name, directory_key);
	if (!inserted && location->second != directory_key)
	{
		return MarmotCompiler::Failure(CompilerError::WithFile(CompilerStage::Module, std::format("Module '{}' is provided by '{}' and '{}'.", name.Spelling(), location->second, directory_key), directory_key));
	}

	BuildGraph::BuildNode& node = graph.m_nodes.try_emplace(directory_key, name, files.begin()->string()).first->second;
	std::vector<ModuleExport> exports;
	std::unordered_set<std::string> exported_names;
	for (const std::filesystem::path& file : files)
	{
		MarmotResult::Result<ModuleManager> loaded = entry_source != nullptr && std::filesystem::weakly_canonical(entry_source->m_file_name) == file
			? MarmotResult::Result<ModuleManager>(std::move(*entry_source))
			: LoadSourceFile(file, discovery.m_inputs);
		if (!loaded)
		{
			return MarmotCompiler::Failure(std::move(loaded.Error()));
		}

		ModuleManager& source = *loaded;
		const std::vector<StatementSpan> spans = source.ScanModuleStatements(source.m_tokens);
		auto source_imports = source.ExtractImports(source.m_tokens, spans);
		if (!source_imports)
		{
			return MarmotCompiler::Failure(std::move(source_imports.Error()));
		}
		auto use_imports = source.ExtractUseStatements(source.m_tokens, spans);
		if (!use_imports)
		{
			return MarmotCompiler::Failure(std::move(use_imports.Error()));
		}
		auto source_exports = source.ExtractExports(source.m_tokens, spans);
		if (!source_exports)
		{
			return MarmotCompiler::Failure(std::move(source_exports.Error()));
		}
		std::vector<ModuleName> imports;
		for (const SourceImport& imported : *source_imports)
		{
			if (!std::ranges::contains(imports, imported.m_name))
			{
				imports.push_back(imported.m_name);
			}
			if (node.m_import_tokens.try_emplace(imported.m_name, imported.m_token).second)
			{
				node.m_dependencies.push_back(imported.m_name);
			}
		}
		for (ModuleExport& exported : *source_exports)
		{
			if (!exported_names.insert(exported.m_symbol_name).second)
			{
				return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module,
					std::format("'{}' is exported more than once.", exported.m_symbol_name),
					exported.m_token, source.m_file_name, source.m_source_lines));
			}
			if (!exported.m_origin.empty() && std::ranges::none_of(imports, [&](const ModuleName& imported) { return imported.Spelling() == exported.m_origin; }))
			{
				return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module,
					std::format("Import '{}' in this file before re-exporting its names.", exported.m_origin),
					exported.m_token, source.m_file_name, source.m_source_lines));
			}
			exports.push_back(std::move(exported));
		}
		for (const StatementSpan& span : spans | std::views::reverse)
		{
			source.m_tokens.Erase(source.m_tokens.begin() + span.m_start, source.m_tokens.begin() + span.m_end);
		}
		node.m_sources.push_back(ModuleSourceFile{ std::move(source.m_file_name), std::move(source.m_tokens), std::move(source.m_source_lines), std::move(*use_imports), std::move(imports) });
	}

	graph.m_module_declarations.emplace(directory_key, ModuleDeclaration(name.Spelling(), std::move(exports)));
	discovery.m_active_modules.push_back(name);
	const ImportResolver resolver(discovery.m_inputs);
	for (const ModuleName& dependency : node.m_dependencies)
	{
		const Token& token = node.m_import_tokens.at(dependency);
		const ModuleSourceFile& importer = *std::ranges::find(node.m_sources, token.m_file_name, &ModuleSourceFile::m_file_name);
		const auto resolved = resolver.Resolve(dependency);
		if (!resolved)
		{
			return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module, resolved.Error(),
				token, importer.m_file_name, importer.m_source_lines, MarmotCompiler::None, CompilerErrorCode::ModuleImportResolutionFailed));
		}
		const auto canonical_name = resolver.NameForDirectory(*resolved);
		if (!canonical_name || *canonical_name != dependency)
		{
			const std::string message = canonical_name ? std::format("Use '{}' to import module '{}'.", canonical_name->Spelling(), resolved->string()) : canonical_name.Error();
			return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module, message,
				token, importer.m_file_name, importer.m_source_lines, MarmotCompiler::None, CompilerErrorCode::ModuleImportResolutionFailed));
		}

		const auto cycle_start = std::ranges::find(discovery.m_active_modules, dependency);
		if (cycle_start != discovery.m_active_modules.cend())
		{
			discovery.m_cycles.emplace(dependency, ImportCycleError(std::ranges::subrange(cycle_start, discovery.m_active_modules.cend()), token, importer));
		}
		else if (!graph.m_nodes.contains(resolved->string()))
		{
			auto discovered = DiscoverModule(discovery, *resolved, dependency);
			if (!discovered)
			{
				return discovered;
			}
		}
	}
	discovery.m_active_modules.pop_back();
	if (const auto cycle = discovery.m_cycles.find(name); cycle != discovery.m_cycles.end())
	{
		return MarmotCompiler::Failure(cycle->second);
	}
	return {};
}

void ModuleManager::SkipWhiteSpace(const TokenStream& tokens, int& current_index)
{
	while (current_index < tokens.Size() && tokens[current_index].m_token_name == Token::Name::WHITESPACE)
	{
		current_index += 1;
	}
};

bool ModuleManager::SkipBracedBlock(const TokenStream& tokens, int& current_index)
{
	if (current_index >= tokens.Size() || tokens[current_index].m_token_name != Token::Name::LEFT_BRACE)
	{
		return false;
	}

	current_index += 1;
	int depth = 1;
	while (current_index < tokens.Size() && depth > 0)
	{
		if (tokens[current_index].m_token_name == Token::Name::LEFT_BRACE)
		{
			depth += 1;
		}
		else if (tokens[current_index].m_token_name == Token::Name::RIGHT_BRACE)
		{
			depth -= 1;
		}
		current_index += 1;
	}
	return true;
}

std::vector<ModuleManager::StatementSpan> ModuleManager::ScanModuleStatements(const TokenStream& tokens)
{
	std::vector<StatementSpan> spans;
	int depth = 0;

	for (int i = 0; i < tokens.Size(); i += 1)
	{
		const Token& token = tokens[i];

		if (token.m_token_name == Token::Name::LEFT_BRACE || token.m_token_name == Token::Name::LEFT_PAREN
			|| token.m_token_name == Token::Name::LEFT_BRACKET)
		{
			depth += 1;
		}
		else if (token.m_token_name == Token::Name::RIGHT_BRACE || token.m_token_name == Token::Name::RIGHT_PAREN
			|| token.m_token_name == Token::Name::RIGHT_BRACKET)
		{
			depth -= 1;
		}
		else if (depth == 0)
		{
			StatementType stmt_type = StatementType::IMPORT;
			const bool is_module_statement = token.m_token_name == Token::Name::IMPORT
				|| token.m_token_name == Token::Name::USE || token.m_token_name == Token::Name::EXPORT;
			if (token.m_token_name == Token::Name::USE)
			{
				stmt_type = StatementType::USE;
			}
			else if (token.m_token_name == Token::Name::EXPORT)
			{
				stmt_type = StatementType::EXPORT;
			}

			if (is_module_statement)
			{
				int end = ComputeStatementEnd(tokens, i, stmt_type);
				spans.push_back(StatementSpan{ stmt_type, i, end, token.m_line });
				i = end - 1;
			}
		}
	}

	return spans;
}

int ModuleManager::ComputeStatementEnd(const TokenStream& tokens, int start, StatementType type)
{
	int current = start + 1;
	SkipWhiteSpace(tokens, current);

	if (type != StatementType::USE)
	{
		SkipBracedBlock(tokens, current);
		return current;
	}
	else if (type == StatementType::USE)
	{
		while
		(
			current < tokens.Size() &&
			(
				tokens[current].m_token_name == Token::Name::IDENTIFIER_LITERAL ||
				tokens[current].m_token_name == Token::Name::SINGLE_DOT
			)
		)
		{
			current += 1;
			SkipWhiteSpace(tokens, current);
		}

		SkipBracedBlock(tokens, current);
		SkipWhiteSpace(tokens, current);
		// Include a trailing semicolon in the span so extraction can diagnose it.
		if (current < tokens.Size() && tokens[current].m_token_name == Token::Name::SINGLE_SEMICOLON)
		{
			current += 1;
		}

		return current;
	}

	return current;
}

MarmotResult::Result<std::vector<ModuleExport>> ModuleManager::ExtractExports(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const
{
	std::vector<ModuleExport> all_exports;
	const auto export_error = [this](std::string_view message, const Token& token)
	{
		return MarmotCompiler::Failure(CompilerError::WithToken(CompilerStage::Module, message, token, m_file_name, m_source_lines));
	};

	for (const StatementSpan& span : spans)
	{
		if (span.m_type != StatementType::EXPORT)
		{
			continue;
		}

		int current = span.m_start + 1;
		const Token& export_token = tokens[span.m_start];
		SkipWhiteSpace(tokens, current);
		const auto at = [&tokens, &span, &current](Token::Name name)
		{
			return current < span.m_end && tokens[current].m_token_name == name;
		};

		if (!at(Token::Name::LEFT_BRACE))
		{
			return export_error("Expected '{' after 'export'.", export_token);
		}

		const Token& open_brace = tokens[current];
		current += 1;
		SkipWhiteSpace(tokens, current);
		if (at(Token::Name::RIGHT_BRACE))
		{
			return export_error("Expected at least one name in export list.", tokens[current]);
		}

		while (current < span.m_end && !at(Token::Name::END_OF_FILE))
		{
			if (!at(Token::Name::IDENTIFIER_LITERAL))
			{
				return export_error("Expected identifier in export list.", tokens[current]);
			}

			const Token* name = &tokens[current++];
			std::string origin;
			while (at(Token::Name::SINGLE_DOT))
			{
				origin.append(name->m_lexeme).push_back('.');
				current += 1;
				if (!at(Token::Name::IDENTIFIER_LITERAL))
				{
					return export_error("Expected module name after '.'.", tokens[current - 1]);
				}
				name = &tokens[current++];
			}
			if (at(Token::Name::DOUBLE_COLON))
			{
				origin.append(name->m_lexeme);
				current += 1;
				if (!at(Token::Name::IDENTIFIER_LITERAL))
				{
					return export_error("Expected name after '::'.", tokens[current - 1]);
				}
				name = &tokens[current++];
			}
			else if (!origin.empty())
			{
				return export_error("Expected '::' before the exported name.", *name);
			}
			all_exports.emplace_back(*name).m_origin = std::move(origin);
			SkipWhiteSpace(tokens, current);
			if (!at(Token::Name::COMMA))
			{
				break;
			}

			current += 1;
			SkipWhiteSpace(tokens, current);
			if (at(Token::Name::RIGHT_BRACE))
			{
				break;
			}
		}

		if (current >= span.m_end || at(Token::Name::END_OF_FILE))
		{
			return export_error("Expected '}' to close export list.", open_brace);
		}
		if (!at(Token::Name::RIGHT_BRACE))
		{
			return export_error("Expected ',' or '}' in export list.", tokens[current]);
		}
	}

	return all_exports;
}

MarmotResult::Result<std::vector<ModuleManager::SourceImport>> ModuleManager::ExtractImports(const TokenStream& tokens, const std::vector<StatementSpan>& spans) const
{
	std::vector<SourceImport> imports;
	const std::string_view import_suggestion = "Use 'import { IO }' to import a module by name.";

	const auto make_import_error = [this, import_suggestion](std::string_view message, const Token& token) -> CompilerError
	{
		return CompilerError::WithToken(CompilerStage::Module, message, token, m_file_name, m_source_lines, import_suggestion);
	};

	for (const StatementSpan& span : spans)
	{
		if (span.m_type == StatementType::IMPORT)
		{
			int current = span.m_start + 1;
			SkipWhiteSpace(tokens, current);
			const Token& import_token = tokens[span.m_start];

			if (current >= span.m_end || tokens[current].m_token_name != Token::Name::LEFT_BRACE)
			{
				const Token& error_token = current < tokens.Size() ? tokens[current] : import_token;
				return MarmotCompiler::Failure(make_import_error("Expected '{' after 'import'.", error_token));
			}

			current += 1;
			SkipWhiteSpace(tokens, current);

			bool parsed_any_import = false;
			while (current < span.m_end && tokens[current].m_token_name != Token::Name::RIGHT_BRACE)
			{
				Token import_entry_token = tokens[current];

				if (import_entry_token.m_token_name != Token::Name::IDENTIFIER_LITERAL)
				{
					return MarmotCompiler::Failure(make_import_error("Expected a module name.", import_entry_token));
				}
				std::string module_name = import_entry_token.m_lexeme;
				current += 1;
				SkipWhiteSpace(tokens, current);
				while (current < span.m_end && tokens[current].m_token_name == Token::Name::SINGLE_DOT)
				{
					const Token& dot = tokens[current];
					current += 1;
					SkipWhiteSpace(tokens, current);
					if (current >= span.m_end || tokens[current].m_token_name != Token::Name::IDENTIFIER_LITERAL)
					{
						return MarmotCompiler::Failure(make_import_error("Expected an identifier after '.' in module name.", dot));
					}

					const Token& segment = tokens[current];
					module_name.push_back('.');
					module_name.append(segment.m_lexeme);
					if (segment.m_line == import_entry_token.m_line)
					{
						const size_t offset = static_cast<size_t>(segment.m_column.Value() - import_entry_token.m_column.Value());
						import_entry_token.m_source_length = offset + segment.m_source_length.Value();
					}
					current += 1;
					SkipWhiteSpace(tokens, current);
				}
				imports.emplace_back(ModuleName::Parse(module_name).Value(), std::move(import_entry_token));

				parsed_any_import = true;

				if (current < span.m_end && tokens[current].m_token_name == Token::Name::COMMA)
				{
					current += 1;
					SkipWhiteSpace(tokens, current);
					continue;
				}

				if (current < span.m_end && tokens[current].m_token_name != Token::Name::RIGHT_BRACE)
				{
					return MarmotCompiler::Failure(make_import_error("Expected ',' or '}' in import list.", tokens[current]));
				}
			}

			if (!parsed_any_import)
			{
				const Token& error_token = current < tokens.Size() ? tokens[current] : import_token;
				return MarmotCompiler::Failure(make_import_error("Expected at least one import in import list.", error_token));
			}

			if (current >= span.m_end || tokens[current].m_token_name != Token::Name::RIGHT_BRACE)
			{
				return MarmotCompiler::Failure(make_import_error("Expected '}' to close import list.", import_token));
			}
		}
	}

	return imports;
}

MarmotResult::Result<std::vector<UseImport>> ModuleManager::ExtractUseStatements(const TokenStream& tokens, const std::vector<StatementSpan>& spans)
{
	std::vector<UseImport> use_imports;

	for (const StatementSpan& span : spans)
	{
		if (span.m_type == StatementType::USE)
		{
			int current = span.m_start + 1;
			SkipWhiteSpace(tokens, current);

			if (current >= tokens.Size() || tokens[current].m_token_name != Token::Name::IDENTIFIER_LITERAL)
			{
				return MarmotCompiler::Failure
				(
					MarmotError::GenerateModuleErrorWithContext
					(
						"Expected module name after 'use'.",
						span.m_line,
						m_file_name
					)
				);
			}

			std::vector<std::string> segments;
			segments.emplace_back(tokens[current].m_lexeme);
			current += 1;
			SkipWhiteSpace(tokens, current);

			bool parsed_braced_use = false;
			while (current < span.m_end && tokens[current].m_token_name == Token::Name::SINGLE_DOT)
			{
				const Token& dot_token = tokens[current];
				current += 1;
				SkipWhiteSpace(tokens, current);

				if (current >= span.m_end)
				{
					return MarmotCompiler::Failure
					(
						MarmotError::GenerateModuleErrorWithContext
						(
							"Expected identifier or '{' after '.' in use statement.",
							dot_token.m_line,
							m_file_name
						)
					);
				}

				if (tokens[current].m_token_name == Token::Name::LEFT_BRACE)
				{
					const std::string module_name = segments | std::views::join_with('.') | std::ranges::to<std::string>();
					current += 1;
					SkipWhiteSpace(tokens, current);

					if (current < span.m_end && tokens[current].m_token_name == Token::Name::RIGHT_BRACE)
					{
						return MarmotCompiler::Failure
						(
							MarmotError::GenerateModuleErrorWithContext
							(
								"Expected at least one identifier in use import list.",
								tokens[current].m_line,
								m_file_name
							)
						);
					}

					while (current < span.m_end && tokens[current].m_token_name != Token::Name::RIGHT_BRACE)
					{
						if (tokens[current].m_token_name != Token::Name::IDENTIFIER_LITERAL)
						{
							return MarmotCompiler::Failure
							(
								MarmotError::GenerateModuleErrorWithContext
								(
									"Expected identifier in use import list.",
									tokens[current].m_line,
									m_file_name
								)
							);
						}

						use_imports.emplace_back(module_name, tokens[current].m_lexeme);
						current += 1;
						SkipWhiteSpace(tokens, current);

						if (current < span.m_end && tokens[current].m_token_name == Token::Name::COMMA)
						{
							current += 1;
							SkipWhiteSpace(tokens, current);
						}
						else if (current < span.m_end && tokens[current].m_token_name != Token::Name::RIGHT_BRACE)
						{
							return MarmotCompiler::Failure
							(
								MarmotError::GenerateModuleErrorWithContext
								(
									"Expected ',' or '}' in use import list.",
									tokens[current].m_line,
									m_file_name
								)
							);
						}
					}

					if (current >= span.m_end || tokens[current].m_token_name != Token::Name::RIGHT_BRACE)
					{
						return MarmotCompiler::Failure
						(
							MarmotError::GenerateModuleErrorWithContext
							(
								"Expected '}' to close use import list.",
								span.m_line,
								m_file_name
							)
						);
					}

					current += 1;
					SkipWhiteSpace(tokens, current);
					parsed_braced_use = true;
					break;
				}

				if (tokens[current].m_token_name != Token::Name::IDENTIFIER_LITERAL)
				{
					return MarmotCompiler::Failure
					(
						MarmotError::GenerateModuleErrorWithContext
						(
							"Expected identifier or '{' after '.' in use statement.",
							tokens[current].m_line,
							m_file_name
						)
					);
				}

				segments.emplace_back(tokens[current].m_lexeme);
				current += 1;
				SkipWhiteSpace(tokens, current);
			}

			if (!parsed_braced_use)
			{
				return MarmotCompiler::Failure(CompilerError::WithToken(
					CompilerStage::Module,
					"Expected a braced list after the module name in a use statement.",
					tokens[span.m_start], m_file_name, m_source_lines,
					"Write 'use Module.{name}' to bring a name into scope."));
			}

			if (current < span.m_end)
			{
				return MarmotCompiler::Failure(CompilerError::WithToken(
					CompilerStage::Module,
					"A use statement ends at '}'. Remove the trailing ';'.",
					tokens[current], m_file_name, m_source_lines));
			}
		}
	}

	return use_imports;
}
