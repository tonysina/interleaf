add_executable(NoteEditorTest
  NoteEditorTest.cpp
  ${REPO_ROOT}/src/notes/NoteEditor.cpp
  ${REPO_ROOT}/src/notes/NoteFiles.cpp
)

target_include_directories(NoteEditorTest PRIVATE
  stubs
  ${REPO_ROOT}/src
)

target_link_libraries(NoteEditorTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(NoteEditorTest)
