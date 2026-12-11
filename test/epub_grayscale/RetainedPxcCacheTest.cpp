#include <gtest/gtest.h>

#include "lib/Epub/Epub/blocks/ImageBlock.cpp"

bool ImageDecoderFactory::supportsMemorySource(const std::string& path) {
  return path.ends_with(".jpg") || path.ends_with(".png");
}

static ImageToFramebufferDecoder* testDecoder = nullptr;
ImageToFramebufferDecoder* ImageDecoderFactory::getDecoder(const std::string&) { return testDecoder; }

namespace {

std::vector<uint8_t> cache(const int width, const int height, const int seed = 0) {
  std::vector<uint8_t> result(4 + static_cast<size_t>((width + 3) / 4) * height);
  result[0] = width & 255;
  result[1] = width >> 8;
  result[2] = height & 255;
  result[3] = height >> 8;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x)
      result[4 + static_cast<size_t>(y) * ((width + 3) / 4) + x / 4] |= ((x + y * 3 + seed) % 4) << (6 - (x % 4) * 2);
  return result;
}

struct SeedContext {
  int calls = 0;
  std::vector<uint8_t> bytes;
};

bool seedCache(void* context, const char*, const int, const int, const char* destination) {
  auto& seed = *static_cast<SeedContext*>(context);
  ++seed.calls;
  Storage.put(destination, seed.bytes);
  return true;
}

class RetainedPxcCacheTest : public testing::Test {
 protected:
  void SetUp() override {
    ImageBlock::clearSessionRenderFailures();
    ImageBlock::setExtractor(nullptr, nullptr, nullptr);
    testDecoder = nullptr;
    fakeheap::reset(true);
    Storage.reset();
  }

  void TearDown() override {
    ImageBlock::setExtractor(nullptr, nullptr, nullptr);
    ImageBlock::clearSessionRenderFailures();
    EXPECT_TRUE(fakeheap::live.empty());
  }

  static void render(GfxRenderer& renderer, const std::string& path, const int width, const int height) {
    renderer.clearScreen(255);
    ASSERT_TRUE(renderFromCache(renderer, path, 0, 0, width, height));
  }
};

TEST_F(RetainedPxcCacheTest, RegeneratingTheSamePathRendersNewPixels) {
  constexpr int width = 200;
  constexpr int height = 120;
  Storage.put("image_gray_v4.pxc", cache(width, height, 0));
  GfxRenderer renderer(800, 480);
  renderer.orientation = GfxRenderer::LandscapeCounterClockwise;
  render(renderer, "image_gray_v4.pxc", width, height);
  const auto stalePixels = renderer.bw;

  Storage.remove("image_gray_v4.pxc");
  SeedContext seed{.bytes = cache(width, height, 1)};
  ImageBlock::setExtractor(&seed, nullptr, seedCache);
  ImageBlock image("image.jpg", "source.jpg", width, height);
  image.prepareCache(true);
  ASSERT_EQ(seed.calls, 1);

  const size_t bytesBeforeReload = Storage.data("image_gray_v4.pxc").readBytes;
  render(renderer, "image_gray_v4.pxc", width, height);
  EXPECT_NE(renderer.bw, stalePixels);
  EXPECT_EQ(Storage.data("image_gray_v4.pxc").readBytes - bytesBeforeReload,
            4u + static_cast<size_t>((width + 3) / 4) * height);
}

TEST_F(RetainedPxcCacheTest, MonochromePreflightNeverSeedsGrayOptimizerPixels) {
  SeedContext seed{.bytes = cache(20, 20, 1)};
  ImageBlock::setExtractor(&seed, nullptr, seedCache);
  ImageBlock image("image.png", "source.png", 20, 20);
  image.prepareCache(false);
  EXPECT_EQ(seed.calls, 0);
  EXPECT_TRUE(image.needsDecode(false));
  EXPECT_FALSE(Storage.exists("image_mono_v1.pxc"));
  image.prepareCache(true);
  EXPECT_EQ(seed.calls, 1);
  EXPECT_FALSE(image.needsDecode(true));
  EXPECT_TRUE(image.needsDecode(false));
}

TEST_F(RetainedPxcCacheTest, ChangedDimensionsBypassThePreviousPathEntry) {
  Storage.put("image.pxc", cache(200, 120, 0));
  GfxRenderer renderer(800, 480);
  renderer.orientation = GfxRenderer::LandscapeCounterClockwise;
  render(renderer, "image.pxc", 200, 120);

  Storage.put("image.pxc", cache(200, 122, 1));
  const size_t bytesBeforeReload = Storage.data("image.pxc").readBytes;
  render(renderer, "image.pxc", 200, 122);
  EXPECT_EQ(Storage.data("image.pxc").readBytes - bytesBeforeReload, 4u + static_cast<size_t>(200 / 4) * 122);
}

}  // namespace

namespace {
struct SourceDecoder : ImageToFramebufferDecoder {
  bool memory = false;
  int calls = 0;
  bool decodeToFramebuffer(const std::string&, GfxRenderer&, const RenderConfig& config) override {
    ++calls;
    memory = config.sourceData != nullptr;
    if (memory) {
      EXPECT_EQ(config.sourceSize, 8u);
      EXPECT_EQ(config.sourceData[0], 42);
    }
    return true;
  }
  bool getDimensions(const std::string&, ImageDimensions&) const override { return false; }
  const char* getFormatName() const override { return "test"; }
};
struct SourceContext {
  int loaded = 0, extracted = 0;
  bool fail = false;
};
bool extractSource(void* context, const char*, const char* path) {
  ++static_cast<SourceContext*>(context)->extracted;
  Storage.put(path, std::vector<uint8_t>(8, 42));
  return true;
}
HeapByteBuffer loadSource(void* context, const char*, size_t& size) {
  auto& state = *static_cast<SourceContext*>(context);
  ++state.loaded;
  if (state.fail) return {};
  auto source = makeHeapByteBufferNoThrow(8);
  if (source) {
    memset(source.get(), 42, 8);
    size = 8;
  }
  return source;
}
}  // namespace
TEST_F(RetainedPxcCacheTest, PreparedImageDecodesFromItsExtractedFile) {
  SourceContext context;
  context.fail = true;
  SourceDecoder decoder;
  testDecoder = &decoder;
  ImageBlock::setExtractor(&context, extractSource, nullptr, loadSource);
  ImageBlock block("source.png", "chapter/image.png", 20, 20);
  block.prepareCache(true);
  GfxRenderer renderer;
  EXPECT_EQ(context.extracted, 1);
  block.render(renderer, 0, 0, true);
  EXPECT_EQ(context.loaded, 0);
  EXPECT_EQ(context.extracted, 1);
  EXPECT_FALSE(decoder.memory);
  EXPECT_EQ(decoder.calls, 1);
}
