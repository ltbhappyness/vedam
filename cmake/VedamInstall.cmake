# Rewrite include/api onto install/include. The root calls this once.

function(vedam_install_api)
    install(CODE [[
        file(GLOB_RECURSE vedam_api_headers "${CMAKE_SOURCE_DIR}/include/api/*.h")
        foreach(vedam_src ${vedam_api_headers})
            file(RELATIVE_PATH vedam_rel "${CMAKE_SOURCE_DIR}/include/api" "${vedam_src}")
            set(vedam_dst "${CMAKE_INSTALL_PREFIX}/include/${vedam_rel}")
            get_filename_component(vedam_dir "${vedam_dst}" DIRECTORY)
            file(MAKE_DIRECTORY "${vedam_dir}")
            file(READ "${vedam_src}" vedam_text)
            string(REPLACE "#include \"api/vi/" "#include \"vi/" vedam_text "${vedam_text}")
            string(REPLACE "#include \"api/vti/" "#include \"vti/" vedam_text "${vedam_text}")
            string(REPLACE "#include \"vedam/" "#include \"vti/vedam/" vedam_text "${vedam_text}")
            file(WRITE "${vedam_dst}" "${vedam_text}")
        endforeach()
    ]])
endfunction()
