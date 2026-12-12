vedam_test(vedam_vta_codec_test NODE
    SOURCES legacy_entry.cc legacy_codec.c
    LIBS vedam
)
vedam_test(vedam_vta_uds_test NODE
    SOURCES uds_test.cc
    LIBS vedam
)
vedam_test(vedam_vta_init_test NODE
    SOURCES init_test.cc
    LIBS vedam
)
target_compile_definitions(vedam_vta_init_test PRIVATE
    VEDAM_INIT_SAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/samples")

vedam_test(vedam_vta_grpc_test NODE
    SOURCES grpc_test.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/system/v1/system.grpc.pb.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/identity/v1/identity.grpc.pb.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/storage/v1/storage.grpc.pb.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/security/v1/security.grpc.pb.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/contract/v1/contract.grpc.pb.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/plugin/v1/plugin.grpc.pb.cc
    LIBS vedam gRPC::grpc++
)
target_compile_definitions(vedam_vta_grpc_test PRIVATE
    VEDAM_INIT_SAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/samples")
vedam_test(vedam_vta_connect_test NODE
    SOURCES connect_test.cc
    LIBS vedam
)
vedam_test(vedam_vta_tls_test NODE
    SOURCES tls_test.cc
        ${CMAKE_SOURCE_DIR}/include/api/vti/vedam/system/v1/system.grpc.pb.cc
    LIBS vedam gRPC::grpc++
)
