cmake_minimum_required(VERSION 3.15)
project(hali VERSION 1.0.2 LANGUAGES C CXX)

set(HALI_PROJECT_URL "https://github.com/chrisws/hali")
set(HALI_PROJECT_AUTHOR "Chris Warren-Smith")
set(HALI_PROJECT_LICENSE "GPL v2.0")

# Generate project metadata header
file(WRITE ${CMAKE_BINARY_DIR}/hali_project.h
"#ifndef HALI_PROJECT_H\n"
"#define HALI_PROJECT_H\n\n"
"#define HALI_VERSION \"${PROJECT_VERSION}\"\n"
"#define HALI_PROJECT_URL \"${HALI_PROJECT_URL}\"\n"
"#define HALI_PROJECT_AUTHOR \"${HALI_PROJECT_AUTHOR}\"\n"
"#define HALI_PROJECT_LICENSE \"${HALI_PROJECT_LICENSE}\"\n\n"
"#endif\n"
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_C_STANDARD 11)

# --- Sanitizer / debug build option ---
option(HALI_SANITIZERS "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
if(HALI_SANITIZERS)
  add_compile_options(
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -fno-sanitize-recover=all
    -g
    -O1
  )
  add_link_options(
    -fsanitize=address,undefined
  )
  message(STATUS "Sanitizers enabled (ASan + UBSan)")
endif()

#
# sudo apt install nvidia-open cuda-toolkit   (for CUDA backend)
# export CUDACXX=/usr/local/cuda/bin/nvcc
#

# --- Fallback logic for CUDA compiler path ---
if(NOT DEFINED CMAKE_CUDA_COMPILER AND NOT DEFINED ENV{CUDACXX})
  find_program(CUDA_NVCC_EXECUTABLE nvcc
    HINTS /usr/local/cuda/bin /usr/local/cuda/targets/x86_64-linux/bin
    DOC "Path to the CUDA compiler"
  )
  if(CUDA_NVCC_EXECUTABLE)
    set(CMAKE_CUDA_COMPILER ${CUDA_NVCC_EXECUTABLE} CACHE FILEPATH "CUDA compiler")
  endif()
endif()

# -----------------------------
# Dependency discovery
# -----------------------------
find_package(PkgConfig QUIET)

# ── notcurses (required) ───────────────────────────────────────────────────
set(NC_FOUND FALSE)
set(NC_TARGET "")
if(DEFINED NOTCURSES_DIR)
  find_library(NC_LIB      NAMES notcurses      HINTS "${NOTCURSES_DIR}/lib" REQUIRED)
  find_library(NC_CORE_LIB NAMES notcurses-core HINTS "${NOTCURSES_DIR}/lib")
  add_library(notcurses_imported INTERFACE IMPORTED)
  target_include_directories(notcurses_imported INTERFACE "${NOTCURSES_DIR}/include")
  target_link_libraries(notcurses_imported INTERFACE ${NC_LIB})
  if(NC_CORE_LIB)
    target_link_libraries(notcurses_imported INTERFACE ${NC_CORE_LIB})
  endif()
  set(NC_TARGET notcurses_imported)
  set(NC_FOUND TRUE)
elseif(PkgConfig_FOUND)
  pkg_check_modules(NC QUIET IMPORTED_TARGET notcurses)
  if(NC_FOUND)
    set(NC_TARGET PkgConfig::NC)
  endif()
else()
  find_library(NC_LIB      NAMES notcurses)
  find_library(NC_CORE_LIB NAMES notcurses-core)
  if(NC_LIB AND NC_CORE_LIB)
    add_library(notcurses_imported INTERFACE IMPORTED)
    target_link_libraries(notcurses_imported INTERFACE ${NC_LIB} ${NC_CORE_LIB})
    set(NC_TARGET notcurses_imported)
    set(NC_FOUND TRUE)
  endif()
endif()

if(NOT NC_FOUND)
  message(FATAL_ERROR "notcurses not found. Install libnotcurses-dev, or pass -DNOTCURSES_DIR=<prefix>.")
endif()

# ── libcurl (optional, enables TOOL:CURL) ──────────────────────────────────
set(CURL_FOUND_INTERNAL FALSE)
set(CURL_TARGET "")
if(DEFINED CURL_DIR)
  find_library(CURL_LIB NAMES curl HINTS "${CURL_DIR}/lib" REQUIRED)
  find_path(CURL_INCLUDE NAMES curl/curl.h HINTS "${CURL_DIR}/include" REQUIRED)
  add_library(curl_imported INTERFACE IMPORTED)
  target_include_directories(curl_imported INTERFACE "${CURL_INCLUDE}")
  target_link_libraries(curl_imported INTERFACE ${CURL_LIB})
  set(CURL_TARGET curl_imported)
  set(CURL_FOUND_INTERNAL TRUE)
else()
  find_package(CURL QUIET)
  if(CURL_FOUND)
    set(CURL_TARGET CURL::libcurl)
    set(CURL_FOUND_INTERNAL TRUE)
  elseif(PkgConfig_FOUND)
    pkg_check_modules(CURL_PC QUIET IMPORTED_TARGET libcurl)
    if(CURL_PC_FOUND)
      set(CURL_TARGET PkgConfig::CURL_PC)
      set(CURL_FOUND_INTERNAL TRUE)
    endif()
  endif()
  if(NOT CURL_FOUND_INTERNAL)
    find_library(CURL_LIB NAMES curl)
    find_path(CURL_INCLUDE NAMES curl/curl.h)
    if(CURL_LIB AND CURL_INCLUDE)
      add_library(curl_imported INTERFACE IMPORTED)
      target_include_directories(curl_imported INTERFACE "${CURL_INCLUDE}")
      target_link_libraries(curl_imported INTERFACE ${CURL_LIB})
      set(CURL_TARGET curl_imported)
      set(CURL_FOUND_INTERNAL TRUE)
    endif()
  endif()
endif()

if(NOT CURL_FOUND_INTERNAL)
  message(WARNING "libcurl not found - TOOL:CURL will be unavailable. "
                   "Install libcurl-dev or set -DCURL_DIR=<prefix> to enable.")
endif()

# ── yyjson (MCP dependency, vendored submodule) ────────────────────────────
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/yyjson/src/yyjson.h)
  message(FATAL_ERROR "yyjson submodule missing — run: git submodule update --init --recursive")
