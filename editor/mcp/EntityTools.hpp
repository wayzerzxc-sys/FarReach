#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

// Entity identification supporting GUID, runtime handle ("session:id:gen"), or legacy zero-based index.
struct ResolvedEntity {
  int editIndex = -1;
  entt::entity runtime = entt::null;
  std::string guid;
};

ResolvedEntity resolveEntity(McpHost &host, const Json &ref);
std::string makeRuntimeHandle(const Game &game, entt::entity e);
Json describeEntity(McpHost &host, const ResolvedEntity &re,
                    bool detailed = false, const Json &fields = Json());

Json handleEntityCreate(McpHost &host, const Json &req);
Json handleEntityGet(McpHost &host, const Json &req);
Json handleEntityUpdate(McpHost &host, const Json &req);
Json handleEntityDelete(McpHost &host, const Json &req);
Json handleEntityDuplicate(McpHost &host, const Json &req);
Json handleEntityFind(McpHost &host, const Json &req);
Json handleEntityQuery(McpHost &host, const Json &req);
Json handleSpatialQuery(McpHost &host, const Json &req);
Json handleSelection(McpHost &host, const Json &req);

// Universal component tools driven purely by ReflectionRegistry!
Json handleComponentsList(McpHost &host, const Json &req);
Json handleComponentAdd(McpHost &host, const Json &req);
Json handleComponentGet(McpHost &host, const Json &req);
Json handleComponentSet(McpHost &host, const Json &req);
Json handleComponentRemove(McpHost &host, const Json &req);
Json handleComponentReset(McpHost &host, const Json &req);
Json handleComponentCopy(McpHost &host, const Json &req);
Json handleComponentInvoke(McpHost &host, const Json &req);

// Legacy v1 object_edit compatibility helper.
Json handleLegacyObjectEdit(McpHost &host, const Json &req);

} // namespace fr::mcp
