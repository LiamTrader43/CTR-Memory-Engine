cmake_minimum_required(VERSION 3.20)
project(CTR-Memory-Engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# The C runtime built in, so the .exe runs without the Visual C++ redistributables.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Dear ImGui (third_party/imgui, MIT), with its Win32 and OpenGL 3 backends.
set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_DIR})
target_compile_definitions(imgui PUBLIC UNICODE _UNICODE)

# The part that reads the emulator, shared by the app and the command-line check.
add_library(engine_core STATIC src/azahar.cpp src/scanner.cpp src/saves.cpp src/memsearch.cpp src/pointers.cpp)
target_include_directories(engine_core PUBLIC src)
target_compile_definitions(engine_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)

add_executable(CTR-Memory-Engine WIN32 src/main.cpp src/app.cpp src/ui.cpp)
target_link_libraries(CTR-Memory-Engine PRIVATE engine_core imgui opengl32)

# cmecheck: the same core from a console, for testing against a running Azahar.
add_executable(cmecheck tools/cmecheck.cpp)
target_link_libraries(cmecheck PRIVATE engine_core)

if(MSVC)
    target_compile_options(engine_core PRIVATE /W4 /utf-8)
    target_compile_options(CTR-Memory-Engine PRIVATE /W4 /utf-8)
    target_compile_options(cmecheck PRIVATE /W4 /utf-8)
endif()
