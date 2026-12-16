# Examples are built only when NYAMCUFS_BUILD_EXAMPLES is enabled.

set(NYAMCUFS_SHORT_FILES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/short_files)

add_executable(nyamcufs_example_short_files
  short_files/main.c
  short_files/romfs.c
)
target_link_libraries(nyamcufs_example_short_files PRIVATE NyaMcuFs::nyamcufs)
target_include_directories(nyamcufs_example_short_files PRIVATE ${NYAMCUFS_SHORT_FILES_DIR})
set_target_properties(nyamcufs_example_short_files PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED YES
  C_EXTENSIONS NO
)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(nyamcufs_example_short_files PRIVATE -Wall -Wextra -Wpedantic)
elseif(MSVC)
  target_compile_options(nyamcufs_example_short_files PRIVATE /W4)
endif()

if(CMAKE_CXX_COMPILER_LOADED)
  add_executable(nyamcufs_example_short_files_cpp
    short_files/main.cpp
    short_files/romfs.c
  )
  target_link_libraries(nyamcufs_example_short_files_cpp PRIVATE NyaMcuFs::nyamcufs_cpp)
  target_include_directories(nyamcufs_example_short_files_cpp PRIVATE ${NYAMCUFS_SHORT_FILES_DIR})
  set_target_properties(nyamcufs_example_short_files_cpp PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(nyamcufs_example_short_files_cpp PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic>
    )
  elseif(MSVC)
    target_compile_options(nyamcufs_example_short_files_cpp PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:/W4>
    )
  endif()
endif()
