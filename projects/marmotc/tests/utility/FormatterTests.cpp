#include <catch2/catch_test_macros.hpp>

#include "Utility/Formatter/Formatter.h"
#include "Support/Expected.h"

#include <string>
#include <string_view>

namespace
{
	[[nodiscard]] std::string FormatOrFail(std::string_view source_code, std::string_view file_name)
	{
		const MarmotCompiler::Expected<std::string, CompilerError> format_result =
			MarmotFormatter::FormatSource(source_code, file_name);
		if (!format_result.HasValue())
		{
			FAIL(std::string(format_result.Error().Rendered()));
		}
		return format_result.Value();
	}

	void RequireIdempotent(std::string_view source_code, std::string_view file_name)
	{
		const std::string first_pass = FormatOrFail(source_code, file_name);
		const std::string second_pass = FormatOrFail(first_pass, file_name);
		CHECK(first_pass == second_pass);
	}
}

TEST_CASE("Formatter preserves comments while normalizing spacing", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"// heading\n"
		"def main = fn()->Int=>{\n"
		"def value=/*inline*/1; // trailing\n"
		"value\n"
		"};\n";

	const std::string formatted = FormatOrFail(source_code, "CommentedFormat.mmt");

	const std::string expected =
		"module Main\n"
		"\n"
		"// heading\n"
		"def main = fn() -> Int => {\n"
		"    def value = /*inline*/ 1;  // trailing\n"
		"    value\n"
		"};\n";

	CHECK(formatted == expected);
}

TEST_CASE("Formatter is idempotent for comment-bearing files", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"/* banner */ def main = fn()->Int=>0;\n";

	RequireIdempotent(source_code, "FormatterIdempotent.mmt");
}

TEST_CASE("Formatter round-trips NUL, carriage returns and raw bytes in text", "[formatter]")
{
	const std::string_view source = R"(def text = "\x00\u{D}\xFF";)";
	const std::string formatted = FormatOrFail(source, "Escapes.mmt");
	CHECK(formatted.contains(R"("\0\r\xFF")"));
	RequireIdempotent(source, "Escapes.mmt");
}

TEST_CASE("Formatter distinguishes dereference from multiplication", "[formatter][reference]")
{
	const std::string source_code =
		"def cell=ref(1);\n"
		"cell:=*cell*2;\n"
		"def nested=ref(ref(3));\n"
		"def value=**nested;\n"
		"def negative=-*cell;\n";

	const std::string formatted = FormatOrFail(source_code, "References.mmt");
	CHECK(formatted.find("cell := *cell * 2;") != std::string::npos);
	CHECK(formatted.find("def value = **nested;") != std::string::npos);
	CHECK(formatted.find("def negative = -*cell;") != std::string::npos);
	RequireIdempotent(source_code, "References.mmt");
}

TEST_CASE("Formatter handles an empty input", "[formatter][edge]")
{
	const std::string formatted = FormatOrFail("", "Empty.mmt");
	CHECK(formatted.empty());
	RequireIdempotent("", "Empty.mmt");
}

TEST_CASE("Formatter handles a whitespace-only input", "[formatter][edge]")
{
	const std::string formatted = FormatOrFail("\n\n\n   \t\n", "Whitespace.mmt");
	CHECK(formatted.empty());
	RequireIdempotent("\n\n\n   \t\n", "Whitespace.mmt");
}

TEST_CASE("Formatter handles a comment-only file", "[formatter][edge][comments]")
{
	const std::string source_code =
		"// first\n"
		"// second\n"
		"/* block */\n";

	const std::string formatted = FormatOrFail(source_code, "CommentsOnly.mmt");

	CHECK(formatted ==
		"// first\n"
		"// second\n"
		"/* block */\n");
	RequireIdempotent(source_code, "CommentsOnly.mmt");
}

TEST_CASE("Formatter is idempotent for deeply nested expressions", "[formatter][edge]")
{
	const std::string source_code =
		"module DeepNest\n"
		"def deep = fn() -> Int => ((((((((((1 + 2))))))))));\n";

	const std::string formatted = FormatOrFail(source_code, "DeepNest.mmt");
	CHECK(formatted.find("(((((((((1 + 2))))))))") != std::string::npos);
	RequireIdempotent(source_code, "DeepNest.mmt");
}

