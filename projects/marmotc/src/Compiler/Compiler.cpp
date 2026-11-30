#include "Utility/Diagnostics/Diagnostics.h"
#include "Support/Terminal/Terminal.h"
#include "Compiler/Source/Source.h"
#include "Compiler.h"
#include "Compiler/BuildGraph/BuildGraph.h"
#include "Compiler/CompilationTimings/CompilationTimings.h"
#include "Compiler/CompilationSchedule/CompilationSchedule.h"
#include "Compiler/CompilationSchedule/CompilationExecution.h"
#include "Compiler/BytecodeBackend/BytecodeBackend.h"
#include "Compiler/BytecodeLinker/BytecodeLinker.h"
#include "Compiler/Lexer/Lexer.h"
#include "Compiler/Lowering/Lowering.h"
#include "Compiler/AbstractSyntaxTree/Printer/AbstractSyntaxTreePrinter.h"
#include "Compiler/MarmotIR/Printer/MarmotIRPrinter.h"
#include "Compiler/MarmotIR/Verifier/MarmotIRVerifier.h"
#include "Compiler/MarmotIROptimizer/MarmotIROptimizer.h"
#include "Compiler/Module/CompiledModule.h"
#include "Compiler/Module/ModuleExportMetadataRegistry.h"
#include "Compiler/Module/ModuleExports.h"
#include "Compiler/ModuleManager/ModuleManager.h"
#include "Compiler/Names/SpecialNames.h"
#include "Compiler/Parser/Parser.h"
#include "Compiler/StaticAnalyzerManager/StaticAnalyzerManager.h"
#include "Compiler/TypeChecker/TypeChecker.h"
#include "Support/Expected.h"
#include "Support/Optional.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <mutex>
#include <print>
#include <ranges>
#include <sstream>
#include <exception>
#include <thread>
#include <type_traits>
#include <utility>

namespace
{
	enum class CompilationMode { Build, Analysis };

	struct ParsedModule
	{
		MarmotProgramTree m_ast;
		ModuleExports m_exports;
		std::vector<CompilerWarning> m_warnings;
		std::string m_initialization_file;
	};

	struct ModuleCompilationInput
	{
		BuildGraph::BuildNode m_source;
		ModuleDeclaration m_declaration;
		std::vector<std::shared_ptr<const ModuleExportMetadata>> m_dependencies;

		ModuleCompilationInput(BuildGraph::BuildNode source, ModuleDeclaration declaration, std::vector<std::shared_ptr<const ModuleExportMetadata>> dependencies)
			: m_source(std::move(source)),
			m_declaration(std::move(declaration)),
			m_dependencies(std::move(dependencies))
		{
		}
	};

	struct ModuleCompilationOptions
	{
		bool m_emit_bytecode;
		bool m_emit_marmot_ir;
		bool m_emit_ast;
		CompilationTimings& m_timings;

		ModuleCompilationOptions(const CompilationInputs& inputs, CompilationTimings& timings, CompilationMode mode)
			: m_emit_bytecode(mode == CompilationMode::Build),
			m_emit_marmot_ir(inputs.EmitsMarmotIR()),
			m_emit_ast(inputs.EmitsAst()),
			m_timings(timings)
		{
		}
	};

	struct TypeCheckedModule
	{
		MarmotProgramTree m_ast;
		ModuleExports m_exports;
		std::unordered_map<int, std::string> m_generic_parameter_names;
	};

	struct BuildGraphArtifacts
	{
		std::vector<BytecodeModule> m_bytecode_modules;
		std::vector<std::string> m_marmot_ir;
		std::vector<std::string> m_ast;
		MarmotResult::CompilerWarnings m_warnings;
		EditorSymbols m_symbols;
	};