endif()

# ── Skill codegen ──────────────────────────────────────────────────────────
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_skills.cmake)

# -----------------------------
# hali executable
# -----------------------------
file(GLOB HALI_CORE_SOURCES  ${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp)
file(GLOB HALI_ENGINE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/*.cpp)
file(GLOB HALI_UI_SOURCES    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.cpp)
file(GLOB HALI_TOOLS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/*.cpp)
file(GLOB HALI_UTIL_SOURCES  ${CMAKE_CURRENT_SOURCE_DIR}/src/util/*.cpp)

add_executable(hali
  src/main.cpp
  yyjson/src/yyjson.c
  ${HALI_CORE_SOURCES}
  ${HALI_ENGINE_SOURCES}
  ${HALI_UI_SOURCES}
  ${HALI_TOOLS_SOURCES}
  ${HALI_UTIL_SOURCES}
)

target_include_directories(hali PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/src/core
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/basalt
  ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
  ${CMAKE_CURRENT_SOURCE_DIR}/src/tools
  ${CMAKE_CURRENT_SOURCE_DIR}/src/util
  ${CMAKE_CURRENT_SOURCE_DIR}/yyjson/src
  ${CMAKE_CURRENT_SOURCE_DIR}/libs
  ${CMAKE_BINARY_DIR}
)

target_link_libraries(hali PRIVATE
  ${NC_TARGET}
)

if(CURL_FOUND_INTERNAL)
  target_link_libraries(hali PRIVATE ${CURL_TARGET})
  target_compile_definitions(hali PRIVATE HALI_HAVE_CURL=1)
else()
  target_compile_definitions(hali PRIVATE HALI_HAVE_CURL=0)
endif()

set_target_properties(hali PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

find_package(CURL REQUIRED)
target_link_libraries(hali PRIVATE CURL::libcurl)

# -----------------------------
# Engine selection (llama)
# -----------------------------
set(HALI_ENGINE "llama" CACHE STRING "Inference engine: llama")
set_property(CACHE HALI_ENGINE PROPERTY STRINGS llama)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/llama.cmake)

# Web endpoint engine (always compiled, selected at runtime)
target_sources(hali PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/web/web_engine.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/web/web_config.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/web/web_http.cpp
)

# Basalt connector engine (optional, requires engine/basalt to be cloned)
option(HALI_BASALT "Enable Basalt connector engine" OFF)

# Always compile basalt sources (they don't depend on external basalt libs)
target_sources(hali PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/basalt/basalt_pipe.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/basalt/basalt_config.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/basalt/basalt_engine.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/basalt/basalt_tokenizer.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/engine/basalt/basalt_chat_template.cpp
)

if(HALI_BASALT)
  include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/basalt.cmake)
endif()

if(HALI_BASALT AND BASALT_FOUND)
  target_link_libraries(hali PRIVATE basalt_libs)
  target_compile_definitions(hali PRIVATE HALI_HAVE_BASALT=1)
elseif(HALI_BASALT)
  # cmake/basalt.cmake has already warned that the tree is missing
  target_compile_definitions(hali PRIVATE HALI_HAVE_BASALT=0)
else()
  target_compile_definitions(hali PRIVATE HALI_HAVE_BASALT=0)
  message(STATUS "Basalt connector engine disabled (-DHALI_BASALT=ON to enable)")
endif()