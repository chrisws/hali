# Basalt connector engine - external process integration
#
# Assumes engine/basalt has been cloned and built separately.
# Validates required files exist, then adds tokenizer + model_file libs.
#
# If the tree is missing, BASALT_FOUND is set to FALSE and this file returns
# without defining any targets, so the build still completes with the Basalt
# connector compiled out (HALI_HAVE_BASALT=0).
#
# Usage: include(cmake/basalt.cmake) after setting BASALT_DIR (optional)

set(BASALT_FOUND FALSE)

# --- Locate basalt tree ---
if(NOT DEFINED BASALT_DIR)
  set(BASALT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/engine/basalt)
endif()

# --- Validate required files ---
set(BASALT_REQUIRED_FILES
  ${BASALT_DIR}/CMakeLists.txt
  ${BASALT_DIR}/include/basalt/core/model_file.hpp
  ${BASALT_DIR}/include/basalt/program/tokenizer.hpp
  ${BASALT_DIR}/src/platform/file.cpp
  ${BASALT_DIR}/src/core/model_file.cpp
  ${BASALT_DIR}/src/program/tokenizer/bpe.cpp
)

set(BASALT_MISSING "")
foreach(_f ${BASALT_REQUIRED_FILES})
  if(NOT EXISTS ${_f})
    list(APPEND BASALT_MISSING ${_f})
  endif()
endforeach()

if(BASALT_MISSING)
  message(WARNING
    "Basalt tree not found at ${BASALT_DIR}\n"
    "Missing files:\n"
    "  ${BASALT_MISSING}\n"
    "Basalt connector engine disabled (HALI_HAVE_BASALT=0).\n"
    "To enable it, clone and build basalt:\n"
    "  git clone https://github.com/jesdga95/basalt.git ${BASALT_DIR}\n"
    "  cd ${BASALT_DIR} && cmake -B build && cmake --build build"
  )
  return()
endif()

set(BASALT_FOUND TRUE)
message(STATUS "Basalt tree found: ${BASALT_DIR}")

# --- Set basalt root variable (used by basalt's own cmake files) ---
set(BASALT_CMAKE_ROOT ${BASALT_DIR})

# --- Include basalt's platform.cmake (provides platform + model_file libs) ---
include(${BASALT_DIR}/cmake/platform.cmake)

# --- Add tokenizer library manually (avoid pulling in all of programs.cmake) ---
add_library(basalt_tokenizer STATIC
  ${BASALT_DIR}/src/program/tokenizer/bpe.cpp
  ${BASALT_DIR}/src/program/tokenizer/unicode_flags.cpp
  ${BASALT_DIR}/src/program/tokenizer/pretok_qwen35.cpp
  ${BASALT_DIR}/src/program/tokenizer/pretok_glm4.cpp
  ${BASALT_DIR}/src/program/tokenizer/pretok_cased.cpp
)
target_include_directories(basalt_tokenizer PUBLIC
  ${BASALT_DIR}/include
)
target_include_directories(basalt_tokenizer PRIVATE
  ${BASALT_DIR}/src/program/tokenizer
)

# --- Create imported target for hali to link ---
add_library(basalt_libs INTERFACE)
target_link_libraries(basalt_libs INTERFACE
  platform
  model_file
  basalt_tokenizer
)
target_include_directories(basalt_libs INTERFACE
  ${BASALT_DIR}/include
)

message(STATUS "Basalt libs configured: platform, model_file, tokenizer")