	static MarmotResult::Result<ModuleImports> BuildImportContext(const ModuleCompilationInput& input)
	{
		return ModuleImports::Collect(input.m_dependencies).TransformError
		(
			[&input](ModuleImportConflict conflict)
			{
				const BuildGraph::BuildNode& source = input.m_source;
				const Token& token = source.m_import_tokens.at(source.m_dependencies.at(conflict.m_dependency_index));
				const ModuleSourceFile& file = *std::ranges::find(source.m_sources, token.m_file_name, &ModuleSourceFile::m_file_name);
				return CompilerError::WithToken(CompilerStage::Module, conflict.m_message, token, file.m_file_name, file.m_source_lines);
			}
		);
	}

	static MarmotResult::DiagnosticsResult<ParsedModule> ParseModule(ModuleCompilationInput& input, const ModuleImports& import_context)
	{
		BuildGraph::BuildNode& source = input.m_source;
		const ModuleDeclaration& declaration = input.m_declaration;
		std::vector<ModuleImports> file_imports;
		for (const ModuleSourceFile& file : source.m_sources)
		{
			std::vector<std::shared_ptr<const ModuleExportMetadata>> dependencies;
			for (const auto& dependency : input.m_dependencies)
			{
				if (std::ranges::any_of(file.m_imports, [&](const ModuleName& name) { return name.Spelling() == dependency->m_module_name; }))
				{
					dependencies.push_back(dependency);
				}
			}
			// The complete dependency set was already checked for conflicting instances.
			file_imports.push_back(ModuleImports::Collect(dependencies).Value());
		}
		Parser parser(TokenStream{}, source.m_file_name, source.m_sources.front().m_source_lines, import_context, {}, &declaration);
		MarmotResult::ParserResult ast = parser.ParseFiles(source.m_sources, file_imports);
		if (!ast.HasValue())
		{
			return MarmotCompiler::Failure(std::move(ast.Error()));
		}

		std::unordered_set<std::string> export_set_for_types;
		for (const ModuleExport& exported : declaration.Exports())
		{
			export_set_for_types.insert(exported.m_symbol_name);
		}

		TypeChecker::TypeEnvironment type_signatures = TypeChecker::ExtractTypeSignatures(ast.Value(), &export_set_for_types);

		std::vector<CompilerWarning> warnings = parser.GetWarnings();
		std::unordered_set<std::string> local_classes;
		for (const auto& statement : *ast)
		{
			if (statement->IsStatement<MarmotStatement::Class>())
			{
				local_classes.insert(statement->GetStatement<MarmotStatement::Class>().m_name.m_lexeme);
			}
		}

		return ParsedModule
		{
			std::move(*ast),
			ModuleExports(declaration, source.m_file_name, std::move(type_signatures), parser.GetTypeclassMetadata(), std::move(local_classes)),
			std::move(warnings),
			parser.InitializationFile()
		};
	}

	static MarmotResult::DiagnosticsResult<TypeCheckedModule> TypeCheckModule(ParsedModule parsed, const std::string& file_path, const std::vector<std::string>& module_source_lines, const ModuleImports& import_context)
	{
		TypeChecker type_checker(std::move(parsed.m_ast), file_path, module_source_lines, import_context.Types(), import_context.Typeclasses());
		MarmotResult::TypeCheckerResult typecheck_result = type_checker.TypeCheck();
		if (!typecheck_result.HasValue())
		{
			return MarmotCompiler::Failure(std::move(typecheck_result.Error()));
		}

		parsed.m_exports.RecordInferredTypes(type_checker.ModuleTypes());
		return TypeCheckedModule{ std::move(typecheck_result.Value()), std::move(parsed.m_exports), std::move(type_checker).TakeGenericParameterNames() };
	}

