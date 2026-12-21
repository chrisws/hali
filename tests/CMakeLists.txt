# -----------------------------
# Standalone Unit Tests (Isolated Build)
# -----------------------------
# This CMakeLists.txt can be built independently without the main project
# Usage: cd tests && cmake && make

cmake_minimum_required(VERSION 3.15)
project(hali_tests C CXX)

find_package(OpenSSL REQUIRED)

include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/gen_skills.cmake)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

file(GLOB TEST_CORE_SOURCES  ${CMAKE_CURRENT_SOURCE_DIR}/../src/core/*.cpp)
file(GLOB TEST_ENGINE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/*.cpp)
file(GLOB TEST_ENGINE_LLAMA_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/llama/*.cpp)
file(GLOB TEST_ENGINE_WEB_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/web/*.cpp)
file(GLOB TEST_ENGINE_BASALT_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/basalt/*.cpp)
file(GLOB TEST_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui/*.cpp)
file(GLOB TEST_TOOLS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/tools/*.cpp)
file(GLOB TEST_UTIL_SOURCES  ${CMAKE_CURRENT_SOURCE_DIR}/../src/util/*.cpp)

# Exclude files that are #include'd directly by test files or replaced by stubs
list(REMOVE_ITEM TEST_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui/input.cpp)
list(REMOVE_ITEM TEST_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui/tui.cpp)
list(REMOVE_ITEM TEST_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui/gpu_info.cpp)
list(REMOVE_ITEM TEST_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui/webview.cpp)
list(REMOVE_ITEM TEST_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui/ui_text.cpp)
list(REMOVE_ITEM TEST_CORE_SOURCES  ${CMAKE_CURRENT_SOURCE_DIR}/../src/core/agent.cpp)
list(REMOVE_ITEM TEST_CORE_SOURCES  ${CMAKE_CURRENT_SOURCE_DIR}/../src/core/gpu_info.cpp)
list(REMOVE_ITEM TEST_TOOLS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/tools/curl.cpp)
list(REMOVE_ITEM TEST_TOOLS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/tools/file.cpp)

# -------------------------------
# Backend selection (mirror main CMakeLists)
# -------------------------------
set(LLAMA_BACKEND "AUTO" CACHE STRING "Select llama.cpp backend: AUTO, CPU, GPU, CUDA")
set_property(CACHE LLAMA_BACKEND PROPERTY STRINGS AUTO CPU GPU CUDA)

set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_COMMON ON CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(GGML_CUDA OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_METAL OFF CACHE BOOL "" FORCE)
set(GGML_OPENCL OFF CACHE BOOL "" FORCE)
set(GGML_KOMPUTE OFF CACHE BOOL "" FORCE)
set(GGML_SYCL OFF CACHE BOOL "" FORCE)
set(GGML_ACCELERATE OFF CACHE BOOL "" FORCE)

include(CheckLanguage)
if(LLAMA_BACKEND STREQUAL "CPU")
  set(GGML_NATIVE ON CACHE BOOL "" FORCE)
elseif(LLAMA_BACKEND STREQUAL "GPU")
  set(GGML_OPENMP ON CACHE BOOL "" FORCE)
elseif(LLAMA_BACKEND STREQUAL "CUDA")
  check_language(CUDA)
  if(CMAKE_CUDA_COMPILER)
    enable_language(CUDA)
    set(GGML_CUDA ON CACHE BOOL "" FORCE)
    set(GGML_CUDA_GRAPHS ON CACHE BOOL "" FORCE)
  else()
    message(FATAL_ERROR "CUDA backend requested but nvcc not found")
  endif()
elseif(LLAMA_BACKEND STREQUAL "AUTO")
  check_language(CUDA)
  if(CMAKE_CUDA_COMPILER)
    enable_language(CUDA)
    set(GGML_CUDA ON CACHE BOOL "" FORCE)
    set(GGML_CUDA_GRAPHS ON CACHE BOOL "" FORCE)
  else()
    set(GGML_OPENMP ON CACHE BOOL "" FORCE)
    set(GGML_NATIVE ON CACHE BOOL "" FORCE)
  endif()
else()
  message(FATAL_ERROR "Invalid LLAMA_BACKEND value: ${LLAMA_BACKEND}")
endif()

set(LLAMA_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../engine/llama.cpp)
add_subdirectory(${LLAMA_DIR}/ggml ${CMAKE_BINARY_DIR}/llama.cpp/ggml)
add_subdirectory(${LLAMA_DIR} ${CMAKE_BINARY_DIR}/llama.cpp)

add_executable(hali_tests
  ../yyjson/src/yyjson.c
  ${TEST_CORE_SOURCES}
  ${TEST_ENGINE_SOURCES}
  ${TEST_ENGINE_LLAMA_SOURCES}
  ${TEST_ENGINE_WEB_SOURCES}
  ${TEST_ENGINE_BASALT_SOURCES}
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/basalt/basalt_engine.cpp
  ${TEST_UI_SOURCES}
  ${TEST_TOOLS_SOURCES}
  ${TEST_UTIL_SOURCES}
  src/gpu_info_stub.cpp
  src/tui_stub.cpp
  src/agent_stub.cpp
  src/webview_stub.cpp
  src/utf8_test.cpp
  src/file_test.cpp
  src/file_test_io.cpp
  src/graph_test.cpp
  src/string_utils_test.cpp
  src/mcp_format_test.cpp
  src/sha1_test.cpp
  src/input_test.cpp
  src/agent_utils_test.cpp
  src/run_allowed_test.cpp
  src/curl_test.cpp
  src/mtp_adaptive_test.cpp
  src/logging_filter_test.cpp
  src/replace_test.cpp
  src/build_test.cpp
  src/table_test.cpp
  src/test_think_parser.cpp
  src/usage_log_test.cpp
  src/suffix_drafter_test.cpp
  src/audio_test.cpp
  src/config_test.cpp
  src/test_planner.cpp
  src/audit_test.cpp
  src/sysinfo_test.cpp
  src/git_tool_test.cpp
  src/music_project_test.cpp
  src/rag_test.cpp
  src/zim_util_test.cpp
  src/knowledge_test.cpp
  src/tui_progress_test.cpp
  src/theme_test.cpp
  src/gui_test.cpp
  src/llama_iter_test.cpp
  src/muse_filter_test.cpp
  src/line_edit_test.cpp
  src/test_stats_screen.cpp
  src/pom_test.cpp
  src/security_scan_test.cpp
  src/file_ext_test.cpp
  src/model_scan_test.cpp
  src/model_tune_test.cpp
  src/cpu_info_test.cpp
  src/patch_test.cpp
  src/skills_generated_test.cpp
  src/web_config_test.cpp
  src/web_http_test.cpp
  src/web_engine_test.cpp
  src/basalt_config_test.cpp
  src/basalt_pipe_test.cpp
  src/basalt_stop_matcher_test.cpp
  src/basalt_chat_template_test.cpp
  src/main.cpp
)

# Assertions compile out whenever NDEBUG is defined, and CMake's default Release
# flags do define it (-O3 -DNDEBUG). This target exists only to assert, so bring
# them back regardless of the configured build type. target_compile_options are
# appended after the per-config flags, so -UNDEBUG wins on ordering.
target_compile_options(hali_tests PRIVATE -UNDEBUG)
pkg_check_modules(NC QUIET IMPORTED_TARGET notcurses)
if(NC_FOUND)
  set(NC_TARGET PkgConfig::NC)
endif()

# Basic test includes (no llama, no curl dependencies)
target_include_directories(hali_tests PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/../yyjson/src
  ${CMAKE_CURRENT_SOURCE_DIR}/../src
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/core
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/web
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/engine/basalt
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/ui
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/tools
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/util
  ${CMAKE_CURRENT_SOURCE_DIR}/../engine/llama.cpp/include
  ${CMAKE_CURRENT_SOURCE_DIR}/../engine/llama.cpp/ggml/include
  ${CMAKE_CURRENT_SOURCE_DIR}/../engine/llama.cpp/common
  ${CMAKE_CURRENT_SOURCE_DIR}/../engine/llama.cpp/vendor
  ${CMAKE_CURRENT_SOURCE_DIR}/../libs  
)

find_package(CURL REQUIRED)

target_link_libraries(hali_tests PRIVATE
  llama
  llama-common
  ggml
  OpenSSL::Crypto
  CURL::libcurl
  ${NC_TARGET}
)

set_target_properties(hali_tests PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

# Add test discovery
enable_testing()
add_test(NAME hali_tests COMMAND hali_tests)

