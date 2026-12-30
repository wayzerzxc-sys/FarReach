#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

Json handleScriptList(McpHost &host, const Json &req);
Json handleScriptCreate(McpHost &host, const Json &req);
Json handleScriptRead(McpHost &host, const Json &req);
Json handleScriptWrite(McpHost &host, const Json &req);
Json handleScriptPatch(McpHost &host, const Json &req);
Json handleScriptAttach(McpHost &host, const Json &req);
Json handleScriptDetach(McpHost &host, const Json &req);
Json handleScriptValidate(McpHost &host, const Json &req);
Json handleScriptReload(McpHost &host, const Json &req);
Json handleScriptErrors(McpHost &host, const Json &req);
Json handleScriptApi(McpHost &host, const Json &req);

} // namespace fr::mcp
