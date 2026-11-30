#include <queue>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Compiler/CompilationSchedule/CompilationSchedule.h"

namespace
{
	void AddModule(BuildGraph& graph, const std::string& name, std::vector<std::string> dependencies, size_t tokens = 1u)
	{
		const ModuleName module = ModuleName::Parse(name).Value();
		BuildGraph::BuildNode node(module, name);
		for (const std::string& dependency : dependencies)
		{
			node.m_dependencies.push_back(ModuleName::Parse(dependency).Value());
		}
		graph.m_files_by_module.emplace(module, name);
		node.m_sources.push_back(ModuleSourceFile{ name });
		for (size_t index = 0u; index < tokens; index += 1u)
		{
			node.m_sources.front().m_tokens.AddToken(Token("value", Token::Name::IDENTIFIER_LITERAL, 1, name));
		}
		graph.m_nodes.emplace(name, std::move(node));
	}

	void Enqueue(std::priority_queue<ScheduledModule>& queue, std::vector<ScheduledModule> modules)
	{
		for (ScheduledModule& module : modules)
		{
			queue.push(std::move(module));
		}
	}
}

TEST_CASE("Compilation prioritizes the longest downstream path", "[compiler][schedule]")
{
	BuildGraph graph;
	AddModule(graph, "AWide", {});
	AddModule(graph, "ZCritical", {});
	AddModule(graph, "Middle", { "ZCritical" }, 2u);
	AddModule(graph, "Main", { "AWide", "Middle" });
	CompilationSchedule schedule(graph);
	std::priority_queue<ScheduledModule> ready;
	Enqueue(ready, schedule.InitialReady());
	REQUIRE(ready.top().m_file_path == "ZCritical");
	ready.pop();

	// The importer becomes ready during its dependency's optimization and
	// takes priority over the work already queued.
	Enqueue(ready, schedule.ExportsReady("ZCritical"));
	REQUIRE(ready.top().m_file_path == "Middle");
	ready.pop();
	REQUIRE(schedule.ExportsReady("Middle").empty());
	REQUIRE(ready.top().m_file_path == "AWide");
	const std::vector<ScheduledModule> main = schedule.ExportsReady("AWide");
	REQUIRE(main.size() == 1u);
	REQUIRE(main.front().m_file_path == "Main");
}

TEST_CASE("Compilation priority accounts for source size", "[compiler][schedule]")
{
	BuildGraph graph;
	AddModule(graph, "Small", {}, 2u);
	AddModule(graph, "SmallImporter", { "Small" }, 2u);
	AddModule(graph, "Large", {}, 20u);
	AddModule(graph, "Main", { "SmallImporter", "Large" });
	CompilationSchedule schedule(graph);
	std::priority_queue<ScheduledModule> ready;
	Enqueue(ready, schedule.InitialReady());
	REQUIRE(ready.top().m_file_path == "Large");
}

TEST_CASE("Compilation releases a diamond once both dependencies publish their exports", "[compiler][schedule]")
{
	BuildGraph graph;
	AddModule(graph, "Shared", {});
	AddModule(graph, "Left", { "Shared" });
	AddModule(graph, "Right", { "Shared" });
	AddModule(graph, "Main", { "Left", "Right" });
	CompilationSchedule schedule(graph);
	std::priority_queue<ScheduledModule> ready;
	Enqueue(ready, schedule.ExportsReady("Shared"));
	REQUIRE(ready.size() == 2u);
	REQUIRE(ready.top().m_file_path == "Left");
	REQUIRE(schedule.ExportsReady("Right").empty());
	const std::vector<ScheduledModule> main = schedule.ExportsReady("Left");
	REQUIRE(main.size() == 1u);
	REQUIRE(main.front().m_file_path == "Main");
	REQUIRE(schedule.m_tiers == std::vector<std::vector<std::string>>{ { "Shared" }, { "Left", "Right" }, { "Main" } });
}
