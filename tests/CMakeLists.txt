if(VEDAM_NODE_PROFILE STREQUAL "E")
    add_subdirectory(layering)
    add_subdirectory(codegen)
    return()
endif()

include(FetchContent)
include(GoogleTest)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

function(vedam_test name)
    cmake_parse_arguments(OPT "NODE" "" "SOURCES;LIBS" ${ARGN})
    set(vedam_test_libs ${OPT_LIBS})
    # The gRPC module is loaded into libvedam.so. A test that also links the
    # static archive would register the protobuf messages twice.
    if(OPT_NODE AND TARGET vedam_grpc_module)
        set(vedam_test_libs "")
        foreach(lib IN LISTS OPT_LIBS)
            if(lib STREQUAL "vedam")
                list(APPEND vedam_test_libs vedam_shared)
            else()
                list(APPEND vedam_test_libs ${lib})
            endif()
        endforeach()
    endif()
    add_executable(${name} ${OPT_SOURCES})
    target_link_libraries(${name} PRIVATE GTest::gtest_main ${vedam_test_libs})
    if(VEDAM_ENABLE_WWLOCK)
        target_link_libraries(${name} PRIVATE wwlock)
    endif()
    target_compile_options(${name} PRIVATE "-include${VEDAM_CONFIG_HEADER}")
    if(TARGET vedam_grpc_module)
        add_dependencies(${name} vedam_grpc_module)
    endif()
    # NODE tests bind one well-known socket, so they share one ctest resource.
    # Every test except ProfileSample requires vedam_profile_samples. That
    # fixture's cleanup is ProfileSample, so the sample run is last and the
    # suite above it still sees the .config selection.
    if(OPT_NODE)
        if(TARGET vedam_grpc_module)
            gtest_discover_tests(${name} PROPERTIES
                RESOURCE_LOCK vedam_singleton
                FIXTURES_REQUIRED vedam_profile_samples
                ENVIRONMENT "VEDAM_GRPC_MODULE=$<TARGET_FILE:vedam_grpc_module>")
        else()
            gtest_discover_tests(${name} PROPERTIES
                RESOURCE_LOCK vedam_singleton
                FIXTURES_REQUIRED vedam_profile_samples)
        endif()
    else()
        gtest_discover_tests(${name} PROPERTIES FIXTURES_REQUIRED vedam_profile_samples)
    endif()
endfunction()

add_subdirectory(ds)
add_subdirectory(util)
add_subdirectory(platform)
add_subdirectory(lock)
add_subdirectory(events)
add_subdirectory(bus)
add_subdirectory(via)
add_subdirectory(vta)
add_subdirectory(api)
add_subdirectory(layering)
add_subdirectory(codegen)

vedam_test(vedam_config_test
    SOURCES config/config_test.cc
    LIBS vedam
)

if(TARGET vedamd AND TARGET vedam_grpc_module)
    add_test(NAME GrpcPy.Client
        COMMAND "$ENV{HOME}/.local/share/vedam-grpc-py/bin/python"
            ${CMAKE_CURRENT_SOURCE_DIR}/grpc_py/client.py
            $<TARGET_FILE:vedamd>
            $<TARGET_FILE:vedam_grpc_module>
            ${CMAKE_BINARY_DIR}
            ${CMAKE_SOURCE_DIR}/proto)
endif()

add_test(NAME ProfileSample
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/config/profile_sample.py
            --root ${CMAKE_SOURCE_DIR}
            --build ${CMAKE_BINARY_DIR}
)
set_tests_properties(ProfileSample PROPERTIES
    FIXTURES_CLEANUP vedam_profile_samples
    RUN_SERIAL TRUE
    TIMEOUT 10800)
