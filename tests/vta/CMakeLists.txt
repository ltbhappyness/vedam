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
    LIBS vedam gRPC::grpc++
)
if(VEDAM_ENABLE_H3)
    vedam_test(vedam_vta_h3_test NODE
        SOURCES h3_test.cc h3_client.c
        LIBS vedam PkgConfig::NGTCP2 PkgConfig::NGHTTP3 PkgConfig::NGTCP2_CRYPTO_GNUTLS
            PkgConfig::GNUTLS)
endif()
