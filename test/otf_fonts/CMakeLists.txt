# TTF/OTF files must be refused; bitmap .cpfont discovery and validation stay.
add_executable(otf_c3 OtfFontTest.cpp ../../src/FontFileValidation.cpp
  ../../lib/EpdFont/SdCardFontRegistry.cpp)
target_compile_features(otf_c3 PRIVATE cxx_std_20)
target_compile_options(otf_c3 PRIVATE -UNDEBUG -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(otf_c3 PRIVATE -fsanitize=address,undefined)
target_include_directories(otf_c3 PRIVATE stubs ../../lib/ScalableFont
  ../scalable_fonts/stubs ../../lib/EpdFont ../../lib/Memory ../../src)
target_compile_definitions(otf_c3 PRIVATE SIMULATOR=1)
add_test(NAME otf_c3 COMMAND otf_c3 ${CMAKE_CURRENT_SOURCE_DIR}/../..
  ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/FontAwesome.otf)

find_program(OTF_NODE node)
if(OTF_NODE)
  add_test(NAME otf_web_filter COMMAND ${OTF_NODE}
    ${CMAKE_CURRENT_SOURCE_DIR}/WebFontFilterTest.js ${CMAKE_CURRENT_SOURCE_DIR}/../../web/pages/fonts.js)
endif()
