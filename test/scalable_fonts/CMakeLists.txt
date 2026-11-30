cmake_minimum_required(VERSION 3.16)
project(ScalableFontTests CXX)
set(CMAKE_CXX_STANDARD 17)

enable_testing()

function(add_scalable_font_sizing_test target expected_ppi)
  add_executable(${target} ScalableFontSizingTest.cpp)
  target_compile_definitions(${target} PRIVATE EXPECTED_PANEL_PPI=${expected_ppi} ${ARGN})
  add_test(NAME ${target} COMMAND ${target})
endfunction()

add_scalable_font_sizing_test(scalable_font_sizing_default 150)
