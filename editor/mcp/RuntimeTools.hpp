#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

Json handlePlayback(McpHost &host, const Json &req);
Json handleRuntimeInput(McpHost &host, const Json &req);
Json handleRuntimeState(McpHost &host, const Json &req);
Json handleRuntimeWait(McpHost &host, const Json &req);
Json handleRuntimeDiff(McpHost &host, const Json &req);

} // namespace fr::mcp
