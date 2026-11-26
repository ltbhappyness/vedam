add_test(NAME Layering.Includes
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_layers.py ${CMAKE_SOURCE_DIR}
)
set_tests_properties(Layering.Includes PROPERTIES FIXTURES_REQUIRED vedam_profile_samples)
