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
option(NYAMCUFS_BUILD_TESTS "Build unit tests (requires a Python interpreter for generator tests)" OFF)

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

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(nyamcufs PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
elseif(MSVC)
  target_compile_options(nyamcufs PRIVATE /W4)
endif()

# ---------------------------------------------------------------------------
# Optional tests
# ---------------------------------------------------------------------------
if(NYAMCUFS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Installation and find_package() support
# ---------------------------------------------------------------------------
if(NYAMCUFS_INSTALL)
  include(CMakePackageConfigHelpers)

  install(TARGETS nyamcufs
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
