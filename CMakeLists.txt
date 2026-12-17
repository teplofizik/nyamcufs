cmake_minimum_required(VERSION 3.16)

project(NyaMcuFs
  VERSION 0.1.2
  DESCRIPTION "Portable read-only filesystem in const data, with C and C++ APIs"
  LANGUAGES C
)

include(GNUInstallDirs)

set(NYAMCUFS_IS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(NYAMCUFS_IS_TOP_LEVEL ON)
endif()

option(NYAMCUFS_INSTALL "Generate install and package export rules" ${NYAMCUFS_IS_TOP_LEVEL})
option(NYAMCUFS_BUILD_TESTS "Build unit tests (requires Python 3 for generator tests)" OFF)
option(NYAMCUFS_BUILD_EXAMPLES "Build example programs" OFF)
option(NYAMCUFS_BUILD_POSIX "Build the optional POSIX-style facade" ON)
option(NYAMCUFS_POSIX_USE_ERRNO "Update errno from POSIX facade calls when POSIX errno constants exist" ON)

set(NYAMCUFS_SIZE_BITS "AUTO" CACHE STRING
  "Runtime size/offset type width (nmfs_size_t): AUTO (16 on AVR, 32 elsewhere), 16, or 32")
string(TOUPPER "${NYAMCUFS_SIZE_BITS}" _nyamcufs_size_bits)
if(NOT _nyamcufs_size_bits STREQUAL "AUTO" AND
   NOT _nyamcufs_size_bits STREQUAL "16" AND
   NOT _nyamcufs_size_bits STREQUAL "32")
  message(FATAL_ERROR "NYAMCUFS_SIZE_BITS must be AUTO, 16, or 32")
endif()

set(NYAMCUFS_POSIX_PREFIX "nmfs_" CACHE STRING
  "Symbol prefix for POSIX facade names; set to an empty string for open/read/... symbols")
set(NYAMCUFS_POSIX_MAX_FDS "8" CACHE STRING "Number of descriptors in the POSIX facade")
set(NYAMCUFS_POSIX_MAX_DIRS "4" CACHE STRING "Number of directory streams in the POSIX facade")
set(NYAMCUFS_POSIX_FD_BASE "3" CACHE STRING "First descriptor number returned by the POSIX facade")

if(NOT NYAMCUFS_POSIX_PREFIX STREQUAL "" AND NOT NYAMCUFS_POSIX_PREFIX MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
  message(FATAL_ERROR "NYAMCUFS_POSIX_PREFIX must be empty or a C identifier prefix")
endif()
foreach(_nyamcufs_number NYAMCUFS_POSIX_MAX_FDS NYAMCUFS_POSIX_MAX_DIRS NYAMCUFS_POSIX_FD_BASE)
  if(NOT ${_nyamcufs_number} MATCHES "^[0-9]+$")
    message(FATAL_ERROR "${_nyamcufs_number} must be a non-negative integer")
  endif()
endforeach()

# ---------------------------------------------------------------------------
# Core C library (ISO C99, no dynamic memory, no direct libc calls)
# ---------------------------------------------------------------------------
add_library(nyamcufs src/nmfs.c)
add_library(NyaMcuFs::nyamcufs ALIAS nyamcufs)

target_include_directories(nyamcufs
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(NOT _nyamcufs_size_bits STREQUAL "AUTO")
  # Public: the library and every consumer of nmfs.h must agree on nmfs_size_t.
  target_compile_definitions(nyamcufs PUBLIC "NMFS_SIZE_BITS=${_nyamcufs_size_bits}")
endif()
# Do not use target_compile_features()/C_STANDARD here: some embedded
# compilers (ARMCC 5, IAR) are not described by CMake's feature tables.
if(MSVC)
  target_compile_options(nyamcufs PRIVATE /W4)
elseif(CMAKE_C_COMPILER_ID STREQUAL "ARMCC")
  target_compile_options(nyamcufs PRIVATE --c99 --diag_error=warning)
elseif(CMAKE_C_COMPILER_ID STREQUAL "IAR")
  target_compile_options(nyamcufs PRIVATE --warnings_affect_exit_code)
elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(nyamcufs PRIVATE -std=c99 -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

set(NYAMCUFS_INSTALL_TARGETS nyamcufs)

# ---------------------------------------------------------------------------
# Optional POSIX-style facade (prefixed with nmfs_ by default)
# ---------------------------------------------------------------------------
set(NYAMCUFS_POSIX_USE_ERRNO_EFFECTIVE ${NYAMCUFS_POSIX_USE_ERRNO})
if(NYAMCUFS_BUILD_POSIX AND NYAMCUFS_POSIX_USE_ERRNO)
  include(CheckCSourceCompiles)
  set(_nyamcufs_saved_try_type "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
  set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
  check_c_source_compiles([[
#include <errno.h>
#if !defined(EBADF) || !defined(EINVAL) || !defined(EMFILE) || !defined(EIO) || !defined(ENOENT) || !defined(ENODEV) || !defined(ENOTDIR) || !defined(EISDIR) || !defined(ENAMETOOLONG) || !defined(EROFS)
#error missing POSIX errno constants
#endif
int nyamcufs_errno_probe(void) {
    return EBADF + EINVAL + EMFILE + EIO + ENOENT + ENODEV + ENOTDIR + EISDIR
         + ENAMETOOLONG + EROFS;
}
]] NYAMCUFS_HAVE_POSIX_ERRNO)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_nyamcufs_saved_try_type}")
  if(NOT NYAMCUFS_HAVE_POSIX_ERRNO)
    set(NYAMCUFS_POSIX_USE_ERRNO_EFFECTIVE OFF)
    message(STATUS "POSIX errno constants are not available: POSIX facade will be built with NMFS_POSIX_USE_ERRNO=0")
  endif()
endif()

if(NYAMCUFS_BUILD_POSIX)
  add_library(nyamcufs_posix src/nmfs_posix.c)
  add_library(NyaMcuFs::nyamcufs_posix ALIAS nyamcufs_posix)

  target_link_libraries(nyamcufs_posix PUBLIC nyamcufs)
  target_compile_definitions(nyamcufs_posix
    PUBLIC
      "NMFS_POSIX_PREFIX=${NYAMCUFS_POSIX_PREFIX}"
    PRIVATE
      "NMFS_POSIX_USE_ERRNO=$<BOOL:${NYAMCUFS_POSIX_USE_ERRNO_EFFECTIVE}>"
      "NMFS_POSIX_MAX_FDS=${NYAMCUFS_POSIX_MAX_FDS}"
      "NMFS_POSIX_MAX_DIRS=${NYAMCUFS_POSIX_MAX_DIRS}"
      "NMFS_POSIX_FD_BASE=${NYAMCUFS_POSIX_FD_BASE}"
  )

  if(MSVC)
    target_compile_options(nyamcufs_posix PRIVATE /W4)
  elseif(CMAKE_C_COMPILER_ID STREQUAL "ARMCC")
    target_compile_options(nyamcufs_posix PRIVATE --c99 --diag_error=warning)
  elseif(CMAKE_C_COMPILER_ID STREQUAL "IAR")
    target_compile_options(nyamcufs_posix PRIVATE --warnings_affect_exit_code)
  elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(nyamcufs_posix PRIVATE -std=c99 -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
  endif()

  list(APPEND NYAMCUFS_INSTALL_TARGETS nyamcufs_posix)
endif()

# ---------------------------------------------------------------------------
# C++ wrapper (header-only interface over the C core)
# ---------------------------------------------------------------------------
add_library(nyamcufs_cpp INTERFACE)
add_library(NyaMcuFs::nyamcufs_cpp ALIAS nyamcufs_cpp)

target_include_directories(nyamcufs_cpp
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(nyamcufs_cpp INTERFACE nyamcufs)
# The wrapper requires C++11 or later. Do not use target_compile_features()
# here: ARMCC 5 has no CMake compile-feature table. Consumers using ARMCC 5
# get --cpp11 through the generator expression below; other consumers keep
# their chosen C++11-or-newer standard.
target_compile_options(nyamcufs_cpp INTERFACE
  $<$<CXX_COMPILER_ID:ARMCC>:--cpp11>
)

list(APPEND NYAMCUFS_INSTALL_TARGETS nyamcufs_cpp)

# ---------------------------------------------------------------------------
# Optional tests and examples
# ---------------------------------------------------------------------------
if(NYAMCUFS_BUILD_TESTS OR NYAMCUFS_BUILD_EXAMPLES)
  if(NOT CMAKE_CXX_COMPILER_LOADED)
    include(CheckLanguage)
    check_language(CXX)
    if(CMAKE_CXX_COMPILER)
      enable_language(CXX)
    endif()
  endif()
endif()

if(NYAMCUFS_BUILD_TESTS)
  if(NOT CMAKE_CXX_COMPILER_LOADED)
    message(STATUS "No C++ compiler found: C++ wrapper tests are skipped")
  endif()
  enable_testing()
  add_subdirectory(tests)
endif()

if(NYAMCUFS_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

# ---------------------------------------------------------------------------
# Installation and find_package() support
# ---------------------------------------------------------------------------
if(NYAMCUFS_INSTALL)
  include(CMakePackageConfigHelpers)

  install(TARGETS ${NYAMCUFS_INSTALL_TARGETS}
    EXPORT NyaMcuFsTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  )
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

  set(NYAMCUFS_CMAKE_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/NyaMcuFs)

  configure_package_config_file(
    cmake/NyaMcuFsConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/NyaMcuFsConfig.cmake
    INSTALL_DESTINATION ${NYAMCUFS_CMAKE_INSTALL_DIR}
  )
  write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/NyaMcuFsConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
  )
  install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/NyaMcuFsConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/NyaMcuFsConfigVersion.cmake
    DESTINATION ${NYAMCUFS_CMAKE_INSTALL_DIR}
  )

  install(EXPORT NyaMcuFsTargets
    NAMESPACE NyaMcuFs::
    DESTINATION ${NYAMCUFS_CMAKE_INSTALL_DIR}
    FILE NyaMcuFsTargets.cmake
  )
endif()
