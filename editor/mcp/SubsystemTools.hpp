#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

Json handleSystemList(McpHost &host, const Json &req);
Json handleSystemGet(McpHost &host, const Json &req);
Json handleSystemSet(McpHost &host, const Json &req);
Json handleSystemInvoke(McpHost &host, const Json &req);

} // namespace fr::mcp
