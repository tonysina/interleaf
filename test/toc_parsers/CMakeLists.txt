find_package(EXPAT REQUIRED)
add_executable(TocParsersTest TocParsersTest.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/TocNcxParser.cpp
  ${REPO_ROOT}/lib/Epub/Epub/parsers/TocNavParser.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp)
# Own stubs first: they replace content_opf_parser's BookMetadataCache stub.
target_include_directories(TocParsersTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/test/content_opf_parser/stubs
  ${REPO_ROOT}/lib/Epub/Epub/parsers
  ${REPO_ROOT}/lib/XmlParserUtils
  ${REPO_ROOT}/lib/Utf8)
target_link_libraries(TocParsersTest PRIVATE crosspoint_test_common EXPAT::EXPAT GTest::gtest_main)
gtest_discover_tests(TocParsersTest)
