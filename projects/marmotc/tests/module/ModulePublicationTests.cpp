#include <catch2/catch_test_macros.hpp>

#include "Compiler/Module/ModuleExports.h"
#include "Compiler/BuildGraph/BuildGraph.h"
#include "Compiler/Lowering/Lowering.h"
#include "support/CompileHelpers.h"
#include "Support/Expected.h"

namespace
{
	using TypeRef = std::shared_ptr<MarmotType>;

	ModuleExport Export(std::string name, int line = 2, std::string origin = {})
	{
		ModuleExport exported(Token(std::move(name), Token::Name::IDENTIFIER_LITERAL, line, "Facade.mmt"));
		exported.m_origin = std::move(origin);
		return exported;
	}
}

TEST_CASE("Module imports expose only exported names", "[module][exports]")
{
	const auto symbols = ModuleExportMetadata::ExportSet{ "Shared" };
	const auto lib = std::make_shared<const ModuleExportMetadata>("Library", "Library", symbols, ModuleExportMetadata::TypeEnvironment{}, TypeclassMetadataMap{}, GenericFunctions{});
	const std::vector<std::shared_ptr<const ModuleExportMetadata>> dependencies{ lib };
	const auto imports = ModuleImports::Collect(dependencies);
	REQUIRE(imports.HasValue());
	CHECK(imports->AccessFrom("Library", "Shared") == ImportedSymbolAccess::Accessible);
	CHECK(imports->AccessFrom("Library", "Hidden") == ImportedSymbolAccess::SymbolNotExported);
	CHECK(imports->AccessFrom("Other", "Shared") == ImportedSymbolAccess::ModuleNotFound);
}

TEST_CASE("Publication keeps re-exported type and generic origins through another importer", "[module][publication]")
{
	MarmotResult::DiagnosticsResult<LoweredModule> origin = MarmotTest::LowerSnippetWithDiagnostics(R"(export { Copy }
def Copy = fn<T>(value: T) -> T => value;
)", "Origin.mmt");
	REQUIRE(origin.HasValue());
	const std::shared_ptr<const MarmotExpression> body = origin->m_generic_functions.at("Copy").m_body;
	const TypeRef point = MarmotType::MakeStructType("Point", "Origin", {}, {});
	const ModuleExportMetadata::ExportSet symbols{ "Point", "Copy" };
	const std::vector<std::shared_ptr<const ModuleExportMetadata>> dependencies
	{
		std::make_shared<const ModuleExportMetadata>("Origin", "Origin.mmt", symbols, ModuleExportMetadata::TypeEnvironment{ { "Point", point } }, TypeclassMetadataMap(), std::move(origin->m_generic_functions))
	};
	const MarmotCompiler::Expected<ModuleImports, ModuleImportConflict> imports = ModuleImports::Collect(dependencies);
	REQUIRE(imports.HasValue());
	const ModuleDeclaration declaration = ModuleDeclaration("Facade", { Export("Point", 2, "Origin"), Export("Copy", 2, "Origin"), Export("Inferred") });
	ModuleExports exports(declaration, "Facade.mmt", {}, {}, {});
	const TypeRef integer = MarmotType::MakeLiteralType<MarmotType::IntegerType>();
	exports.RecordInferredTypes({ { "Inferred", integer }, { "Hidden", integer } });
	LoweredModule lowered(MarmotIRModule("Facade"));
	MarmotResult::Result<PublishedModuleExports> published = std::move(exports).Publish(lowered, imports.Value(), {});
	REQUIRE(published.HasValue());
	CHECK(published->m_reexports == std::unordered_map<std::string, std::string>{ { "Point", "Origin" }, { "Copy", "Origin" } });
	CHECK(published->m_export_metadata->m_type_signatures.at("Point") == point);
	CHECK(published->m_export_metadata->m_type_signatures.at("Inferred") == integer);
	CHECK_FALSE(published->m_export_metadata->m_type_signatures.contains("Hidden"));
	CHECK(published->m_export_metadata->m_generic_functions.at("Copy").m_body == body);

	const std::vector<std::shared_ptr<const ModuleExportMetadata>> facade{ published->m_export_metadata };
	const MarmotCompiler::Expected<ModuleImports, ModuleImportConflict> downstream = ModuleImports::Collect(facade);
	REQUIRE(downstream.HasValue());
	CHECK(downstream->Types().at("Facade::Point") == point);
	CHECK(downstream->Types().at("Origin::Point") == point);
	CHECK(downstream->Generics().at("Facade::Copy").m_body == body);
	CHECK(downstream->Generics().at("Origin::Copy").m_body == body);
	CHECK_FALSE(downstream->Generics().contains("Copy"));
}

TEST_CASE("Publication reports the first invalid export in source order", "[module][publication]")
{
	const ModuleDeclaration declaration = ModuleDeclaration("Facade", { Export("Zulu", 3), Export("Alpha", 4) });
	ModuleExports exports(declaration, "Facade.mmt", {}, {}, {});
	LoweredModule lowered(MarmotIRModule("Facade"));
	const ModuleImports imports;
	const ModuleSourceFile source{ "Facade.mmt" };
	const MarmotResult::Result<PublishedModuleExports> published = std::move(exports).Publish(lowered, imports, { &source, 1u });
	REQUIRE_FALSE(published.HasValue());
	CHECK(published.Error().m_code == CompilerErrorCode::ModuleMissingExportedSymbol);
	REQUIRE(published.Error().m_location.HasValue());
	CHECK(published.Error().m_location->m_line == 3);
	CHECK(published.Error().m_message.find("'Zulu'") != std::string::npos);
}
