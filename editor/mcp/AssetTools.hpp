#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

Json handleAssetList(McpHost &host, const Json &req);
Json handleAssetImport(McpHost &host, const Json &req);
Json handleAssetMkdir(McpHost &host, const Json &req);
Json handleAssetMove(McpHost &host, const Json &req);
Json handleAssetSearch(McpHost &host, const Json &req);
Json handleAssetInfo(McpHost &host, const Json &req);
Json handleAssetDependencies(McpHost &host, const Json &req);
Json handleAssetUsedBy(McpHost &host, const Json &req);
Json handleAssetReimport(McpHost &host, const Json &req);
Json handleAssetCheck(McpHost &host, const Json &req);

} // namespace fr::mcp
