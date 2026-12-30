#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

Json handleCamera(McpHost &host, const Json &req);
Json handleViewportQuery(McpHost &host, const Json &req);
Json handleDebugOverlays(McpHost &host, const Json &req);

} // namespace fr::mcp
