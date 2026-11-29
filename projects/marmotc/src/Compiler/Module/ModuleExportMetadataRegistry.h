#pragma once

#include "Compiler/Module/ModuleName.h"

#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

struct ModuleExportMetadata;

class ModuleExportMetadataRegistry
{
public:
	explicit ModuleExportMetadataRegistry(size_t module_count);

	void Publish(const ModuleName& name, std::shared_ptr<const ModuleExportMetadata> metadata);
	std::vector<std::shared_ptr<const ModuleExportMetadata>> Snapshot(std::span<const ModuleName> names) const;

private:
	mutable std::mutex m_mutex;
	std::unordered_map<ModuleName, std::shared_ptr<const ModuleExportMetadata>, ModuleName::Hash> m_metadata;
};
