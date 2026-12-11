#include <DictHtmlRenderer.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <new>
#include <string>

namespace {
bool trackAllocations = false;
size_t largestAllocation = 0;
}  // namespace

// Records the largest block render() asks for: on the X3 a large contiguous block can fail and abort.
void* operator new(std::size_t size) {
  if (trackAllocations && size > largestAllocation) largestAllocation = size;
  if (void* p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

TEST(DictHtmlRenderer, DeepUnclosedNestingKeepsTheTagStackSmall) {
  std::string html;
  for (int i = 0; i < 1000; ++i) html += "<p>";
  html += "deep <b>word</b>";
  DictHtmlRenderer renderer;
  trackAllocations = true;
  const auto& spans = renderer.render(html.data(), static_cast<int>(html.size()));
  trackAllocations = false;
  EXPECT_LT(largestAllocation, 8u * 1024);
  std::string text;
  for (const auto& span : spans) text += span.text;
  EXPECT_NE(text.find("deep"), std::string::npos);
  EXPECT_NE(text.find("word"), std::string::npos);
}

TEST(DictHtmlRenderer, FormattingStillWorksAfterDeepNesting) {
  std::string html;
  for (int i = 0; i < 100; ++i) html += "<span>";
  html += "x";
  for (int i = 0; i < 100; ++i) html += "</span>";
  html += "<b>bold</b> plain";
  DictHtmlRenderer renderer;
  const auto& spans = renderer.render(html.data(), static_cast<int>(html.size()));
  bool sawBold = false, sawPlain = false;
  for (const auto& span : spans) {
    if (std::string(span.text) == "bold") sawBold = span.bold;
    if (std::string(span.text).find("plain") != std::string::npos) sawPlain = !span.bold;
  }
  EXPECT_TRUE(sawBold);
  EXPECT_TRUE(sawPlain);
}
