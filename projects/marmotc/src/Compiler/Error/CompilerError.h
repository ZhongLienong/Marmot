#pragma once

#include <array>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <memory>

#include "Support/Optional.h"

namespace MarmotDiagnostics
{
	struct SourceFile
	{
		std::string_view m_name;
		const std::vector<std::string>& m_lines;
	};

	class SourceFileScope
	{
	public:
		explicit SourceFileScope(std::span<const SourceFile> files);
		~SourceFileScope();
		SourceFileScope(const SourceFileScope&) = delete;
		SourceFileScope& operator=(const SourceFileScope&) = delete;

	private:
		std::span<const SourceFile> m_previous;
	};
}

struct Token;
class MarmotType;

enum class CompilerStage
{
	Lexer,
	Parser,
	TypeChecker,
	StaticAnalyzer,
	Lowering,
	CodeGenerator,
	Module,
	BytecodeLinker,
	Compiler,
	Unknown
};

enum class CompilerErrorCode
{
	None,
	NoMatch,
	ModuleImportResolutionFailed,
	ModuleImportFileOpenFailed,
	ModuleCircularDependency,
	ModuleMissingExportedSymbol,
	TypeUndefinedName,
	TypeUnsatisfiedConstraint,
	TypeNotCallable,
	TypeIncorrectArity,
	TypeMismatch,
	TypeNonExhaustiveMatch,
	TypeUnreachableCase,
	CodeGeneratorLimitExceeded,
	LoweringUnresolvedMethodResolution,
	LoweringAmbiguousMethodResolution,
	LoweringUnsupportedConstruct,
	LoweringUnknownForeignFunction,
	BytecodeLinkerDuplicateExportedSymbol,
	BytecodeLinkerUnresolvedImport,
	CompilerInternalError
};

enum class CompilerWarningCode
{
	None,
	NameShadowing,
	UnusedLocal,
	IntegerOverflow,
};

struct CompilerErrorLocation
{
	std::string m_file_name;
	int m_line = 0;
	MarmotCompiler::Optional<int> m_column = MarmotCompiler::None;
	MarmotCompiler::Optional<size_t> m_caret_length = MarmotCompiler::None;
	MarmotCompiler::Optional<int> m_end_line = MarmotCompiler::None;
	MarmotCompiler::Optional<int> m_end_column = MarmotCompiler::None;
	MarmotCompiler::Optional<std::string> m_source_line = MarmotCompiler::None;
};

struct CompilerRelatedInformation
{
	CompilerErrorLocation m_location;
	std::string m_message;
};

struct CompilerError
{
	CompilerStage m_stage = CompilerStage::Unknown;
	CompilerErrorCode m_code = CompilerErrorCode::None;
	std::string m_message;
	MarmotCompiler::Optional<CompilerErrorLocation> m_location = MarmotCompiler::None;
	MarmotCompiler::Optional<std::string> m_suggestion = MarmotCompiler::None;
	std::vector<CompilerRelatedInformation> m_related_information;
	std::string m_rendered;

	CompilerError() = default;
	CompilerError(std::string message);
	CompilerError(std::string_view message);
	CompilerError(const char* message);
	CompilerError(CompilerStage stage, std::string message);

	static CompilerError NoMatch();
	static CompilerError Simple(CompilerStage stage, std::string_view message, CompilerErrorCode code = CompilerErrorCode::None);
	static CompilerError WithFile(CompilerStage stage, std::string_view message, std::string_view file_name, CompilerErrorCode code = CompilerErrorCode::None);
	static CompilerError WithContext(CompilerStage stage, std::string_view message, int line, std::string_view file_name, MarmotCompiler::Optional<int> column, MarmotCompiler::Optional<size_t> caret_length, MarmotCompiler::Optional<std::string_view> suggestion, MarmotCompiler::Optional<std::string_view> source_line = MarmotCompiler::None, CompilerErrorCode code = CompilerErrorCode::None);
	static CompilerError WithToken(CompilerStage stage, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None, CompilerErrorCode code = CompilerErrorCode::None);

	bool IsNoMatch() const;
	std::string_view Rendered() const;
};

struct CompilerWarning
{
	CompilerStage m_stage = CompilerStage::Unknown;
	CompilerWarningCode m_code = CompilerWarningCode::None;
	std::string m_message;
	MarmotCompiler::Optional<CompilerErrorLocation> m_location = MarmotCompiler::None;
	MarmotCompiler::Optional<std::string> m_suggestion = MarmotCompiler::None;
	std::vector<CompilerRelatedInformation> m_related_information;
	std::string m_rendered;

	CompilerWarning() = default;
	CompilerWarning(std::string message);
	CompilerWarning(std::string_view message);
	CompilerWarning(const char* message);
	CompilerWarning(CompilerStage stage, std::string message);