	// A violation is the compiler's bug, not the program's, so every one is
	// reported and the module stops.
	static CompilerError InvalidMarmotIR(const MarmotIRModule& module, const std::vector<MarmotIRViolation>& violations, std::string_view what, const std::string& file_path)
	{

		const std::string message = violations
			| std::views::transform([](const MarmotIRViolation& violation) { return violation.ToString(); })
			| std::views::join_with('\n')
			| std::ranges::to<std::string>();
		const MarmotIRPrinter printer(module);
		const std::string functions = module.m_functions
			| std::views::filter([&violations](const MarmotIRFunction& function)
			{
				return std::ranges::any_of(violations, [&function](const MarmotIRViolation& violation) { return violation.m_function == function.m_name; });
			})
			| std::views::transform([&printer](const MarmotIRFunction& function) { return printer.PrintFunction(function); })
			| std::views::join_with('\n')
			| std::ranges::to<std::string>();
		return CompilerError::WithFile(CompilerStage::Lowering, std::format("{} produced invalid MarmotIR:\n{}\n\n{}", what, message, functions), file_path, CompilerErrorCode::CompilerInternalError);
	}

	using ExportsReady = CompilationExecution::ExportsReady;
	using ExportPublisher = std::function<void(std::shared_ptr<const ModuleExportMetadata>)>;

	static MarmotResult::CompilerReport InternalError(const std::string& file_path, std::string_view where, std::string_view detail)
	{
		return MarmotResult::CompilerReport(CompilerError::WithFile(CompilerStage::Compiler, std::format("Internal compiler error {}: {}", where, detail), file_path, CompilerErrorCode::CompilerInternalError));
	}

	class ModuleCompiler
	{
	public:
		ModuleCompiler(const CompilationInputs& inputs, CompilationTimings& timings, CompilationMode mode)
			: m_options(inputs, timings, mode)
		{
		}

