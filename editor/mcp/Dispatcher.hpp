#pragma once
#include "McpHost.hpp"

namespace fr::mcp {

// Dispatches any MCP 2.0 or legacy MCP 1.0 JSON request through the engine's
// ReflectionRegistry and domain tools. Returns the `result` JSON payload or
// throws McpError on failure.
class Dispatcher {
public:
  Dispatcher();
  Json dispatch(McpHost &host, const Json &req) const;
  Json dispatchOp(McpHost &host, const std::string &op, const Json &req) const;

private:
  Json handleEngineInfo(McpHost &host) const;
  Json handleCapabilities(McpHost &host) const;
  Json handleSchemaList(const Json &req) const;
  Json handleSchemaGet(const Json &req) const;
  Json handleSchemaSearch(const Json &req) const;
  Json handleEvents(McpHost &host, const Json &req) const;
  Json handleLegacyState(McpHost &host) const;
};

} // namespace fr::mcp
