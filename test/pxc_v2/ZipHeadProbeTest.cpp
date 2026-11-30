#include <ZipFile.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <zlib.h>

#include <cstdint>
#include <string>
#include <vector>

// readFileToStream(headBytes): a probe that stops inside the head needs no 32 KB inflate window,
// and a sink that wants more still gets every byte exactly once.
namespace {

void putLe16(std::vector<uint8_t>& out, const uint16_t value) {
  out.push_back(static_cast<uint8_t>(value));
  out.push_back(static_cast<uint8_t>(value >> 8));
}

void putLe32(std::vector<uint8_t>& out, const uint32_t value) {
  for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<uint8_t>(value >> shift));
}

std::vector<uint8_t> rawDeflate(const std::string& data) {
  z_stream stream{};
  EXPECT_EQ(deflateInit2(&stream, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY), Z_OK);
  std::vector<uint8_t> out(deflateBound(&stream, data.size()));
  stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
  stream.avail_in = static_cast<uInt>(data.size());
  stream.next_out = out.data();
  stream.avail_out = static_cast<uInt>(out.size());
  EXPECT_EQ(deflate(&stream, Z_FINISH), Z_STREAM_END);
  out.resize(stream.total_out);
  deflateEnd(&stream);
  return out;
}

// One deflated member; ZipFile reports the CRC field as-is.
std::vector<uint8_t> buildDeflatedZip(const std::string& name, const std::string& data) {
  const auto packed = rawDeflate(data);
  std::vector<uint8_t> out;
  putLe32(out, 0x04034b50);
  putLe16(out, 20);
  putLe16(out, 0);
  putLe16(out, 8);  // deflated
  putLe32(out, 0);  // time, date
  putLe32(out, 0);  // crc
  putLe32(out, static_cast<uint32_t>(packed.size()));
  putLe32(out, static_cast<uint32_t>(data.size()));
  putLe16(out, static_cast<uint16_t>(name.size()));
  putLe16(out, 0);
  out.insert(out.end(), name.begin(), name.end());
  out.insert(out.end(), packed.begin(), packed.end());
  const auto centralOffset = static_cast<uint32_t>(out.size());
  putLe32(out, 0x02014b50);
  putLe16(out, 20);
  putLe16(out, 20);
  putLe16(out, 0);
  putLe16(out, 8);
  putLe32(out, 0);
  putLe32(out, 0);
  putLe32(out, static_cast<uint32_t>(packed.size()));
  putLe32(out, static_cast<uint32_t>(data.size()));
  putLe16(out, static_cast<uint16_t>(name.size()));
  putLe32(out, 0);  // extra, comment
  putLe32(out, 0);  // disk, internal attributes
  putLe32(out, 0);  // external attributes
  putLe32(out, 0);  // local header offset
  out.insert(out.end(), name.begin(), name.end());
  const auto centralSize = static_cast<uint32_t>(out.size()) - centralOffset;
  putLe32(out, 0x06054b50);
  putLe32(out, 0);
  putLe16(out, 1);
  putLe16(out, 1);
  putLe32(out, centralSize);
  putLe32(out, centralOffset);
  putLe16(out, 0);
  return out;
}

// Back-references across the whole member, so a wrong window or skip shows in the bytes.
std::string makeData(const size_t size) {
  std::string data;
  uint32_t state = 7;
  while (data.size() < size) {
    state = state * 1103515245u + 12345u;
    if (data.size() > 64 && (state >> 16) % 3 == 0) {
      const size_t from = (state >> 4) % data.size();
      data += data.substr(from, 40);
    } else {
      data.push_back(static_cast<char>('a' + (state >> 24) % 26));
    }
  }
  data.resize(size);
  return data;
}

struct LimitedOutput : Print {
  std::string bytes;
  size_t limit = SIZE_MAX;
  size_t write(uint8_t value) override { return write(&value, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    const size_t taken = std::min(size, limit - bytes.size());
    bytes.append(reinterpret_cast<const char*>(data), taken);
    return taken;
  }
};

class ZipHeadProbe : public testing::Test {
 protected:
  void SetUp() override {
    fakeheap::reset(false);
    Storage.reset();
  }
  void TearDown() override { EXPECT_TRUE(fakeheap::live.empty()); }
  const std::string path = "/head.epub";
};

TEST_F(ZipHeadProbe, ProbeStoppingInHeadNeedsNoWindow) {
  const auto data = makeData(60000);
  Storage.put(path, buildDeflatedZip("images/a.jpeg", data));
  fakeheap::internal.largest = 20000;  // the 32 KB window cannot be allocated
  LimitedOutput out;
  out.limit = 300;
  EXPECT_TRUE(ZipFile(path).readFileToStream("images/a.jpeg", out, 1024, true, ZipFile::PROBE_HEAD_BYTES));
  EXPECT_EQ(out.bytes, data.substr(0, 300));
}

TEST_F(ZipHeadProbe, SinkPastHeadGetsEveryByteOnce) {
  const auto data = makeData(60000);
  Storage.put(path, buildDeflatedZip("images/a.jpeg", data));
  for (const size_t limit : {size_t{5000}, SIZE_MAX}) {
    LimitedOutput out;
    out.limit = limit;
    EXPECT_TRUE(ZipFile(path).readFileToStream("images/a.jpeg", out, 1024, true, ZipFile::PROBE_HEAD_BYTES));
    EXPECT_EQ(out.bytes, data.substr(0, limit));
  }
}

TEST_F(ZipHeadProbe, MemberSmallerThanHeadFitsWithoutWindow) {
  const auto data = makeData(3000);
  Storage.put(path, buildDeflatedZip("images/b.jpeg", data));
  fakeheap::internal.largest = 20000;
  LimitedOutput out;
  EXPECT_TRUE(ZipFile(path).readFileToStream("images/b.jpeg", out, 1024, true, ZipFile::PROBE_HEAD_BYTES));
  EXPECT_EQ(out.bytes, data);
}

}  // namespace
