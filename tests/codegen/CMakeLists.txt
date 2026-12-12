add_test(NAME Codegen.Check
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/codegen/generate.py
            --root ${CMAKE_SOURCE_DIR} --check --grpc
)
set_tests_properties(Codegen.Check PROPERTIES FIXTURES_REQUIRED vedam_profile_samples)
