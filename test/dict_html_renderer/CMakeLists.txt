find_package(EXPAT REQUIRED)
add_executable(DictHtmlRendererTest DictHtmlRendererTest.cpp ${REPO_ROOT}/lib/DictHtmlRenderer/DictHtmlRenderer.cpp)
target_include_directories(DictHtmlRendererTest PRIVATE
  ${REPO_ROOT}/test/dictionary_lookup/stubs
  ${REPO_ROOT}/lib/DictHtmlRenderer)
target_link_libraries(DictHtmlRendererTest PRIVATE crosspoint_test_common EXPAT::EXPAT GTest::gtest_main)
gtest_discover_tests(DictHtmlRendererTest)
