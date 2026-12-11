vedam_module(vedam_via
    classes.c
    dispatch.c
    meta.c
    row.c
    verb.c
    verb_rules.c
    contract.c
    identity.c
    plugin.c
    security.c
    storage.c
    system.c
)
target_link_libraries(vedam_via PUBLIC vedam_lib vedam_lock vedam_ds vedam_util vedam_platform)
add_dependencies(vedam_via vedam_codegen)
