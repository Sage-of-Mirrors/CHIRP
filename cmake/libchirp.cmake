file(GLOB_RECURSE LIBCHIRP_SRC
    lib/libchirp/*.cpp
    lib/libchirp/*.h
	lib/libchirp/*.hpp
	include/libchirp/*.h
	include/libchirp/*.hpp
)

set(LIBCHIRP_BINARY_INCLUDE_DIR include/libchirp)

set(CHIRP_DIAGNOSTICS_SRC "${CMAKE_CURRENT_SOURCE_DIR}/lib/libchirp/ChirpDiagnostic.cpp")
list(REMOVE_ITEM LIBCHIRP_SRC "${CHIRP_DIAGNOSTICS_SRC}")
add_library(chirp_diagnostics STATIC "${CHIRP_DIAGNOSTICS_SRC}")
target_include_directories(chirp_diagnostics PUBLIC include)

add_library(libchirp STATIC ${LIBCHIRP_SRC})
add_library(chirp ALIAS libchirp)

set_target_properties(libchirp PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(libchirp PUBLIC athena-core chirp_diagnostics)
target_include_directories(libchirp PUBLIC include ${ATHENA_INCLUDE_DIR})
