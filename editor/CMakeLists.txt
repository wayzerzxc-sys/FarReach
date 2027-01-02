FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.9b-docking GIT_SHALLOW TRUE SOURCE_SUBDIR headers_only)
FetchContent_MakeAvailable(imgui)
add_library(EditorUI STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(EditorUI PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(EditorUI PUBLIC Vulkan::Vulkan glfw)
target_sources(FarReachHost PRIVATE
  editor/ui/Theme.cpp
  editor/ui/Icons.cpp
  editor/ui/Widgets.cpp
  editor/ui/Dockspace.cpp
  editor/tools/EditorPrefs.cpp
  editor/tools/UndoHistory.cpp
  editor/tools/PickModelCache.cpp
  editor/tools/Picking.cpp
  editor/tools/Gizmos.cpp
  editor/panels/Toolbar.cpp
  editor/panels/HierarchyPanel.cpp
  editor/panels/InspectorPanel.cpp
  editor/panels/MaterialInspector.cpp
  editor/panels/WaterInspector.cpp
  editor/panels/FluidInspector.cpp
  editor/panels/ParticleInspector.cpp
  editor/panels/VehicleInspector.cpp
  editor/panels/AnimationInspector.cpp
  editor/panels/EnvironmentPanel.cpp
  editor/panels/ViewportPanel.cpp
  editor/panels/AssetBrowserPanel.cpp
  editor/panels/ConsolePanel.cpp
  editor/panels/PreferencesPanel.cpp
  editor/panels/QuickOverlays.cpp)
if(FARREACH_ENABLE_MCP)
  target_compile_definitions(FarReachHost PRIVATE FARREACH_ENABLE_MCP=1)
  target_sources(FarReachHost PRIVATE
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
    editor/mcp/Dispatcher.cpp)
endif()
target_link_libraries(FarReachHost PRIVATE EditorUI comdlg32 shell32)
target_compile_definitions(FarReachHost PRIVATE NOMINMAX GLFW_INCLUDE_VULKAN)
target_include_directories(FarReachHost PRIVATE src editor "${tinygltf_SOURCE_DIR}" "${vma_SOURCE_DIR}/include")
if(MSVC)
 target_compile_options(FarReachHost PRIVATE /utf-8)
endif()