		MarmotResult::CompiledModuleReportResult Compile(ModuleCompilationInput input, const ExportPublisher& publish) const
		{
			const std::string& file_path = input.m_source.m_file_name;
			std::vector<MarmotDiagnostics::SourceFile> diagnostic_sources;
			for (const ModuleSourceFile& source : input.m_source.m_sources)
			{
				diagnostic_sources.push_back({ source.m_file_name, source.m_source_lines });
			}
			const MarmotDiagnostics::SourceFileScope source_scope(diagnostic_sources);
			MarmotResult::CompilerWarnings warnings;
			// Only reporting and timing span phases; each phase owns its result.
			const auto run_stage = [&]<typename Fn>(std::string_view name, CompilationTimings::Phase phase, Fn&& run)
				-> MarmotResult::ReportResult<typename std::invoke_result_t<Fn>::ValueType>
			{
				CompilationTimings::Timer timer(m_options.m_timings, phase);
				try
				{
					return run().TransformError([&warnings](auto diagnostics)
					{
						return MarmotResult::CompilerReport(std::move(warnings), MarmotResult::CompilerDiagnostics(std::move(diagnostics)));
					});
				}
				// Worker exceptions must become diagnostics while their phase is known.
				catch (const std::exception& e)
				{
					return MarmotCompiler::Failure(InternalError(file_path, std::format("in the {} stage", name), e.what()));
				}
				catch (...)
				{
					return MarmotCompiler::Failure(InternalError(file_path, std::format("in the {} stage", name), "unknown exception"));
				}
			};

			MarmotResult::ReportResult<ModuleImports> imports = run_stage("import context", CompilationTimings::Phase::Imports, [&]()
			{
				return BuildImportContext(input);
			});
			if (!imports.HasValue())
			{
				return MarmotCompiler::Failure(std::move(imports.Error()));
			}

			MarmotResult::ReportResult<ParsedModule> parsed = run_stage
			(
				"parser",
				CompilationTimings::Phase::Parsing,
				[&]()
				{
					return ParseModule(input, *imports)
						.Transform
						(
							[&warnings](ParsedModule module)
							{
								warnings.Append(std::move(module.m_warnings));
								return module;
							}
						);
				}
			);
			if (!parsed.HasValue())
			{
				return MarmotCompiler::Failure(std::move(parsed.Error()));
			}
			const std::string& init_path = parsed->m_initialization_file;
			const ModuleSourceFile& initialization = init_path.empty() ? input.m_source.m_sources.front()
				: *std::ranges::find(input.m_source.m_sources, init_path, &ModuleSourceFile::m_file_name);
			input.m_source.m_file_name = initialization.m_file_name;
			const std::vector<std::string>& source_lines = initialization.m_source_lines;
			MarmotResult::ReportResult<TypeCheckedModule> checked = run_stage("type checker", CompilationTimings::Phase::TypeChecking, [&]()
			{
				return TypeCheckModule(std::move(parsed).Value(), file_path, source_lines, *imports);
			});
			if (!checked.HasValue())
			{
				return MarmotCompiler::Failure(std::move(checked.Error()));
			}

			MarmotResult::ReportResult<void> analyzed = run_stage
			(
				"static analyzer",
				CompilationTimings::Phase::StaticAnalysis,
				[&]() -> MarmotResult::Result<void>
				{
					warnings.Append(StaticAnalyzerManager().Analyze(checked->m_ast, file_path, source_lines));
					return {};
				}
			);
			if (!analyzed.HasValue())
			{
				return MarmotCompiler::Failure(std::move(analyzed.Error()));
			}

			MarmotCompiler::Optional<ModuleDefinitions> definitions;
			if (!m_options.m_emit_bytecode)
			{
				DocumentationLines documentation;
				for (ModuleSourceFile& source : input.m_source.m_sources)
				{
					documentation.emplace(source.m_file_name, std::move(source.m_tokens).TakeDocCommentLines());
				}
				definitions = ModuleDefinitions::Collect(checked->m_ast, checked->m_exports.ModuleName(), checked->m_generic_parameter_names, documentation);
			}

			std::string ast_text;
			MarmotResult::ReportResult<LoweredModule> lowered = run_stage
			(
				"lowering",
				CompilationTimings::Phase::Lowering,
				[&]()
				{
					const ModuleExports& exports = checked->m_exports;
					const LoweringImports lowering_imports{ imports->Generics(), imports->Typeclasses() };
					if (m_options.m_emit_ast)
					{
						ast_text = AbstractSyntaxTreePrinter(exports.ModuleName(), checked->m_ast).Print();
					}
					std::ranges::stable_partition(checked->m_ast, [](const auto& statement) { return !statement->RunsDuringModuleInitialization(); });
					return Lowering(checked->m_ast, file_path, source_lines, exports.ModuleName(), exports.Names(), lowering_imports).Lower();
				}
			);
			if (!lowered.HasValue())
			{
				return MarmotCompiler::Failure(std::move(lowered.Error()));
			}

			MarmotResult::ReportResult<PublishedModuleExports> published = run_stage("module exports", CompilationTimings::Phase::Exports, [&]()
			{
				return std::move(checked->m_exports).Publish(*lowered, *imports, input.m_source.m_sources);
			});
			if (!published.HasValue())
			{
				return MarmotCompiler::Failure(std::move(published.Error()));
			}
			// Publishing exports here lets importers start while this module runs its backend.
			publish(published->m_export_metadata);
			if (!m_options.m_emit_bytecode)
			{
				definitions->m_reexports = std::move(published->m_reexports);
				return CompiledModule(std::move(published->m_export_metadata))
					.WithDefinitions(std::move(*definitions))
					.WithWarnings(std::move(warnings).TakeAll());
			}

#if MARMOT_ENABLE_OPTIMIZER_STATS
			std::string optimizer_log;
#endif
			MarmotResult::ReportResult<std::string> marmot_ir = run_stage
			(
				"optimization",
				CompilationTimings::Phase::Optimization,
				[&]() -> MarmotResult::Result<std::string>
				{
					MarmotIROptimizer optimizer;
					MarmotCompiler::Expected<void, MarmotIROptimizationFailure> optimized = optimizer.Optimize(lowered->m_module);
					if (!optimized.HasValue())
					{
						return MarmotCompiler::Failure(InvalidMarmotIR(lowered->m_module, optimized.Error().m_violations, optimized.Error().m_producer, file_path));
					}
	#if MARMOT_ENABLE_OPTIMIZER_STATS
					optimizer_log = optimizer.Log();
	#endif
					return m_options.m_emit_marmot_ir ? MarmotIRPrinter(lowered->m_module).Print() : std::string();
				}
			);
			if (!marmot_ir.HasValue())
			{
				return MarmotCompiler::Failure(std::move(marmot_ir.Error()));
			}

			MarmotResult::ReportResult<BytecodeModule> bytecode = run_stage
			(
				"bytecode backend",
				CompilationTimings::Phase::Backend,
				[&]()
				{
					LoweredModule module = std::move(lowered).Value();
					return BytecodeBackend(module, file_path, source_lines).Emit().Transform
					(
						[&published, &input](BytecodeModule emitted)
						{
							for (ModuleSourceFile& source : input.m_source.m_sources)
							{
								emitted.m_source_files.try_emplace(source.m_file_name, std::move(source.m_source_lines));
							}
							emitted.m_reexports = std::move(published->m_reexports);
							return emitted;
						}
					);
				}
			);
			if (!bytecode.HasValue())
			{
				return MarmotCompiler::Failure(std::move(bytecode.Error()));
			}

			CompilationTimings::Timer finalization(m_options.m_timings, CompilationTimings::Phase::Finalization);
			CompiledModule compiled = CompiledModule(std::move(published->m_export_metadata))
				.WithWarnings(std::move(warnings).TakeAll())
				.WithBytecode(std::move(bytecode).Value())
				.WithMarmotIR(std::move(marmot_ir).Value())
				.WithAst(std::move(ast_text));
#if MARMOT_ENABLE_OPTIMIZER_STATS
			if (CompilerDiagnostics::StatisticsEnabled())
			{
				std::lock_guard<std::mutex> lock(m_print_mutex);
				std::print(stderr, "MarmotIR optimizer: {}\n{}", std::filesystem::path(file_path).filename().string(), optimizer_log);
			}
#endif
			return compiled;
		}

