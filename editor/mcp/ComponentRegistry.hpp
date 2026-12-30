#pragma once
#include "Protocol.hpp"
#include <Game.hpp>
#include <Reflection.hpp>

namespace fr::mcp {

// Registers all built-in FarReach ECS components and subsystems into
// ReflectionRegistry once. Safe to call multiple times (idempotent).
void registerBuiltinMetadata();

// Single-source Environment + Lighting metadata helpers used by MCP & tools.
const std::vector<FieldDesc> &environmentFields();
ReflectMap projectEnvToReflect(const Project &doc);
bool applyReflectToProjectEnv(Project &doc, const ReflectMap &props,
                              ReflectError &err);

// Resolve Environment presets / fields into a Json object.
Json serializeEnvironment(const Project &doc);

} // namespace fr::mcp
