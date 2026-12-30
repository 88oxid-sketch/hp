cmake_minimum_required(VERSION 3.20)
project(SeamPass C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
set(GLFW_BUILD_DOCS OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_EXAMPLES OFF)
FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw GIT_TAG 3.4)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui GIT_TAG v1.91.5)
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb GIT_TAG master)
FetchContent_Declare(pfd GIT_REPOSITORY https://github.com/samhocevar/portable-file-dialogs GIT_TAG main)
FetchContent_MakeAvailable(glfw imgui stb pfd)
find_package(OpenGL REQUIRED)
find_package(OpenMP)

add_executable(SeamPass main.cpp
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(SeamPass PRIVATE ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends
  ${stb_SOURCE_DIR} ${pfd_SOURCE_DIR})
target_link_libraries(SeamPass PRIVATE glfw OpenGL::GL)
if(OpenMP_CXX_FOUND)
  target_link_libraries(SeamPass PRIVATE OpenMP::OpenMP_CXX)
endif()
if(MSVC)
  target_compile_options(SeamPass PRIVATE /utf-8)
endif()
target_compile_definitions(SeamPass PRIVATE NOMINMAX)