	private:
		ModuleCompilationOptions m_options;
#if MARMOT_ENABLE_OPTIMIZER_STATS
		mutable std::mutex m_print_mutex;
#endif
	};

	// A module that failed keeps its warnings at its own position in the schedule.
	static MarmotResult::CompilerReport CollectFailureReport(const CompilationSchedule& schedule, CompilationExecution::Results& results)
	{
		MarmotResult::CompilerReport report;
		for (const std::string& file_path : schedule.m_tiers | std::views::join)
		{
			const auto result = results.find(file_path);
			if (result == results.end())
			{
				// A dependency failed before publishing its exports.
				continue;
			}
			if (result->second.HasValue())
			{
				report.m_warnings.Append(result->second->Warnings());
			}
			else
			{
				report.Append(std::move(result->second).Error());
			}
		}
		return report;
	}

	static MarmotResult::CompiledModuleReportResult CompileGraphModule(BuildGraph& build_graph, ModuleExportMetadataRegistry& export_registry, const ModuleCompiler& compiler, const std::string& file_path, const ExportsReady& exports_ready)
	{
		// Include input preparation in the same exception handling on the caller
		// and on workers, where an escaping exception would terminate the process.
		try
		{
			BuildGraph::BuildNode& node = build_graph.m_nodes.at(file_path);
			const ModuleName name = node.m_name;
			std::vector<std::shared_ptr<const ModuleExportMetadata>> dependencies = export_registry.Snapshot(node.m_dependencies);
			ModuleCompilationInput input(std::move(node), std::move(build_graph.m_module_declarations.at(file_path)), std::move(dependencies));
			return compiler.Compile(std::move(input), [&export_registry, &name, &file_path, &exports_ready](std::shared_ptr<const ModuleExportMetadata> metadata)
			{
				export_registry.Publish(name, std::move(metadata));
				exports_ready(file_path);
			});
		}
		catch (const std::exception& e)
		{
			return MarmotCompiler::Failure(InternalError(file_path, "while compiling the module", e.what()));
		}
		catch (...)
		{
			return MarmotCompiler::Failure(InternalError(file_path, "while compiling the module", "unknown exception"));
		}
	}

