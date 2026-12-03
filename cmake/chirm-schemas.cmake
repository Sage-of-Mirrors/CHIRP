function(chirp_add_schemas target source_root)
  find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
  file(GLOB schemas CONFIGURE_DEPENDS "${source_root}/schemas/*.json")
  set(output "${CMAKE_CURRENT_BINARY_DIR}/${target}/ChirpSchemaData.inc")
  add_custom_command(OUTPUT "${output}"
    COMMAND "${Python3_EXECUTABLE}" "${source_root}/tools/compile_chirm_schemas.py" "${output}" ${schemas}
    DEPENDS "${source_root}/tools/compile_chirm_schemas.py" ${schemas}
    VERBATIM)
  target_sources(${target} PRIVATE "${output}")
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}")
endfunction()
