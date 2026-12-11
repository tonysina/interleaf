#include <PngToBmpConverter.h>
#include <Print.h>
#include <gtest/gtest.h>
#include <zlib.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
class Output final : public Print {
 public:
  std::vector<uint8_t> bytes;
  size_t write(uint8_t value) override { return write(&value, 1); }
  size_t write(const uint8_t* data, size_t count) override {
    bytes.insert(bytes.end(), data, data + count);
    return count;
  }
};

void be32(std::vector<uint8_t>& out, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

void chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
  be32(out, static_cast<uint32_t>(data.size()));
  const size_t start = out.size();
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), data.begin(), data.end());
  be32(out, static_cast<uint32_t>(crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}

// A 4x2 PNG whose IDAT holds `rowBytes` zero bytes per row after the filter byte.
std::vector<uint8_t> png(uint8_t bitDepth, uint8_t colorType, size_t rowBytes) {
  std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  std::vector<uint8_t> ihdr;
  be32(ihdr, 4);
  be32(ihdr, 2);
  ihdr.insert(ihdr.end(), {bitDepth, colorType, 0, 0, 0});
  chunk(out, "IHDR", ihdr);
  if (colorType == 3) chunk(out, "PLTE", {0, 0, 0, 255, 255, 255});
  const std::vector<uint8_t> raw(2 * (1 + rowBytes), 0);
  std::vector<uint8_t> packed(compressBound(raw.size()));
  uLongf packedSize = packed.size();
  EXPECT_EQ(compress(packed.data(), &packedSize, raw.data(), raw.size()), Z_OK);
  packed.resize(packedSize);
  chunk(out, "IDAT", packed);
  chunk(out, "IEND", {});
  return out;
}

bool convert(const std::vector<uint8_t>& bytes) {
  const auto path =
      std::filesystem::temp_directory_path() /
      (std::string("crosspoint-png-depth-") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
  {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
  HalFile file;
  EXPECT_TRUE(file.open(path.c_str(), "rb"));
  Output bmp;
  const bool ok = PngToBmpConverter::pngFileToBmpStream(file, bmp);
  file.close();
  std::filesystem::remove(path);
  return ok;
}
}  // namespace

// Bit depth 0 used to divide by zero while unpacking a sub-byte row.
TEST(PngBitDepth, RejectsZeroBitDepth) { EXPECT_FALSE(convert(png(0, 0, 0))); }

TEST(PngBitDepth, RejectsDepthsTheSpecForbidsForTheColourType) {
  EXPECT_FALSE(convert(png(16, 3, 8)));  // palette has no 16-bit form
  EXPECT_FALSE(convert(png(4, 2, 6)));   // RGB is 8 or 16 only
  EXPECT_FALSE(convert(png(3, 0, 2)));
}

TEST(PngBitDepth, StillConvertsValidDepths) {
  EXPECT_TRUE(convert(png(1, 0, 1)));
  EXPECT_TRUE(convert(png(8, 0, 4)));
  EXPECT_TRUE(convert(png(2, 3, 1)));
  EXPECT_TRUE(convert(png(8, 2, 12)));
}
