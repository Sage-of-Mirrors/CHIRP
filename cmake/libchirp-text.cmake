file(GLOB_RECURSE LIBCHIRP_TEXT_SRC
    lib/libchirp-text/*.cpp
    lib/libchirp-text/*.hpp
	include/libchirp-text/*.hpp
)

set(LIBCHIRP_TEXT_INCLUDE_DIR include/libchirp-text)

add_library(libchirp_text STATIC ${LIBCHIRP_TEXT_SRC})
add_library(chirp::text ALIAS libchirp_text)

set_target_properties(libchirp_text PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(libchirp_text PUBLIC chirp)
target_include_directories(libchirp_text PUBLIC athena-core include)

include(${CMAKE_CURRENT_LIST_DIR}/chirm-schemas.cmake)
chirp_add_schemas(libchirp_text "${CMAKE_CURRENT_SOURCE_DIR}")