	// Keep compiling eligible modules after failures so worker timing cannot
	// change which diagnostics are collected.
	static CompilationExecution::Results CompileModules(BuildGraph& build_graph, CompilationSchedule& schedule, const CompilationInputs& inputs, CompilationTimings& timings, CompilationMode mode)
	{
		CompilationTimings::Timer timer(timings, CompilationTimings::Phase::Modules);
#ifndef __EMSCRIPTEN__
		const size_t worker_count = std::min(schedule.m_all_modules.size(), inputs.Jobs().ValueOr(std::max(1u, std::thread::hardware_concurrency())));
#else
		const size_t worker_count = 1u;
#endif
		timings.SetWorkerCount(worker_count);
		ModuleExportMetadataRegistry export_registry(schedule.m_all_modules.size());
		ModuleCompiler compiler(inputs, timings, mode);
		return CompilationExecution::Run(schedule, worker_count, [&build_graph, &export_registry, &compiler, &timings](const ScheduledModule& module, const ExportsReady& exports_ready)
		{
			CompilationTimings::ModuleTimer timer(timings);
			return CompileGraphModule(build_graph, export_registry, compiler, module.m_file_path, exports_ready);
		});
	}

	static EditorSymbols CollectEditorSymbols(const CompilationSchedule& schedule, CompilationExecution::Results& results, const std::string& entry)
	{
		GlobalDeclarations globals;
		ModuleDefinitions entry_definitions;
		for (const std::string& file : schedule.m_tiers | std::views::join)
		{
			CompiledModule& module = results.at(file).Value();
			ModuleDefinitions definitions = std::move(module).TakeDefinitions();
			globals.merge(definitions.m_globals);
			for (const auto& [name, origin] : definitions.m_reexports)
			{
				const auto declaration = globals.find(origin + NameSeparator.data() + name);
				if (declaration != globals.end())
				{
					globals.emplace(module.ModuleName() + NameSeparator.data() + name, declaration->second);
				}
			}
			if (file == entry)
			{
				entry_definitions = std::move(definitions);
			}
		}

		std::vector<DefinitionLink> links = std::move(entry_definitions.m_local_links);
		for (auto& [name, reference] : entry_definitions.m_global_references)
		{
			const auto declaration = globals.find(name);
			if (declaration != globals.end())
			{
				links.push_back({ std::move(reference), declaration->second });
			}
		}
		return { std::move(links), std::move(entry_definitions.m_types) };
	}

	static BuildGraphArtifacts CollectArtifacts(const CompilationSchedule& schedule, CompilationExecution::Results& results, const std::string* analysis_entry)
	{
		BuildGraphArtifacts artifacts;
		artifacts.m_bytecode_modules.reserve(schedule.m_all_modules.size());
		for (const std::string& file_path : schedule.m_tiers | std::views::join)
		{
			CompiledModule& compiled_module = results.at(file_path).Value();
			artifacts.m_warnings.Append(compiled_module.Warnings());
			if (!compiled_module.MarmotIR().empty())
			{
				artifacts.m_marmot_ir.push_back(compiled_module.MarmotIR());
			}
			if (!compiled_module.Ast().empty())
			{
				artifacts.m_ast.push_back(compiled_module.Ast());
			}
			if (analysis_entry == nullptr)
			{
				artifacts.m_bytecode_modules.emplace_back(std::move(compiled_module).TakeBytecode());
			}
		}
		if (analysis_entry != nullptr)
		{
			artifacts.m_symbols = CollectEditorSymbols(schedule, results, *analysis_entry);
		}

		return artifacts;
	}

