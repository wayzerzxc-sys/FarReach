FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.9b-docking GIT_SHALLOW TRUE SOURCE_SUBDIR headers_only)
FetchContent_MakeAvailable(imgui)
add_library(EditorUI STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(EditorUI PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(EditorUI PUBLIC Vulkan::Vulkan glfw)
target_link_libraries(FarReachHost PRIVATE EditorUI comdlg32)
target_compile_definitions(FarReachHost PRIVATE NOMINMAX GLFW_INCLUDE_VULKAN)
target_include_directories(FarReachHost PRIVATE src editor "${tinygltf_SOURCE_DIR}" "${vma_SOURCE_DIR}/include")
if(MSVC)
 target_compile_options(FarReachHost PRIVATE /utf-8)
endif()