TEST_CASE("Formatter preserves long expression lines without wrapping", "[formatter][edge]")
{
	const std::string long_addition =
		"def total = 1111111111 + 2222222222 + 3333333333 + 4444444444 + 5555555555 + 6666666666;\n";
	const std::string source_code = std::string("module Long\n") + long_addition;

	const std::string formatted = FormatOrFail(source_code, "Long.mmt");
	CHECK(formatted.find("1111111111 + 2222222222 + 3333333333") != std::string::npos);
	RequireIdempotent(source_code, "Long.mmt");
}

TEST_CASE("Formatter normalizes record field spacing and is idempotent", "[formatter][edge]")
{
	const std::string source_code =
		"module Shapes\n"
		"type Point={x:Int,y:Int};\n";

	const std::string formatted = FormatOrFail(source_code, "Shapes.mmt");
	CHECK(formatted.find("type Point = {") != std::string::npos);
	CHECK(formatted.find("x: Int,") != std::string::npos);
	RequireIdempotent(source_code, "Shapes.mmt");
}

TEST_CASE("Formatter is idempotent for match arms", "[formatter][edge]")
{
	const std::string source_code =
		"module MatchArms\n"
		"def value = match 0 with case 0 => 0 case 1 => 1 case _ => 2;\n";

	const std::string first_pass = FormatOrFail(source_code, "MatchArms.mmt");
	CHECK(first_pass.find("case 0 => 0") != std::string::npos);
	CHECK(first_pass.find("case _ => 2") != std::string::npos);
	RequireIdempotent(source_code, "MatchArms.mmt");
}

TEST_CASE("Formatter round-trips guarded match arms", "[formatter][edge]")
{
	const std::string source_code =
		"module GuardedArms\n"
		"def value = match 0 with case n if n>10 =>1 case n if n>0 =>2 case _ => 3;\n";

	const std::string first_pass = FormatOrFail(source_code, "GuardedArms.mmt");
	CHECK(first_pass.find("case n if n > 10 => 1") != std::string::npos);
	CHECK(first_pass.find("case n if n > 0 => 2") != std::string::npos);
	CHECK(first_pass.find("case _ => 3") != std::string::npos);
	RequireIdempotent(source_code, "GuardedArms.mmt");
}

TEST_CASE("Formatter keeps a record pattern on its case's line", "[formatter][edge]")
{
	const std::string source_code =
		"module RecordArms\n"
		"type Point = { x : Int, y : Int };\n"
		"def F = fn(p : Point) -> Int => match p with case Point{x=0,..} => 0 case Point{ y = b, x = _ } if b > 0 => b case _ => 1;\n";

	const std::string first_pass = FormatOrFail(source_code, "RecordArms.mmt");
	CHECK(first_pass.find("case Point { x = 0, .. } => 0") != std::string::npos);
	CHECK(first_pass.find("case Point { y = b, x = _ } if b > 0 => b") != std::string::npos);
	RequireIdempotent(source_code, "RecordArms.mmt");
}

TEST_CASE("Formatter keeps inline comments inline between tokens", "[formatter][comments]")
{
	const std::string source_code =
		"module Inline\n"
		"def x = 1 /* keep */ + 2;\n";

	const std::string formatted = FormatOrFail(source_code, "Inline.mmt");
	CHECK(formatted.find("1 /* keep */ + 2") != std::string::npos);
	RequireIdempotent(source_code, "Inline.mmt");
}

TEST_CASE("Formatter preserves trailing line comments after writing once", "[formatter][comments]")
{
	const std::string source_code =
		"module Trail\n"
		"def x = 1; // tail\n"
		"def y = 2;\n";

	const std::string first_pass = FormatOrFail(source_code, "Trail.mmt");
	CHECK(first_pass.find("// tail") != std::string::npos);
	RequireIdempotent(source_code, "Trail.mmt");
}

TEST_CASE("Formatter normalizes string escape sequences", "[formatter][edge]")
{
	const std::string source_code =
		"module Strings\n"
		"def s = \"a\nb\tc\";\n";

	const std::string formatted = FormatOrFail(source_code, "Strings.mmt");
	CHECK(formatted.find("\"a\\nb\\tc\"") != std::string::npos);
	RequireIdempotent(source_code, "Strings.mmt");
}

