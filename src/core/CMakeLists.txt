vedam_module(vedam_core core.c log_helper.c init_params.c)
target_link_libraries(vedam_core PUBLIC
    vedam_va
    vedam_vta
    vedam_via
    vedam_lib
    vedam_lock
    vedam_events
    vedam_ds
    vedam_util
    vedam_platform
    vedam_params
)
add_dependencies(vedam_core vedam_codegen)
