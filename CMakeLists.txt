cmake_minimum_required(VERSION 3.25)
project(chirp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(CHIRP_BUILD_CLI "Build chirp-cli" ON)
option(CHIRP_BUILD_TEXT_LIB "Build libchirp-text" ON)

add_subdirectory(extern)

include(cmake/libchirp.cmake)

if (CHIRP_BUILD_TEXT_LIB)
  include(cmake/libchirp-text.cmake)
endif()
if (CHIRP_BUILD_CLI)
  include(cmake/chirp-cli.cmake)
endif()

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING)
    add_executable(chirp-binary-endianness-test tests/ChirpBinaryEndianness.cpp)
    target_link_libraries(chirp-binary-endianness-test PRIVATE chirp)
    add_test(NAME chirp-binary-endianness COMMAND chirp-binary-endianness-test)
    add_executable(chirp-texture-image-test tests/TextureImages.cpp)
    target_link_libraries(chirp-texture-image-test PRIVATE chirp)
    add_test(NAME chirp-texture-images COMMAND chirp-texture-image-test "${CMAKE_CURRENT_BINARY_DIR}/test-images")
  endif()
endif()
