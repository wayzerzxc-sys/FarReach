#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

Json handleDiagnostics(McpHost &host, const Json &req);
Json handleLogsFiltered(McpHost &host, const Json &req);
Json handleDocsExport(McpHost &host, const Json &req);

} // namespace fr::mcp
