#include "BuildGraph.h"

#include <algorithm>
#include <map>
#include <queue>

namespace
{
	struct DependencyGraph
	{
		std::unordered_map<std::string, std::vector<std::string>> m_dependents;
		std::unordered_map<std::string, int> m_in_degrees;
	};

	DependencyGraph BuildDependencyGraph(const BuildGraph& build)
	{
		DependencyGraph graph;

		for (const auto& [file, node] : build.m_nodes)
		{
			graph.m_dependents.emplace(file, std::vector<std::string>{});
			graph.m_in_degrees.emplace(file, 0);
		}

		for (const auto& [file, node] : build.m_nodes)
		{
			for (const ModuleName& dependency : node.m_dependencies)
			{
				graph.m_dependents.at(build.m_files_by_module.at(dependency)).emplace_back(file);
				graph.m_in_degrees[file] += 1;
			}
		}

		return graph;
	}

	std::unordered_map<std::string, int> ComputeLevels(const DependencyGraph& graph)
	{
		std::unordered_map<std::string, int> levels;
		std::unordered_map<std::string, int> remaining_in_degrees = graph.m_in_degrees;
		std::queue<std::string> zero_in_degree;

		for (const auto& [file, degree] : graph.m_in_degrees)
		{
			if (degree == 0)
			{
				zero_in_degree.push(file);
				levels.emplace(file, 0);
			}
		}

		while (!zero_in_degree.empty())
		{
			const std::string current = zero_in_degree.front();
			zero_in_degree.pop();

			const std::vector<std::string>& next_nodes = graph.m_dependents.at(current);
			for (const std::string& dependent : next_nodes)
			{
				remaining_in_degrees[dependent] -= 1;

				const int proposed_level = levels[current] + 1;
				std::unordered_map<std::string, int>::iterator level_it = levels.find(dependent);
				if (level_it == levels.end() || level_it->second < proposed_level)
				{
					levels[dependent] = proposed_level;
				}

				if (remaining_in_degrees[dependent] == 0)
				{
					zero_in_degree.push(dependent);
				}
			}
		}

		return levels;
	}

	std::map<int, std::vector<std::string>> GroupByLevel(const std::unordered_map<std::string, int>& levels)
	{
		std::map<int, std::vector<std::string>> groups;

		for (const auto& [path, level] : levels)
		{
			groups[level].emplace_back(path);
		}

		for (std::pair<const int, std::vector<std::string>>& group : groups)
		{
			std::vector<std::string>& tier = group.second;
			std::sort(tier.begin(), tier.end());
		}

		return groups;
	}

	std::vector<std::vector<std::string>> BuildTierList(std::map<int, std::vector<std::string>> groups)
	{
		std::vector<std::vector<std::string>> tiers;
		tiers.reserve(groups.size());

		for (std::pair<const int, std::vector<std::string>>& group : groups)
		{
			tiers.emplace_back(std::move(group.second));
		}

		return tiers;
	}
}

BuildGraph::BuildNode::BuildNode(ModuleName name, std::string file_name)
	: m_name(std::move(name)), m_file_name(std::move(file_name))
{
}

std::vector<std::vector<std::string>> BuildGraph::GetCompilationTiers() const
{
	return BuildTierList(GroupByLevel(ComputeLevels(BuildDependencyGraph(*this))));
}

std::vector<ModuleName> BuildGraph::GetInitializationOrder() const
{
	DependencyGraph graph = BuildDependencyGraph(*this);
	std::map<ModuleName, std::string> ready;
	for (const auto& [directory, count] : graph.m_in_degrees)
	{
		if (count == 0)
		{
			ready.emplace(m_nodes.at(directory).m_name, directory);
		}
	}

	std::vector<ModuleName> order;
	order.reserve(m_nodes.size());
	while (!ready.empty())
	{
		const auto node = ready.extract(ready.begin());
		order.push_back(node.key());
		for (const std::string& dependent : graph.m_dependents.at(node.mapped()))
		{
			if (--graph.m_in_degrees.at(dependent) == 0)
			{
				ready.emplace(m_nodes.at(dependent).m_name, dependent);
			}
		}
	}
	return order;
}
