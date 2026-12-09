add_executable(KeyboardRadioPolicyTest
  KeyboardRadioPolicyTest.cpp
)

target_include_directories(KeyboardRadioPolicyTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Memory
)

target_link_libraries(KeyboardRadioPolicyTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(KeyboardRadioPolicyTest)
