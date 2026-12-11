#include <gtest/gtest.h>
class HalDisplay {
 public:
  enum { FAST_REFRESH };
};
#include <Memory.h>

#include "ReaderGrayscale.h"
class DeferredGrayscaleTest : public testing::Test {
 protected:
  void SetUp() override { fakeheap::reset(); }
  void TearDown() override { EXPECT_TRUE(fakeheap::live.empty()); }
};
TEST_F(DeferredGrayscaleTest, BlockingAaBackupFailureCompletesPendingBwPage) {
  GfxRenderer renderer;
  renderer.failBwBackup = true;
  const auto bw = renderer.bw;
  int renderCalls = 0;
  ReaderUtils::renderAntiAliased(renderer, [&] { ++renderCalls; });
  EXPECT_EQ(renderCalls, 0);
  EXPECT_EQ(renderer.events, (std::vector<std::string>{"cleanup"}));
  EXPECT_EQ(renderer.bw, bw);
  EXPECT_EQ(renderer.mode, GfxRenderer::BW);
}

TEST_F(DeferredGrayscaleTest, BlockingAaUploadsBothMasksAndRestoresBwBeforeCleanup) {
  GfxRenderer renderer;
  const auto bw = renderer.bw;
  ReaderUtils::renderAntiAliased(
      renderer, [&] { renderer.clearScreen(renderer.mode == GfxRenderer::GRAYSCALE_LSB ? 0x35 : 0xA9); });
  EXPECT_EQ(renderer.events, (std::vector<std::string>{"gray", "cleanup"}));
  EXPECT_EQ(renderer.lsb, std::vector<uint8_t>(renderer.bw.size(), 0x35));
  EXPECT_EQ(renderer.msb, std::vector<uint8_t>(renderer.bw.size(), 0xA9));
  EXPECT_EQ(renderer.bw, bw);
  EXPECT_EQ(renderer.mode, GfxRenderer::BW);
}
