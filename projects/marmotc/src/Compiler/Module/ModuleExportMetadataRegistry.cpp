#include "ModuleExportMetadataRegistry.h"

#include <utility>

ModuleExportMetadataRegistry::ModuleExportMetadataRegistry(size_t module_count)
{
	m_metadata.reserve(module_count);
}

void ModuleExportMetadataRegistry::Publish(const ModuleName& name, std::shared_ptr<const ModuleExportMetadata> metadata)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_metadata.emplace(name, std::move(metadata));
}

std::vector<std::shared_ptr<const ModuleExportMetadata>> ModuleExportMetadataRegistry::Snapshot(std::span<const ModuleName> names) const
{
	std::vector<std::shared_ptr<const ModuleExportMetadata>> snapshot;
	snapshot.reserve(names.size());
	std::lock_guard<std::mutex> lock(m_mutex);
	for (const ModuleName& name : names)
	{
		snapshot.push_back(m_metadata.at(name));
	}
	return snapshot;
}
