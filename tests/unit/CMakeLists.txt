find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(faceid_unit_tests
  test_protocol.cpp
  test_embedding.cpp
  test_core.cpp
)
target_include_directories(faceid_unit_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/libfaceid)
target_compile_definitions(faceid_unit_tests PRIVATE FACEID_TEST_MODEL_DIR="${PROJECT_SOURCE_DIR}/models")
target_link_libraries(faceid_unit_tests PRIVATE libfaceid faceid_settings GTest::gtest_main)
gtest_discover_tests(faceid_unit_tests)
