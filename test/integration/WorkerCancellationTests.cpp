#include <catch2/catch_test_macros.hpp>

#include "support/CompileHelpers.h"
#include "support/TempDir.h"
#include "Support/Expected.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>

namespace
{
	constexpr std::string_view JoinImports()
	{
		return R"(import { System, IO, Concurrency, Result }
use Result.{Result}
use Concurrency.{WorkerError})";
	}

	// Prints "join: cancelled", "join: failed: <message>" or "join: ok <value>".
	constexpr const char* DESCRIBE_JOIN = R"(def Describe = fn(result: Result<Int, WorkerError>) -> Text =>
    match result with
    case Result::Ok(value) => "ok " ++ (value as Text)
    case Result::Err(error) =>
        match error with
        case WorkerError::Cancelled() => "cancelled"
        case WorkerError::Failed(message) => "failed: " ++ message;
IO::PrintLine("join: " ++ Describe(r));
)";

	const MarmotTest::ExecutedSnippet& RequireExecutedSnippet(const MarmotCompiler::Expected<MarmotTest::ExecutedSnippet, CompilerError>& run_result)
	{
		if (!run_result.HasValue())
		{
			FAIL(std::string(run_result.Error().Rendered()));
		}

		return run_result.Value();
	}
}

TEST_CASE("Joining a cancelled spinning worker yields a cancellation error value", "[runtime][worker][cancel]")
{
	const MarmotTest::TempDir temp_dir("marmot-worker-cancel");
	const std::filesystem::path source_file_path = temp_dir.Path() / "WorkerCancelJoin.mmt";

	const std::string source_code = std::format
	(
		R"(module WorkerCancelJoin
{}
def SpinFrom = fn(i: Int) -> Int => SpinFrom(i + 1);
def Spin = fn(dummy: Int) -> Int => SpinFrom(0);
def w = Concurrency::Spawn(0, Spin);
System::Sleep(50);
def cancelled = Concurrency::Cancel(w);
def r = Concurrency::Join(w);
{}IO::PrintLine("joiner continued");
)",
		JoinImports(),
		DESCRIBE_JOIN
	);

	const MarmotCompiler::Expected<MarmotTest::ExecutedSnippet, CompilerError> run_result =
		MarmotTest::ExecuteSnippet(source_code, source_file_path.string());
	const MarmotTest::ExecutedSnippet& executed = RequireExecutedSnippet(run_result);

	CAPTURE(executed.m_output.m_stdout);
	REQUIRE(executed.m_exit_code == EXIT_SUCCESS);
	REQUIRE(executed.m_output.m_stdout.find("join: cancelled") != std::string::npos);
	REQUIRE(executed.m_output.m_stdout.find("joiner continued") != std::string::npos);
}

TEST_CASE("Joining a cancelled tail-recursive worker yields a cancellation error value", "[runtime][worker][cancel]")
{
	const MarmotTest::TempDir temp_dir("marmot-worker-cancel-tail");
	const std::filesystem::path source_file_path = temp_dir.Path() / "WorkerCancelTailJoin.mmt";

	const std::string source_code = std::format
	(
		R"(module WorkerCancelTailJoin
{}
def SpinTail = fn(i: Int) -> Int => SpinTail(i + 1);
def w = Concurrency::Spawn(0, SpinTail);
System::Sleep(50);
def cancelled = Concurrency::Cancel(w);
def r = Concurrency::Join(w);
{})",
		JoinImports(),
		DESCRIBE_JOIN
	);

	const MarmotCompiler::Expected<MarmotTest::ExecutedSnippet, CompilerError> run_result =
		MarmotTest::ExecuteSnippet(source_code, source_file_path.string());
	const MarmotTest::ExecutedSnippet& executed = RequireExecutedSnippet(run_result);

	CAPTURE(executed.m_output.m_stdout);
	REQUIRE(executed.m_exit_code == EXIT_SUCCESS);
	REQUIRE(executed.m_output.m_stdout.find("join: cancelled") != std::string::npos);
}

TEST_CASE("Joining a cancelled worker reports cancellation, not a generic failure", "[runtime][worker][cancel]")
{
	const MarmotTest::TempDir temp_dir("marmot-worker-cancel-code");
	const std::filesystem::path source_file_path = temp_dir.Path() / "WorkerCancelCode.mmt";

	// The worker's WorkerCancelled code must map to WorkerError::Cancelled, not be
	// flattened into Failed with some internal message.
	const std::string source_code = std::format
	(
		R"(module WorkerCancelCode
{}
def SpinFrom = fn(i: Int) -> Int => SpinFrom(i + 1);
def Spin = fn(_dummy: Int) -> Int => SpinFrom(0);
def w = Concurrency::Spawn(0, Spin);
System::Sleep(50);
def cancelled = Concurrency::Cancel(w);
def r = Concurrency::Join(w);
{})",
		JoinImports(),
		DESCRIBE_JOIN
	);

	const MarmotCompiler::Expected<MarmotTest::ExecutedSnippet, CompilerError> run_result =
		MarmotTest::ExecuteSnippet(source_code, source_file_path.string());
	const MarmotTest::ExecutedSnippet& executed = RequireExecutedSnippet(run_result);

	CAPTURE(executed.m_output.m_stdout);
	REQUIRE(executed.m_exit_code == EXIT_SUCCESS);
	REQUIRE(executed.m_output.m_stdout.find("join: cancelled") != std::string::npos);
	REQUIRE(executed.m_output.m_stdout.find("failed") == std::string::npos);
	REQUIRE(executed.m_output.m_stdout.find("InternalTypeError") == std::string::npos);
}

TEST_CASE("Cancelling a worker blocked in a sleep wakes it promptly", "[runtime][worker][cancel]")
{
	const MarmotTest::TempDir temp_dir("marmot-worker-cancel-sleep");
	const std::filesystem::path source_file_path = temp_dir.Path() / "WorkerCancelSleep.mmt";

	const std::string source_code = std::format
	(
		R"(module WorkerCancelSleep
{}
def SleepLong = fn(_dummy: Int) -> Int => {{
    System::Sleep(30000);
    0
}};
def w = Concurrency::Spawn(0, SleepLong);
System::Sleep(300);
def cancelled = Concurrency::Cancel(w);
def r = Concurrency::Join(w);
{})",
		JoinImports(),
		DESCRIBE_JOIN
	);

	const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
	const MarmotCompiler::Expected<MarmotTest::ExecutedSnippet, CompilerError> run_result =
		MarmotTest::ExecuteSnippet(source_code, source_file_path.string());
	const std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now() - start_time;
	const MarmotTest::ExecutedSnippet& executed = RequireExecutedSnippet(run_result);

	CAPTURE(executed.m_output.m_stdout);
	REQUIRE(executed.m_exit_code == EXIT_SUCCESS);
	REQUIRE(executed.m_output.m_stdout.find("join: cancelled") != std::string::npos);
	REQUIRE(std::chrono::duration_cast<std::chrono::seconds>(elapsed).count() < 10);
}
