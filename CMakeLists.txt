cmake_minimum_required(VERSION 3.24)
project(FarReach VERSION 0.6.0 LANGUAGES C CXX)
find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)
include(FetchContent)
# Prefer the source trees bundled with this workspace on first configuration.
foreach(dep IN ITEMS glfw glm entt tinygltf imgui jolt lua vma)
  string(TOUPPER "${dep}" key)
  set(local_source "${CMAKE_CURRENT_SOURCE_DIR}/../work/release/_deps/${dep}-src")
  if(EXISTS "${local_source}/.git" AND NOT DEFINED FETCHCONTENT_SOURCE_DIR_${key})
    get_filename_component(FETCHCONTENT_SOURCE_DIR_${key} "${local_source}" ABSOLUTE)
  endif()
endforeach()
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(GLFW_BUILD_DOCS OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_INSTALL OFF)
set(GLM_BUILD_LIBRARY OFF)
FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW TRUE)
FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm.git GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
FetchContent_Declare(entt GIT_REPOSITORY https://github.com/skypjack/entt.git GIT_TAG v3.15.0 GIT_SHALLOW TRUE)
FetchContent_Declare(tinygltf GIT_REPOSITORY https://github.com/syoyo/tinygltf.git GIT_TAG v2.9.5 GIT_SHALLOW TRUE SOURCE_SUBDIR headers_only)
FetchContent_Declare(vma GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git GIT_TAG v3.2.1 GIT_SHALLOW TRUE SOURCE_SUBDIR headers_only)
FetchContent_MakeAvailable(glfw glm entt tinygltf vma)
add_library(FarReach STATIC src/reflection.cpp src/animation.cpp src/bone_mapping.cpp src/root_motion.cpp src/animation_events.cpp src/sockets.cpp src/ik_two_bone.cpp src/ik_fabrik.cpp src/ik_look_at.cpp src/ik_foot_placement.cpp src/animation_system.cpp src/gltf_rig.cpp src/texture_compress.cpp src/materials.cpp src/lighting.cpp src/gltf.cpp src/morph.cpp src/device.cpp src/memory.cpp src/swapchain.cpp src/renderer.cpp src/water.cpp src/water_render.cpp src/fluid.cpp src/fluid_render.cpp src/particles.cpp src/particles_render.cpp src/jobs.cpp src/visibility.cpp src/scene.cpp)
target_compile_features(FarReach PUBLIC cxx_std_23)
target_compile_definitions(FarReach PRIVATE NOMINMAX GLFW_INCLUDE_VULKAN)
target_include_directories(FarReach PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${tinygltf_SOURCE_DIR}" "${vma_SOURCE_DIR}/include")
target_link_libraries(FarReach PUBLIC glm::glm EnTT::EnTT PRIVATE Vulkan::Vulkan glfw)
foreach(s world.vert world.frag shadow.vert shadow_mask.frag grid.vert grid.frag post.vert bloom.frag adapt.frag post.frag shafts.frag ibl.frag ao.frag decal.vert decal.frag water.vert water.frag fluid.vert fluid.frag fluid_front.frag fluid_mass.frag fluid_resolve.frag particle.vert particle.frag)
  set(out "${CMAKE_CURRENT_BINARY_DIR}/${s}.inc")
  set(shader_deps "")
  if(s STREQUAL "world.vert" OR s STREQUAL "shadow.vert")
    set(shader_deps shaders/deform.glsl)
  elseif(s STREQUAL "grid.frag")
    set(shader_deps shaders/clouds.glsl shaders/atmosphere.glsl)
  elseif(s STREQUAL "ibl.frag")
    set(shader_deps shaders/atmosphere.glsl)
  elseif(s MATCHES "^fluid.*frag$")
    set(shader_deps shaders/fluid_light.glsl shaders/fluid_hit.glsl)
  endif()
  add_custom_command(OUTPUT "${out}" COMMAND Vulkan::glslc -O -I"${CMAKE_CURRENT_SOURCE_DIR}/shaders" -mfmt=c "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${s}" -o "${out}" DEPENDS shaders/${s} shaders/env_block.glsl shaders/cutout.glsl ${shader_deps})
  target_sources(FarReach PRIVATE "${out}")
endforeach()
set(opaque_out "${CMAKE_CURRENT_BINARY_DIR}/world_opaque.frag.inc")
add_custom_command(OUTPUT "${opaque_out}"
  COMMAND Vulkan::glslc -O -DOPAQUE_ONLY -I"${CMAKE_CURRENT_SOURCE_DIR}/shaders"
          -mfmt=c "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world.frag" -o "${opaque_out}"
  DEPENDS shaders/world.frag shaders/env_block.glsl shaders/cutout.glsl)
target_sources(FarReach PRIVATE "${opaque_out}")
add_subdirectory(third_party)
add_subdirectory(game)
if(PROJECT_IS_TOP_LEVEL)
 option(FARREACH_ENABLE_MCP "Enable Editor MCP 2.0 bridge" ON)
 add_executable(FarReachHost src/main.cpp editor/editor.cpp editor/commands.cpp editor/panels.cpp editor/game_tools.cpp editor/hub.cpp editor/bridge.cpp game/hud_draw.cpp game/ui_render.cpp)
 if(WIN32)
  target_sources(FarReachHost PRIVATE resources/farreach.rc)
 endif()
 include(editor/CMakeLists.txt)
 find_package(Python3 COMPONENTS Interpreter QUIET)
 if(Python3_Interpreter_FOUND)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_SOURCE_DIR}/docs/Lua.md"
   COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/docs/generate.py"
   DEPENDS docs/generate.py game/scripts.cpp game/world_api.cpp game/water_api.cpp game/fluid_api.cpp game/particles_api.cpp game/perf_api.cpp game/system_api.cpp game/env_api.cpp game/animation_api.cpp game/story_api.cpp game/ui_lua_widgets.cpp game/ui_lua_settings.cpp game/ui_lua_game.cpp VERBATIM)
  add_custom_target(LuaReference DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/docs/Lua.md")
  add_dependencies(FarReachHost LuaReference)
 endif()
 target_link_libraries(FarReachHost PRIVATE FarReachGame)
 target_include_directories(FarReachHost PRIVATE game)
 set_target_properties(FarReachHost PROPERTIES OUTPUT_NAME FarReachEditor)
 add_executable(FarReachPlayer game/player.cpp game/hud_draw.cpp game/ui_render.cpp)
 if(WIN32)
  target_sources(FarReachPlayer PRIVATE resources/farreach.rc)
 endif()
 target_compile_definitions(FarReachPlayer PRIVATE NOMINMAX GLFW_INCLUDE_VULKAN)
 target_include_directories(FarReachPlayer PRIVATE game "${tinygltf_SOURCE_DIR}")
 target_link_libraries(FarReachPlayer PRIVATE FarReachGame EditorUI)
 set_target_properties(FarReachPlayer PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin")
 add_dependencies(FarReachHost FarReachPlayer)
 add_executable(GameTest tests/game.cpp tests/engine_features.cpp)
 target_compile_definitions(GameTest PRIVATE NOMINMAX)
 target_link_libraries(GameTest PRIVATE FarReachGame)
 add_dependencies(GameTest FarReachPlayer)
 add_test(NAME gameplay COMMAND GameTest $<TARGET_FILE:FarReachPlayer>)
 set_target_properties(FarReachHost PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin")
 enable_testing()
 add_test(NAME editor COMMAND FarReachHost --smoke)
 add_executable(RenderTest tests/render.cpp)
 target_link_libraries(RenderTest PRIVATE FarReach)
 add_test(NAME render COMMAND RenderTest)
 add_executable(RuntimeTest tests/runtime.cpp)
 target_link_libraries(RuntimeTest PRIVATE FarReach)
 add_test(NAME runtime COMMAND RuntimeTest)
 add_executable(MaterialTest tests/material.cpp)
 target_link_libraries(MaterialTest PRIVATE FarReach)
 add_test(NAME material COMMAND MaterialTest)
 add_executable(CompressTest tests/compress.cpp)
 target_link_libraries(CompressTest PRIVATE FarReach Vulkan::Vulkan)
 add_test(NAME compress COMMAND CompressTest)
 add_executable(AnimationTest tests/animation.cpp)
 target_link_libraries(AnimationTest PRIVATE FarReach)
 add_test(NAME animation COMMAND AnimationTest)
add_executable(WaterTest tests/water.cpp)
target_compile_definitions(WaterTest PRIVATE NOMINMAX)
target_link_libraries(WaterTest PRIVATE FarReachGame)
add_test(NAME water COMMAND WaterTest)
add_executable(FluidTest tests/fluid.cpp)
target_compile_definitions(FluidTest PRIVATE NOMINMAX)
target_include_directories(FluidTest PRIVATE "${tinygltf_SOURCE_DIR}")
target_link_libraries(FluidTest PRIVATE FarReachGame)
add_test(NAME fluid COMMAND FluidTest)
add_executable(ParticleTest tests/particles.cpp)
target_compile_definitions(ParticleTest PRIVATE NOMINMAX)
target_link_libraries(ParticleTest PRIVATE FarReach)
add_test(NAME particles COMMAND ParticleTest)
 if(FARREACH_ENABLE_MCP)
  add_executable(McpTest tests/mcp.cpp
    editor/mcp/Protocol.cpp
    editor/mcp/ComponentRegistry.cpp
    editor/mcp/EntityTools.cpp
    editor/mcp/ProjectTools.cpp
    editor/mcp/AssetTools.cpp
    editor/mcp/ScriptTools.cpp
    editor/mcp/SubsystemTools.cpp
    editor/mcp/RuntimeTools.cpp
    editor/mcp/ViewportTools.cpp
    editor/mcp/DiagnosticsTools.cpp
    editor/mcp/Transactions.cpp
    editor/mcp/Dispatcher.cpp
    editor/tools/UndoHistory.cpp
    editor/tools/Picking.cpp
    editor/ui/Icons.cpp)
  target_compile_definitions(McpTest PRIVATE NOMINMAX)
  target_include_directories(McpTest PRIVATE game editor "${tinygltf_SOURCE_DIR}")
  target_link_libraries(McpTest PRIVATE FarReachGame EditorUI)
  if(MSVC)
   target_compile_options(McpTest PRIVATE /utf-8 /EHsc)
  endif()
  add_test(NAME mcp COMMAND McpTest)
 endif()
endif()










