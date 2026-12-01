add_executable(NoteEditorTest
  NoteEditorTest.cpp
  KeyLayoutTest.cpp
  NoteEditorModesTest.cpp
  ${REPO_ROOT}/src/notes/NoteEditor.cpp
  ${REPO_ROOT}/src/notes/EditHistory.cpp
  ${REPO_ROOT}/src/notes/KeyLayout.cpp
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

target_compile_definitions(NoteEditorTest PRIVATE INTERLEAF_REPO_ROOT="${REPO_ROOT}")

gtest_discover_tests(NoteEditorTest)

add_executable(NoteSaveTest
  NoteSaveTest.cpp
  ${REPO_ROOT}/src/notes/NoteFiles.cpp
)

target_include_directories(NoteSaveTest PRIVATE
  save_stubs
  stubs
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/FsHelpers
)

target_link_libraries(NoteSaveTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(NoteSaveTest)