	static CompilerWarning Simple(CompilerStage stage, std::string_view message, CompilerWarningCode code = CompilerWarningCode::None);
	static CompilerWarning WithContext(CompilerStage stage, std::string_view message, int line, std::string_view file_name, MarmotCompiler::Optional<int> column, MarmotCompiler::Optional<size_t> caret_length, MarmotCompiler::Optional<std::string_view> suggestion, MarmotCompiler::Optional<std::string_view> source_line = MarmotCompiler::None, CompilerWarningCode code = CompilerWarningCode::None);
	static CompilerWarning WithToken(CompilerStage stage, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None, CompilerWarningCode code = CompilerWarningCode::None);

	std::string_view Rendered() const;
};

[[nodiscard]] std::string_view CompilerStageName(CompilerStage stage);
[[nodiscard]] std::string_view CompilerErrorCodeName(CompilerErrorCode code);
[[nodiscard]] std::string_view CompilerWarningCodeName(CompilerWarningCode code);
[[nodiscard]] std::string RenderWarningGroupHeader(size_t warning_count, std::string_view file_path);
[[nodiscard]] std::string SerializeMachineReadableError(const CompilerError& error);
[[nodiscard]] std::string SerializeMachineReadableWarningPayload(const CompilerWarning& warning);
[[nodiscard]] std::string SerializeMachineReadableWarning(const CompilerWarning& warning);

namespace std
{
	template<>
	struct formatter<CompilerError> : formatter<std::string_view>
	{
		auto format(const CompilerError& error, format_context& ctx) const
		{
			return formatter<std::string_view>::format(error.Rendered(), ctx);
		}
	};

	template<>
	struct formatter<CompilerWarning> : formatter<std::string_view>
	{
		auto format(const CompilerWarning& warning, format_context& ctx) const
		{
			return formatter<std::string_view>::format(warning.Rendered(), ctx);
		}
	};
}

class MarmotError
{
private:

	static CompilerError GenerateRichError(CompilerStage stage, std::string_view message, int line, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<int> column = MarmotCompiler::None, MarmotCompiler::Optional<size_t> caret_length = MarmotCompiler::None, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None, CompilerErrorCode code = CompilerErrorCode::None);

	static CompilerError GenerateRichError(CompilerStage stage, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None, CompilerErrorCode code = CompilerErrorCode::None);

public:
	static CompilerError GenerateCodeGeneratorErrorWithContext(CompilerErrorCode code, std::string_view message, int line, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);

	static CompilerError GenerateLoweringErrorWithContext(CompilerErrorCode code, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);
	static CompilerError GenerateLoweringErrorWithContext(CompilerErrorCode code, std::string_view message, int line, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);

	static CompilerError GenerateLexerErrorWithContext(std::string_view message, int line, int column, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);

	static CompilerError GenerateModuleErrorWithContext(std::string_view message, int line, std::string_view file_name, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);
	static CompilerError GenerateModuleErrorWithContext(CompilerErrorCode code, std::string_view message, int line, std::string_view file_name, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);

	static CompilerError GenerateParserErrorWithContext(std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);
	static CompilerError GenerateParserErrorWithContext(CompilerErrorCode code, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);

	static CompilerError GenerateTypeCheckerErrorWithContext(std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);
	static CompilerError GenerateTypeCheckerErrorWithContext(CompilerErrorCode code, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, MarmotCompiler::Optional<std::string_view> suggestion = MarmotCompiler::None);

	template <typename... ExpectedTypes>
	static CompilerError GenerateTypeCheckerErrorWithContext(std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, const std::shared_ptr<MarmotType>& actual = nullptr, ExpectedTypes&&... expected)
	{
		return GenerateTypeCheckerErrorWithContext(CompilerErrorCode::None, message, token, file_name, source_lines, actual, expected...);
	}

	template <typename... ExpectedTypes>
	static CompilerError GenerateTypeCheckerErrorWithContext(CompilerErrorCode code, std::string_view message, const Token& token, std::string_view file_name, const std::vector<std::string>& source_lines, const std::shared_ptr<MarmotType>& actual = nullptr, ExpectedTypes&&... expected)
	{
		std::string full_message = std::string(message);

		if constexpr (sizeof...(expected) > 0)
		{
			const std::vector<std::string> expected_names{ expected->ToString()... };
			full_message = FormatTypeMismatch(message, expected_names, actual);
		}

		return GenerateRichError(CompilerStage::TypeChecker, full_message, token, file_name, source_lines, MarmotCompiler::None, code);
	}

	// "<message>\nExpected A or B, but got C".
	static std::string FormatTypeMismatch(std::string_view message, const std::vector<std::string>& expected_names, const std::shared_ptr<MarmotType>& actual);
};
