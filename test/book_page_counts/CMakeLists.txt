add_executable(BookPageCountsTest BookPageCountsTest.cpp ${REPO_ROOT}/lib/uzlib/src/uzlib_checksums.c)
target_link_libraries(BookPageCountsTest PRIVATE crosspoint_test_common GTest::gtest_main)
target_include_directories(BookPageCountsTest PRIVATE ${REPO_ROOT}/lib/Memory ${REPO_ROOT}/lib/Epub ${REPO_ROOT}/lib/uzlib/src)
gtest_discover_tests(BookPageCountsTest)