	static MarmotResult::ReportResult<BuildGraphArtifacts> CompileBuildGraph(BuildGraph&& build_graph, const CompilationInputs& inputs, CompilationTimings& timings, const std::string* analysis_entry = nullptr)
	{
		CompilationSchedule schedule = [&]()
		{
			CompilationTimings::Timer timer(timings, CompilationTimings::Phase::Schedule);
			return CompilationSchedule(build_graph);
		}();
		const CompilationMode mode = analysis_entry == nullptr ? CompilationMode::Build : CompilationMode::Analysis;
		CompilationExecution::Results results = CompileModules(build_graph, schedule, inputs, timings, mode);
		const bool failed = std::ranges::any_of(results | std::views::values, [](const MarmotResult::CompiledModuleReportResult& result) { return !result; });
		if (failed)
		{
			return MarmotCompiler::Failure(CollectFailureReport(schedule, results));
		}

		return CollectArtifacts(schedule, results, analysis_entry);
	}

	static MarmotResult::ReportResult<BuildGraph> Discover(std::string source, const std::string& file_name, const std::vector<std::string>& source_lines, const CompilationInputs& inputs, CompilationTimings& timings, bool directory)
	{
		if (directory)
		{
			CompilationTimings::Timer timer(timings, CompilationTimings::Phase::Discovery);
			return ModuleManager::GenerateBuildGraph(std::filesystem::path(file_name), inputs)
				.TransformError([](CompilerError error) { return MarmotResult::CompilerReport(std::move(error)); });
		}
		MarmotResult::LexerResult tokens = [&]()
		{
			CompilationTimings::Timer timer(timings, CompilationTimings::Phase::Lexing);
			return Lexer(std::move(source), file_name).Lex();
		}();
		if (!tokens)
		{
			return MarmotCompiler::Failure(MarmotResult::CompilerReport(std::move(tokens.Error())));
		}

		CompilationTimings::Timer timer(timings, CompilationTimings::Phase::Discovery);
		return ModuleManager::GenerateBuildGraph(std::move(tokens).Value(), file_name, source_lines, inputs)
			.TransformError([](CompilerError error) { return MarmotResult::CompilerReport(std::move(error)); });
	}

}

Compiler::Compiler(std::string&& source_code, std::string&& file_name, CompilationInputs inputs)
	: m_source_code(std::move(source_code)),
	m_file_name(std::move(file_name)),
	m_inputs(std::move(inputs))
{
	MarmotSource::RemoveByteOrderMark(m_source_code);
	std::istringstream stream(m_source_code);
	std::string line;
	while (std::getline(stream, line))
	{
		m_source_lines.push_back(line);
	}

#ifndef __EMSCRIPTEN__
	m_file_name = std::filesystem::weakly_canonical(m_file_name).string();
#else
	if (!m_file_name.empty() && m_file_name[0u] != '/')
	{
		m_file_name = "/" + m_file_name;
	}
#endif
}

Compiler::Compiler(const std::filesystem::path& directory, CompilationInputs inputs)
	: Compiler({}, directory.string(), std::move(inputs))
{
	m_entry_is_directory = true;
}

MarmotResult::CompiledProgramReportResult Compiler::CompileWithReport()
{
	CompilationTimings timings(m_inputs.EmitsTimings());
	MarmotResult::CompiledProgramReportResult result = CompileWithTimings(timings);
	timings.Print();
	return result;
}

