# Tests are built only when NYAMCUFS_BUILD_TESTS is enabled by the caller.

set(NYAMCUFS_TEST_STRICT_WARNINGS OFF)
if(MSVC)
  set(NYAMCUFS_TEST_STRICT_WARNINGS ON)
  set(NYAMCUFS_C_TEST_FLAGS /W4 /WX)
  set(NYAMCUFS_CXX_TEST_FLAGS /W4 /WX)
elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  set(NYAMCUFS_TEST_STRICT_WARNINGS ON)
  set(NYAMCUFS_C_TEST_FLAGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
  set(NYAMCUFS_CXX_TEST_FLAGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
endif()

set(NYAMCUFS_EXAMPLE_DIR ${PROJECT_SOURCE_DIR}/examples/short_files)

# --- Core C tests ----------------------------------------------------------
add_executable(nyamcufs_core_tests
  test_core.c
  ${NYAMCUFS_EXAMPLE_DIR}/romfs.c
)
target_link_libraries(nyamcufs_core_tests PRIVATE NyaMcuFs::nyamcufs)
target_include_directories(nyamcufs_core_tests PRIVATE ${NYAMCUFS_EXAMPLE_DIR})
set_target_properties(nyamcufs_core_tests PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED YES
  C_EXTENSIONS NO
)
if(NYAMCUFS_TEST_STRICT_WARNINGS)
  target_compile_options(nyamcufs_core_tests PRIVATE ${NYAMCUFS_C_TEST_FLAGS})
endif()
add_test(NAME nyamcufs.core COMMAND nyamcufs_core_tests)

# --- Optional POSIX facade tests -------------------------------------------
if(TARGET nyamcufs_posix)
  add_executable(nyamcufs_posix_tests
    test_posix.c
    ${NYAMCUFS_EXAMPLE_DIR}/romfs.c
  )
  target_link_libraries(nyamcufs_posix_tests PRIVATE NyaMcuFs::nyamcufs_posix)
  target_include_directories(nyamcufs_posix_tests PRIVATE ${NYAMCUFS_EXAMPLE_DIR})
  target_compile_definitions(nyamcufs_posix_tests PRIVATE
    "NMFS_POSIX_USE_ERRNO=$<BOOL:${NYAMCUFS_POSIX_USE_ERRNO_EFFECTIVE}>"
    "NMFS_POSIX_MAX_FDS=${NYAMCUFS_POSIX_MAX_FDS}"
    "NMFS_POSIX_MAX_DIRS=${NYAMCUFS_POSIX_MAX_DIRS}"
    "NMFS_POSIX_FD_BASE=${NYAMCUFS_POSIX_FD_BASE}"
  )
  set_target_properties(nyamcufs_posix_tests PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
  )
  if(NYAMCUFS_TEST_STRICT_WARNINGS)
    target_compile_options(nyamcufs_posix_tests PRIVATE ${NYAMCUFS_C_TEST_FLAGS})
  endif()
  add_test(NAME nyamcufs.posix COMMAND nyamcufs_posix_tests)
endif()

# --- C++ wrapper tests -----------------------------------------------------
if(CMAKE_CXX_COMPILER_LOADED AND TARGET nyamcufs_cpp)
  add_executable(nyamcufs_cpp_tests
    test_cpp.cpp
    ${NYAMCUFS_EXAMPLE_DIR}/romfs.c
  )
  target_link_libraries(nyamcufs_cpp_tests PRIVATE NyaMcuFs::nyamcufs_cpp)
  target_include_directories(nyamcufs_cpp_tests PRIVATE ${NYAMCUFS_EXAMPLE_DIR})
  set_target_properties(nyamcufs_cpp_tests PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
  )
  if(NYAMCUFS_TEST_STRICT_WARNINGS)
    if(MSVC)
      target_compile_options(nyamcufs_cpp_tests PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${NYAMCUFS_CXX_TEST_FLAGS}>
      )
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(nyamcufs_cpp_tests PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${NYAMCUFS_CXX_TEST_FLAGS}>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
      )
    endif()
  endif()
  add_test(NAME nyamcufs.cpp COMMAND nyamcufs_cpp_tests)
endif()

# --- Python generator tests ------------------------------------------------
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(
    NAME nyamcufs.generator
    COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR} -p "test_generator.py"
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
  )
else()
  message(STATUS "Python 3 not found: generator tests are skipped")
endif()
