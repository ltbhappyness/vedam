set(vedam_vta_sources
    vta.c
    class_uuid.c
    codec.cc
    struct_codec.cc
    inproc/ops.c
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/v1/types.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/system/v1/system.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/identity/v1/identity.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/storage/v1/storage.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/security/v1/security.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/contract/v1/contract.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/plugin/v1/plugin.pb.cc
    link.c
    uds/ops.c
    host/ops.c
    absent.c
    addr.c
)
if(VEDAM_ENABLE_GRPC OR VEDAM_ENABLE_GRPC_UDS)
    list(APPEND vedam_vta_sources grpc/load.c)
endif()
if(VEDAM_ENABLE_CONNECT)
    list(APPEND vedam_vta_sources connect/listen.c connect/h2.c connect/serve.c connect/ops.c)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NGHTTP2 REQUIRED IMPORTED_TARGET libnghttp2)
    set_target_properties(PkgConfig::NGHTTP2 PROPERTIES IMPORTED_GLOBAL TRUE)
    find_package(OpenSSL REQUIRED)
endif()

set(vedam_grpc_pb
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/system/v1/system.grpc.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/identity/v1/identity.grpc.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/storage/v1/storage.grpc.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/security/v1/security.grpc.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/contract/v1/contract.grpc.pb.cc
    ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/plugin/v1/plugin.grpc.pb.cc
)

if(VEDAM_ENABLE_GRPC OR VEDAM_ENABLE_GRPC_UDS)
    if(VEDAM_GRPC_LINK STREQUAL "static")
        list(APPEND vedam_vta_sources grpc/module.cc grpc/server.cc grpc/client.cc
             grpc/services.cc grpc/services_table.cc grpc/client_table.cc ${vedam_grpc_pb})
    else()
        find_package(gRPC CONFIG QUIET)
        if(NOT gRPC_FOUND)
            find_package(PkgConfig REQUIRED)
            pkg_check_modules(GRPCPP REQUIRED IMPORTED_TARGET GLOBAL grpc++)
            if(NOT TARGET gRPC::grpc++)
                add_library(gRPC::grpc++ ALIAS PkgConfig::GRPCPP)
            endif()
        endif()
        if(TARGET gRPC::grpc++)
            get_target_property(vedam_grpc_imported gRPC::grpc++ IMPORTED)
            if(vedam_grpc_imported)
                set_target_properties(gRPC::grpc++ PROPERTIES IMPORTED_GLOBAL TRUE)
            endif()
        endif()
        add_library(vedam_grpc_module MODULE grpc/module.cc grpc/server.cc grpc/client.cc
            grpc/services.cc grpc/services_table.cc grpc/client_table.cc ${vedam_grpc_pb})
        set_target_properties(vedam_grpc_module PROPERTIES
            OUTPUT_NAME vedam_grpc
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            BUILD_RPATH "${CMAKE_BINARY_DIR}"
            INSTALL_RPATH "$ORIGIN")
        target_include_directories(vedam_grpc_module PRIVATE ${CMAKE_SOURCE_DIR}/include)
        target_compile_options(vedam_grpc_module PRIVATE "-include${VEDAM_CONFIG_HEADER}")
        target_link_libraries(vedam_grpc_module PRIVATE gRPC::grpc++)
        target_link_options(vedam_grpc_module PRIVATE -Wl,--no-undefined)
        add_dependencies(vedam_grpc_module vedam_codegen)
        install(TARGETS vedam_grpc_module LIBRARY DESTINATION lib)
    endif()
endif()

vedam_module(vedam_vta ${vedam_vta_sources})
target_link_libraries(vedam_vta PUBLIC
    vedam_via
    vedam_lock
    vedam_ds
    vedam_util
    vedam_platform
    protobuf::libprotobuf
)
add_dependencies(vedam_vta vedam_codegen)
if(VEDAM_ENABLE_CONNECT)
    target_include_directories(vedam_vta PRIVATE ${NGHTTP2_INCLUDE_DIRS} ${OPENSSL_INCLUDE_DIR})
endif()