MarmotResult::CompiledProgramReportResult Compiler::CompileWithTimings(CompilationTimings& timings)
{
	CompilationTimings::Timer total(timings, CompilationTimings::Phase::Total);
	MarmotResult::ReportResult<BuildGraph> build_graph_result = Discover(std::move(m_source_code), m_file_name, m_source_lines, m_inputs, timings, m_entry_is_directory);
	if (!build_graph_result.HasValue())
	{
		return MarmotCompiler::Failure(std::move(build_graph_result.Error()));
	}

	BuildGraph build_graph = std::move(build_graph_result.Value());
	const std::string entry_module_name = build_graph.m_nodes.at(build_graph.m_entry).m_name.Spelling();
	std::unordered_map<std::string, size_t> initialization_indices;
	for (const ModuleName& name : build_graph.GetInitializationOrder())
	{
		initialization_indices.emplace(name.Spelling(), initialization_indices.size());
	}

	std::vector<std::string> source_files = build_graph.m_nodes | std::views::values
		| std::views::transform(&BuildGraph::BuildNode::m_sources) | std::views::join
		| std::views::transform(&ModuleSourceFile::m_file_name) | std::ranges::to<std::vector>();
	std::ranges::sort(source_files);

	MarmotResult::ReportResult<BuildGraphArtifacts> compiled = CompileBuildGraph(std::move(build_graph), m_inputs, timings);
	if (!compiled)
	{
		return MarmotCompiler::Failure(std::move(compiled).Error());
	}

	MarmotResult::BytecodeLinkerResult linked = [&]()
	{
		CompilationTimings::Timer timer(timings, CompilationTimings::Phase::Linking);
		std::ranges::sort(compiled->m_bytecode_modules, {}, [&](const BytecodeModule& module)
		{
			return initialization_indices.at(module.m_module_name);
		});
		return BytecodeLinker(std::move(compiled->m_bytecode_modules), entry_module_name).Link();
	}();
	if (!linked)
	{
		return MarmotCompiler::Failure
		(
			MarmotResult::CompilerReport(std::move(compiled->m_warnings), MarmotResult::CompilerDiagnostics(std::move(linked).Error()))
		);
	}

	MarmotExecutable& executable = linked.Value();
	const auto& policies = m_inputs.NativeLibraryPolicies();
	if (!policies.empty())
	{
		std::vector<NativeLibraryImport> libraries = executable.GetNativeLibraries();
		for (NativeLibraryImport& library : libraries)
		{
			const auto policy = policies.find(library.m_name);
			if (policy != policies.end())
			{
				library.m_policy = policy->second;
			}
		}
		executable.AttachNativeLibraries(std::move(libraries));
	}

	MarmotResult::CompiledProgram program(std::move(executable), MarmotResult::CompilerReport(std::move(compiled->m_warnings)), std::move(source_files));
	program.m_marmot_ir = std::move(compiled->m_marmot_ir);
	program.m_ast = std::move(compiled->m_ast);
	return program;
}

EditorAnalysis Compiler::Analyze()
{
	CompilationTimings timings(false);
	MarmotResult::ReportResult<BuildGraphArtifacts> result =
		Discover(std::move(m_source_code), m_file_name, m_source_lines, m_inputs, timings, m_entry_is_directory)
			.AndThen([&](BuildGraph&& graph)
			{
				return CompileBuildGraph(std::move(graph), m_inputs, timings, &graph.m_entry);
			});
	if (!result)
	{
		return { std::move(result.Error()), {} };
	}
	return { MarmotResult::CompilerReport(std::move(result->m_warnings)), std::move(result->m_symbols) };
}

MarmotResult::ExecutableDiagnosticsResult Compiler::Compile()
{
	MarmotResult::CompiledProgramReportResult compile_result = CompileWithReport();
	if (!compile_result.HasValue())
	{
		// Legacy callers still expect an executable-or-errors shape; preserve the
		// new report upstream and narrow only at this adapter boundary.
		return MarmotCompiler::Failure(std::move(compile_result.Error().m_errors));
	}

	return std::move(compile_result.Value()).TakeExecutable();
}

