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
if(VEDAM_ENABLE_CONNECT OR VEDAM_ENABLE_H3)
    list(APPEND vedam_vta_sources connect/serve.c)
endif()
if(VEDAM_ENABLE_CONNECT)
    list(APPEND vedam_vta_sources connect/listen.c connect/h2.c connect/h1.c connect/ops.c)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NGHTTP2 REQUIRED IMPORTED_TARGET libnghttp2)
    set_target_properties(PkgConfig::NGHTTP2 PROPERTIES IMPORTED_GLOBAL TRUE)
    find_package(OpenSSL REQUIRED)
endif()
if(VEDAM_ENABLE_H3)
    list(APPEND vedam_vta_sources connect/h3.c)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NGTCP2 REQUIRED IMPORTED_TARGET libngtcp2)
    pkg_check_modules(NGHTTP3 REQUIRED IMPORTED_TARGET libnghttp3)
    pkg_check_modules(NGTCP2_CRYPTO_GNUTLS REQUIRED IMPORTED_TARGET libngtcp2_crypto_gnutls)
    pkg_check_modules(GNUTLS REQUIRED IMPORTED_TARGET gnutls)
    set_target_properties(PkgConfig::NGTCP2 PROPERTIES IMPORTED_GLOBAL TRUE)
    set_target_properties(PkgConfig::NGHTTP3 PROPERTIES IMPORTED_GLOBAL TRUE)
    set_target_properties(PkgConfig::NGTCP2_CRYPTO_GNUTLS PROPERTIES IMPORTED_GLOBAL TRUE)
    set_target_properties(PkgConfig::GNUTLS PROPERTIES IMPORTED_GLOBAL TRUE)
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
    list(APPEND vedam_vta_sources grpc/server.cc grpc/client.cc grpc/services.cc
         grpc/services_table.cc grpc/client_table.cc ${vedam_grpc_pb})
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
if(VEDAM_ENABLE_H3)
    target_include_directories(vedam_vta PRIVATE ${NGTCP2_INCLUDE_DIRS} ${NGHTTP3_INCLUDE_DIRS}
        ${NGTCP2_CRYPTO_GNUTLS_INCLUDE_DIRS} ${GNUTLS_INCLUDE_DIRS})
endif()
if(VEDAM_ENABLE_GRPC OR VEDAM_ENABLE_GRPC_UDS)
    target_link_libraries(vedam_vta PRIVATE gRPC::grpc++)
endif()
