cmake_minimum_required(VERSION 3.26)
if(NOT TARGET chirp::text)
  message(FATAL_ERROR "The Blender extension requires CHIRP_BUILD_TEXT_LIB")
endif()
find_package(Python3 3.11 REQUIRED COMPONENTS Development.SABIModule)
Python3_add_library(_chirp MODULE USE_SABI 3.11 WITH_SOABI Module.cpp)
target_link_libraries(_chirp PRIVATE chirp::syntax)

set(package "${CMAKE_CURRENT_BINARY_DIR}/chirp_io")
set_target_properties(_chirp PROPERTIES LIBRARY_OUTPUT_DIRECTORY "$<1:${package}>")
set(files __init__.py model.py renderer.py gx_lights.py gx_nodes.py gx_material.py gx_enums.json blender_manifest.toml)
foreach(file IN LISTS files)
  configure_file(chirp_io/${file} "${package}/${file}" COPYONLY)
endforeach()
add_custom_target(chirp-blender
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${CMAKE_CURRENT_BINARY_DIR}/chirp_io.zip"
          --format=zip -- ${files} "$<TARGET_FILE_NAME:_chirp>"
  WORKING_DIRECTORY "${package}" DEPENDS _chirp VERBATIM)

find_program(BLENDER_EXECUTABLE blender)
if(BLENDER_EXECUTABLE)
  add_custom_target(check-chirp-blender
    COMMAND "${BLENDER_EXECUTABLE}" --background --factory-startup --python-exit-code 1
            --python "${CMAKE_CURRENT_SOURCE_DIR}/ModelTest.py" -- "${CMAKE_CURRENT_BINARY_DIR}"
    COMMAND "${BLENDER_EXECUTABLE}" --background --factory-startup --python-exit-code 1
            --python "${CMAKE_CURRENT_SOURCE_DIR}/GXMaterialTest.py" -- "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS _chirp VERBATIM)
endif()