TEST_CASE("Formatter round-trips newtype declarations and leading-bar sums", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"type Meters=Int;\n"
		"type Solo=|Only(Int);\n";

	const std::string formatted = FormatOrFail(source_code, "NewtypeFormat.mmt");

	const std::string expected =
		"module Main\n"
		"\n"
		"type Meters = Int;\n"
		"\n"
		"type Solo = | Only(Int);\n";

	CHECK(formatted == expected);
}

TEST_CASE("Formatter is idempotent for newtype declarations", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"type Meters = Int;\n"
		"type Solo = | Only(Int);\n";

	const std::string once = FormatOrFail(source_code, "NewtypeIdempotent.mmt");
	const std::string twice = FormatOrFail(once, "NewtypeIdempotent.mmt");

	CHECK(once == twice);
}

TEST_CASE("Formatter spaces a parenthesis after an infix operator but not after a unary one", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"def a = 10 /(5 - 5);\n"
		"def b = \"x\" ++(\"y\" ++ \"z\");\n"
		"def c = -(1 - 2) + - 3;\n"
		"def (d, e) = (1, 2);\n"
		"def f = if(a == 0) && true then 1 else 2;\n";

	const std::string formatted = FormatOrFail(source_code, "OperandParens.mmt");
	CHECK(formatted.find("def a = 10 / (5 - 5);") != std::string::npos);
	CHECK(formatted.find("def b = \"x\" ++ (\"y\" ++ \"z\");") != std::string::npos);
	CHECK(formatted.find("def c = -(1 - 2) + -3;") != std::string::npos);
	CHECK(formatted.find("def (d, e) = (1, 2);") != std::string::npos);
	CHECK(formatted.find("def f = if (a == 0) && true then 1 else 2;") != std::string::npos);
	RequireIdempotent(source_code, "OperandParens.mmt");
}

TEST_CASE("Formatter writes type arguments without spaces and comparisons with them", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"import { IO, Math . Vector }\n"
		"type Holder = { entries: Array < Map::Map < Text, Array < Int > > >, count: Int };\n"
		"def Pick = fn < T >(values: Array < T >, limit: Int) -> Bool => (#values < limit) && (limit > 0);\n";

	const std::string formatted = FormatOrFail(source_code, "TypeArguments.mmt");
	CHECK(formatted.find("import { IO, Math.Vector }\n") != std::string::npos);
	CHECK(formatted.find("    entries: Array<Map::Map<Text, Array<Int>>>,\n") != std::string::npos);
	CHECK(formatted.find("def Pick = fn<T>(values: Array<T>, limit: Int) -> Bool => (#values < limit) && (limit > 0);") != std::string::npos);
	RequireIdempotent(source_code, "TypeArguments.mmt");
}

TEST_CASE("Formatter separates declarations by one blank line and keeps the author's", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"import { A }\n"
		"def a = 1;\n"
		"// about b\n"
		"def b = 2;\n"
		"IO::PrintLine(\"one\");\n"
		"\n"
		"\n"
		"\n"
		"IO::PrintLine(\"two\");\n";

	const std::string formatted = FormatOrFail(source_code, "BlankLines.mmt");

	const std::string expected =
		"module Main\n"
		"import { A }\n"
		"\n"
		"def a = 1;\n"
		"\n"
		"// about b\n"
		"def b = 2;\n"
		"IO::PrintLine(\"one\");\n"
		"\n"
		"IO::PrintLine(\"two\");\n";

	CHECK(formatted == expected);
	RequireIdempotent(source_code, "BlankLines.mmt");
}

TEST_CASE("Formatter indents a match arm's block from its case", "[formatter]")
{
	const std::string source_code =
		"module Main\n"
		"def f = fn(x: Int) -> Int => match x with\n"
		"case 0 => {\n"
		"def y = 1;\n"
		"y\n"
		"}\n"
		"case _ => 2;\n"
		"def g = 3;\n";

	const std::string formatted = FormatOrFail(source_code, "ArmBlock.mmt");

	const std::string expected =
		"module Main\n"
		"\n"
		"def f = fn(x: Int) -> Int => match x with\n"
		"    case 0 => {\n"
		"        def y = 1;\n"
		"        y\n"
		"    }\n"
		"    case _ => 2;\n"
		"\n"
		"def g = 3;\n";

	CHECK(formatted == expected);
	RequireIdempotent(source_code, "ArmBlock.mmt");
}

