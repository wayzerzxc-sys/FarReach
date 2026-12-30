#pragma once
#include "McpHost.hpp"
#include <functional>

namespace fr::mcp {

using OpExecutor = std::function<Json(McpHost &, const std::string &op, const Json &req)>;

Json handleBatch(McpHost &host, const Json &req, const OpExecutor &exec);
Json handleTransactionBegin(McpHost &host, const Json &req);
Json handleTransactionCommit(McpHost &host, const Json &req);
Json handleTransactionRollback(McpHost &host, const Json &req);
Json handleUndo(McpHost &host, const Json &req);
Json handleRedo(McpHost &host, const Json &req);
Json handleHistory(McpHost &host, const Json &req);
Json handleCheckpointCreate(McpHost &host, const Json &req);
Json handleCheckpointRestore(McpHost &host, const Json &req);
Json handleCheckpointList(McpHost &host, const Json &req);

} // namespace fr::mcp
