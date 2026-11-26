vedam_test(vedam_vta_codec_test NODE
    SOURCES legacy_entry.cc legacy_codec.c
    LIBS vedam
)
vedam_test(vedam_vta_http_test NODE
    SOURCES legacy_grpc_read.cc
    LIBS vedam
)
vedam_test(vedam_vta_uds_test NODE
    SOURCES uds_test.cc
    LIBS vedam
)