TEST_CASE("Formatter gives large calls symmetrical parentheses", "[formatter][calls]")
{
	const std::string source = "def result=Apply(fn(value:Int)->Int=>{def doubled=value*2; doubled+1},2);\n";
	const std::string expected =
		"def result = Apply\n"
		"(\n"
		"    fn(value: Int) -> Int => {\n"
		"        def doubled = value * 2;\n"
		"        doubled + 1\n"
		"    },\n"
		"    2\n"
		");\n";
	CHECK(FormatOrFail(source, "LargeCall.mmt") == expected);
	RequireIdempotent(source, "LargeCall.mmt");
}

TEST_CASE("Formatter preserves statement boundaries before expressions", "[formatter]")
{
	const std::string source =
		R"(module Newlines
def Run=fn()=>{
def value=3
[1,2][0]
(value,4)
Print // Keep the call across the comment.
(
value
)
value;
}
)";
	const std::string expected =
		R"(module Newlines

def Run = fn() => {
    def value = 3
    [1, 2][0]
    (value, 4)
    Print  // Keep the call across the comment.
    (
        value
    )
    value;
}
)";
	CHECK(FormatOrFail(source, "Newlines.mmt") == expected);
	RequireIdempotent(source, "Newlines.mmt");
}

TEST_CASE("Formatter splits long argument lists but keeps short calls compact", "[formatter][calls]")
{
	const std::string source =
		"def result=Combine(first_argument_with_a_long_descriptive_name,second_argument_with_a_long_descriptive_name,third_argument_with_a_long_descriptive_name);\n"
		"def small=Apply(1,fn(value:Int)->Int=>value+1);\n"
		"def empty=Nothing();\n";
	const std::string expected =
		"def result = Combine\n"
		"(\n"
		"    first_argument_with_a_long_descriptive_name,\n"
		"    second_argument_with_a_long_descriptive_name,\n"
		"    third_argument_with_a_long_descriptive_name\n"
		");\n"
		"\n"
		"def small = Apply(1, fn(value: Int) -> Int => value + 1);\n"
		"\n"
		"def empty = Nothing();\n";
	CHECK(FormatOrFail(source, "CallSizes.mmt") == expected);
	RequireIdempotent(source, "CallSizes.mmt");
}

TEST_CASE("Formatter nests large calls and preserves argument comments and trailing commas", "[formatter][calls]")
{
	const std::string source = "def result=Outer(Inner(fn(value:Int)->Int=>{value}),/* next */2,);\n";
	const std::string expected =
		"def result = Outer\n"
		"(\n"
		"    Inner\n"
		"    (\n"
		"        fn(value: Int) -> Int => {\n"
		"            value\n"
		"        }\n"
		"    ),\n"
		"    /* next */ 2,\n"
		");\n";
	CHECK(FormatOrFail(source, "NestedCalls.mmt") == expected);
	RequireIdempotent(source, "NestedCalls.mmt");
}

TEST_CASE("Formatter keeps generic function parameter lists distinct from calls", "[formatter][calls]")
{
	const std::string source = "def Keep=fn<T>(first:Array<Pair<Int,Text>>,second:Array<Pair<Int,Text>>,third:Array<Pair<Int,Text>>)->Int=>0;\n";
	CHECK(FormatOrFail(source, "FunctionParameters.mmt") == "def Keep = fn<T>(first: Array<Pair<Int, Text>>, second: Array<Pair<Int, Text>>, third: Array<Pair<Int, Text>>) -> Int => 0;\n");
	RequireIdempotent(source, "FunctionParameters.mmt");
	const std::string tuple_type = "type Pairs={entries:Array<(Int,Text)>};\n";
	CHECK(FormatOrFail(tuple_type, "TupleArguments.mmt").find("entries: Array<(Int, Text)>") != std::string::npos);
	RequireIdempotent(tuple_type, "TupleArguments.mmt");
	const std::string long_signature = "def Keep=fn(first_argument_with_a_long_descriptive_name:Int,second_argument_with_a_long_descriptive_name:Int,third_argument_with_a_long_descriptive_name:Int)->Int=>Pick(1);\n";
	CHECK(FormatOrFail(long_signature, "SmallCallAfterLongSignature.mmt").ends_with("-> Int => Pick(1);\n"));
	RequireIdempotent(long_signature, "SmallCallAfterLongSignature.mmt");
}
