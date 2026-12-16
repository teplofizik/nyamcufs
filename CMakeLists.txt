cmake_minimum_required(VERSION 3.16)

project(NyaMcuFs
  VERSION 0.1.0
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
option(NYAMCUFS_POSIX_USE_ERRNO "Update errno from POSIX facade calls" ON)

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
target_compile_features(nyamcufs PRIVATE c_std_99)
set_target_properties(nyamcufs PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED YES
  C_EXTENSIONS NO
)

if(MSVC)
  target_compile_options(nyamcufs PRIVATE /W4)
elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(nyamcufs PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

set(NYAMCUFS_INSTALL_TARGETS nyamcufs)

# ---------------------------------------------------------------------------
# Optional POSIX-style facade (prefixed with nmfs_ by default)
# ---------------------------------------------------------------------------
if(NYAMCUFS_BUILD_POSIX)
  add_library(nyamcufs_posix src/nmfs_posix.c)
  add_library(NyaMcuFs::nyamcufs_posix ALIAS nyamcufs_posix)

  target_link_libraries(nyamcufs_posix PUBLIC nyamcufs)
  target_compile_features(nyamcufs_posix PRIVATE c_std_99)
  set_target_properties(nyamcufs_posix PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
  )
  target_compile_definitions(nyamcufs_posix
    PUBLIC
      "NMFS_POSIX_PREFIX=${NYAMCUFS_POSIX_PREFIX}"
    PRIVATE
      "NMFS_POSIX_USE_ERRNO=$<BOOL:${NYAMCUFS_POSIX_USE_ERRNO}>"
      "NMFS_POSIX_MAX_FDS=${NYAMCUFS_POSIX_MAX_FDS}"
      "NMFS_POSIX_MAX_DIRS=${NYAMCUFS_POSIX_MAX_DIRS}"
      "NMFS_POSIX_FD_BASE=${NYAMCUFS_POSIX_FD_BASE}"
  )

  if(MSVC)
    target_compile_options(nyamcufs_posix PRIVATE /W4)
  elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(nyamcufs_posix PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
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
target_compile_features(nyamcufs_cpp INTERFACE cxx_std_11)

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
