// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "puffin/src/include/puffin/utils.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "puffin/file_stream.h"
#include "puffin/memory_stream.h"
#include "puffin/src/include/puffin/common.h"
#include "puffin/src/include/puffin/stream.h"
#include "puffin/src/unittest_common.h"

using std::string;
using std::vector;

namespace puffin {

namespace {
const uint8_t kZipEntries[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x02, 0x00, 0x08, 0x00, 0xfc, 0x88,
    0x28, 0x4c, 0xcb, 0x86, 0xe1, 0x80, 0x06, 0x00, 0x00, 0x00, 0x09, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x1c, 0x00, 0x31, 0x55, 0x54, 0x09, 0x00, 0x03,
    0xec, 0x15, 0x54, 0x5a, 0x49, 0x10, 0x54, 0x5a, 0x75, 0x78, 0x0b, 0x00,
    0x01, 0x04, 0x8f, 0x66, 0x05, 0x00, 0x04, 0x88, 0x13, 0x00, 0x00, 0x33,
    0x34, 0x84, 0x00, 0x2e, 0x00, 0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x02,
    0x00, 0x08, 0x00, 0x01, 0x89, 0x28, 0x4c, 0xe0, 0xe8, 0x6f, 0x6d, 0x06,
    0x00, 0x00, 0x00, 0x0b, 0x00, 0x00, 0x00, 0x01, 0x00, 0x1c, 0x00, 0x32,
    0x55, 0x54, 0x09, 0x00, 0x03, 0xf1, 0x15, 0x54, 0x5a, 0x38, 0x10, 0x54,
    0x5a, 0x75, 0x78, 0x0b, 0x00, 0x01, 0x04, 0x8f, 0x66, 0x05, 0x00, 0x04,
    0x88, 0x13, 0x00, 0x00, 0x33, 0x32, 0x82, 0x01, 0x2e, 0x00};

// (echo "666666" > 2 && zip -fd test.zip 2 &&
//  cat test.zip | hexdump -v -e '10/1 "0x%02x, " "\n"')
const uint8_t kZipEntryWithDataDescriptor[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x08, 0x00, 0x08, 0x00, 0x0b, 0x74,
    0x2b, 0x4c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x1c, 0x00, 0x32, 0x55, 0x54, 0x09, 0x00, 0x03,
    0xf5, 0xe5, 0x57, 0x5a, 0xf2, 0xe5, 0x57, 0x5a, 0x75, 0x78, 0x0b, 0x00,
    0x01, 0x04, 0x8f, 0x66, 0x05, 0x00, 0x04, 0x88, 0x13, 0x00, 0x00, 0x33,
    0x33, 0x03, 0x01, 0x2e, 0x00, 0x50, 0x4b, 0x07, 0x08, 0xb4, 0xa0, 0xf2,
    0x36, 0x06, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x50, 0x4b, 0x03,
    0x04, 0x14, 0x00, 0x08, 0x00, 0x08, 0x00, 0x0b, 0x74, 0x2b, 0x4c, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x1c, 0x00, 0x32, 0x55, 0x54, 0x09, 0x00, 0x03, 0xf5, 0xe5, 0x57,
    0x5a, 0xf2, 0xe5, 0x57, 0x5a, 0x75, 0x78, 0x0b, 0x00, 0x01, 0x04, 0x8f,
    0x66, 0x05, 0x00, 0x04, 0x88, 0x13, 0x00, 0x00, 0x33, 0x33, 0x03, 0x01,
    0x2e, 0x00, 0xb4, 0xa0, 0xf2, 0x36, 0x06, 0x00, 0x00, 0x00, 0x07, 0x00,
    0x00, 0x00};

void CheckFindPuffLocation(const Buffer& compressed,
                           const vector<BitExtent>& deflates,
                           const vector<ByteExtent>& expected_puffs,
                           uint64_t expected_puff_size) {
  auto src = MemoryStream::CreateForRead(compressed);
  vector<ByteExtent> puffs;
  uint64_t puff_size;
  ASSERT_TRUE(FindPuffLocations(src, deflates, &puffs, &puff_size));
  EXPECT_EQ(puffs, expected_puffs);
  EXPECT_EQ(puff_size, expected_puff_size);
}

// Returns success if `FindPuffLocations()` returns false and leaves `puffs`
// and `out_puff_size` unchanged.
testing::AssertionResult FailsWithoutSideEffects(
    const UniqueStreamPtr& src,
    const vector<BitExtent>& deflates,
    std::optional<uint64_t> max_puff_size = std::nullopt) {
  const vector<ByteExtent> sentinel_puffs = {{1, 2}};
  static constexpr uint64_t kSentinelPuffSize = 123;
  vector<ByteExtent> puffs = sentinel_puffs;
  uint64_t puff_size = kSentinelPuffSize;
  if (FindPuffLocations(src, deflates, &puffs, &puff_size, max_puff_size)) {
    return testing::AssertionFailure()
           << "FindPuffLocations unexpectedly succeeded (puff_size="
           << puff_size << ", puffs.size()=" << puffs.size() << ")";
  }
  if (puffs != sentinel_puffs) {
    return testing::AssertionFailure()
           << "FindPuffLocations modified `puffs` on failure (size "
           << puffs.size() << " != " << sentinel_puffs.size() << ")";
  }
  if (puff_size != kSentinelPuffSize) {
    return testing::AssertionFailure()
           << "FindPuffLocations modified `out_puff_size` on failure ("
           << puff_size << " != " << kSentinelPuffSize << ")";
  }
  return testing::AssertionSuccess();
}

// Fake `StreamInterface` that reports `size` without allocating full storage.
// `Read()` serves `prefix` bytes and returns false past `prefix.size()`.
class FakeSizedStream : public StreamInterface {
 public:
  explicit FakeSizedStream(uint64_t size, Buffer prefix = {})
      : size_(size), prefix_(std::move(prefix)) {}

  FakeSizedStream(const FakeSizedStream&) = delete;
  FakeSizedStream& operator=(const FakeSizedStream&) = delete;
  ~FakeSizedStream() override = default;

  // StreamInterface:
  bool GetSize(uint64_t* size) override {
    *size = size_;
    return true;
  }
  bool GetOffset(uint64_t* offset) override {
    *offset = offset_;
    return true;
  }
  bool Seek(uint64_t offset) override {
    if (offset > size_) {
      return false;
    }
    offset_ = offset;
    return true;
  }
  bool Read(void* buffer, size_t length) override {
    ++read_calls_;
    if (offset_ > prefix_.size() || length > prefix_.size() - offset_) {
      return false;
    }
    if (length > 0) {
      std::memcpy(buffer, prefix_.data() + offset_, length);
    }
    offset_ += length;
    return true;
  }
  bool Write(const void* /*buffer*/, size_t /*length*/) override {
    return false;
  }
  bool Close() override { return true; }

  size_t read_calls() const { return read_calls_; }

 private:
  uint64_t size_;
  Buffer prefix_;
  uint64_t offset_ = 0;
  size_t read_calls_ = 0;
};

}  // namespace

// Test Simple Puffing of the source.
TEST(UtilsTest, FindPuffLocations1Test) {
  CheckFindPuffLocation(kDeflatesSample1, kSubblockDeflateExtentsSample1,
                        kPuffExtentsSample1, kPuffsSample1.size());
}

TEST(UtilsTest, FindPuffLocations2Test) {
  CheckFindPuffLocation(kDeflatesSample2, kSubblockDeflateExtentsSample2,
                        kPuffExtentsSample2, kPuffsSample2.size());
}

TEST(UtilsTest, FindPuffLocationsAppendsToExistingPuffsTest) {
  vector<ByteExtent> puffs = {{1, 2}};
  uint64_t puff_size = 0;
  auto src = MemoryStream::CreateForRead(kDeflatesSample1);
  ASSERT_TRUE(FindPuffLocations(src, kSubblockDeflateExtentsSample1, &puffs,
                                &puff_size));
  vector<ByteExtent> expected = {{1, 2}};
  expected.insert(expected.end(), kPuffExtentsSample1.begin(),
                  kPuffExtentsSample1.end());
  EXPECT_EQ(puffs, expected);
  EXPECT_EQ(puff_size, kPuffsSample1.size());
}

TEST(UtilsTest, FindPuffLocationsMaxPuffSizeRealSamplesTest) {
  vector<ByteExtent> puffs;
  uint64_t puff_size = 0;
  auto src = MemoryStream::CreateForRead(kDeflatesSample1);
  ASSERT_TRUE(FindPuffLocations(src, kSubblockDeflateExtentsSample1, &puffs,
                                &puff_size, kPuffsSample1.size()));
  EXPECT_EQ(puffs, kPuffExtentsSample1);
  EXPECT_EQ(puff_size, kPuffsSample1.size());

  EXPECT_TRUE(FailsWithoutSideEffects(src, kSubblockDeflateExtentsSample1,
                                      kPuffsSample1.size() - 1));
}

TEST(UtilsTest, FindPuffLocationsStopsReadingOnBudgetExceededTest) {
  {
    auto fake = std::make_unique<FakeSizedStream>(kDeflatesSample1.size(),
                                                  kDeflatesSample1);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    // Cap `18` allows `8` raw bytes plus `10` puff bytes, stopping inside
    // extent 0 (`11` puff bytes) without reading extents 1 or 2.
    EXPECT_TRUE(
        FailsWithoutSideEffects(stream, kSubblockDeflateExtentsSample1, 18));
    EXPECT_EQ(fake_ptr->read_calls(), 1u);
  }

  {
    auto fake = std::make_unique<FakeSizedStream>(kDeflatesSample1.size(),
                                                  kDeflatesSample1);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    // Cap `23` allows `8` raw bytes, extent 0 (`11`), and `4` puff bytes,
    // stopping inside extent 1 (`5` puff bytes) without reading extent 2.
    EXPECT_TRUE(
        FailsWithoutSideEffects(stream, kSubblockDeflateExtentsSample1, 23));
    EXPECT_EQ(fake_ptr->read_calls(), 2u);
  }
}

TEST(UtilsTest, FindPuffLocationsMaxPuffSizeGapsAndTailTest) {
  // Same data as `kGapDeflates` in puffin_unittest.cc plus two trailing raw
  // bytes, so the puffed size is `kGapPuffs.size()` (96) + 2 = 98. It has
  // touching extents, gaps, and a zero-length extent.
  const Buffer gap_deflates = {
      0x62, 0x04, 0x88, 0x11, 0x50, 0x8C, 0x80, 0xC5, 0x08, 0xB8, 0x18, 0x01,
      0x62, 0x04, 0xFC, 0x8B, 0x11, 0x20, 0x46, 0xC0, 0xBF, 0x18, 0x01, 0x8B,
      0x11, 0xB0, 0x18, 0x01, 0xFF, 0x62, 0x04, 0xFC, 0xAA, 0xBB};
  const vector<BitExtent> gap_extents = {
      {0, 18},   {18, 18},  {37, 18},  {57, 18},  {75, 0},   {78, 18}, {96, 18},
      {122, 18}, {140, 18}, {166, 18}, {186, 18}, {206, 18}, {232, 18}};
  const vector<ByteExtent> expected_puffs = {
      {0, 7},  {7, 7},  {15, 7}, {24, 7}, {31, 0}, {32, 7}, {39, 7},
      {48, 7}, {55, 7}, {64, 7}, {72, 7}, {80, 7}, {88, 7}};
  static constexpr uint64_t kExpectedFinalSize = 98;

  vector<ByteExtent> puffs;
  uint64_t puff_size = 0;
  auto src = MemoryStream::CreateForRead(gap_deflates);
  ASSERT_TRUE(FindPuffLocations(src, gap_extents, &puffs, &puff_size,
                                kExpectedFinalSize));
  EXPECT_EQ(puffs, expected_puffs);
  EXPECT_EQ(puff_size, kExpectedFinalSize);

  EXPECT_TRUE(
      FailsWithoutSideEffects(src, gap_extents, kExpectedFinalSize - 1));

  // Verify early-abort puff budget deduction (`total_raw_bytes` = 14,
  // 7 puff bytes per non-zero extent) stops reading mid-scan.
  {
    auto fake =
        std::make_unique<FakeSizedStream>(gap_deflates.size(), gap_deflates);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, gap_extents, 20));
    EXPECT_EQ(fake_ptr->read_calls(), 1u);
  }
  {
    auto fake =
        std::make_unique<FakeSizedStream>(gap_deflates.size(), gap_deflates);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, gap_extents, 27));
    EXPECT_EQ(fake_ptr->read_calls(), 2u);
  }
}

TEST(UtilsTest, FindPuffLocationsShrinkingDeflateWithRawPrefixSuffixTest) {
  // Fixed-Huffman deflate encoding 127 x 0xFF: 3 header bits + 127 * 9 ones +
  // 7 EOB zero bits = 1153 bits (145 bytes) -> 133 puff bytes.
  Buffer stream_data = {0x10, 0x20, 0x30, 0x40};  // 4-byte raw prefix.
  stream_data.push_back(0xFB);
  stream_data.insert(stream_data.end(), 142, 0xFF);
  stream_data.push_back(0x03);
  stream_data.push_back(0x00);
  stream_data.insert(stream_data.end(), {0x50, 0x60, 0x70, 0x80});  // Suffix.

  const vector<BitExtent> deflates = {{32, 1153}};
  // Raw prefix (4) + partial/trailing bytes (153 - 148 = 5) + puff (133) = 142.
  static constexpr uint64_t kFinalSize = 142;

  auto src = MemoryStream::CreateForRead(stream_data);
  vector<ByteExtent> puffs;
  uint64_t puff_size = 0;
  ASSERT_TRUE(FindPuffLocations(src, deflates, &puffs, &puff_size, kFinalSize));
  EXPECT_EQ(puff_size, kFinalSize);
  EXPECT_EQ(puffs, (vector<ByteExtent>{{4, 133}}));

  // Intermediate cap below `stream_data.size()` (153) but >= `kFinalSize` (142)
  // succeeds.
  puffs.clear();
  puff_size = 0;
  ASSERT_TRUE(FindPuffLocations(src, deflates, &puffs, &puff_size, 145));
  EXPECT_EQ(puff_size, kFinalSize);
  EXPECT_EQ(puffs, (vector<ByteExtent>{{4, 133}}));

  EXPECT_TRUE(FailsWithoutSideEffects(src, deflates, kFinalSize - 1));
}

TEST(UtilsTest, FindPuffLocationsOversizedFakeStreamRejectsBeforeReadingTest) {
  // Arbitrary 2 GiB - 1 cap to test 64-bit bounds without reading the stream.
  static constexpr uint64_t kMaxPuffSize = uint64_t{0x7FFFFFFF};
  static constexpr uint64_t kTwoGiB = uint64_t{1} << 31;
  static constexpr uint64_t kFourGiBPlus4KiB = (uint64_t{1} << 32) + 4096;

  for (uint64_t size : {kTwoGiB, kFourGiBPlus4KiB}) {
    auto fake = std::make_unique<FakeSizedStream>(size);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {}, kMaxPuffSize));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  // Non-empty deflate where raw bytes alone exceed cap aborts in the first
  // pass.
  {
    auto fake = std::make_unique<FakeSizedStream>(kFourGiBPlus4KiB);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{0, 16}}, kMaxPuffSize));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  // Single deflate extent covering an oversized stream (`total_raw_bytes == 0`)
  // rejects before allocating or reading `plan.read_size`.
  {
    auto fake = std::make_unique<FakeSizedStream>(kFourGiBPlus4KiB);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{0, kFourGiBPlus4KiB * 8}},
                                        kMaxPuffSize));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }
}

TEST(UtilsTest, FindPuffLocationsExactMaxPuffSizeWithoutDeflatesTest) {
  static constexpr uint64_t kMaxPuffSize = uint64_t{0x7FFFFFFF};
  auto fake = std::make_unique<FakeSizedStream>(kMaxPuffSize);
  auto* fake_ptr = fake.get();
  UniqueStreamPtr stream(std::move(fake));
  vector<ByteExtent> puffs;
  uint64_t puff_size = 0;
  EXPECT_TRUE(FindPuffLocations(stream, {}, &puffs, &puff_size, kMaxPuffSize));
  EXPECT_TRUE(puffs.empty());
  EXPECT_EQ(puff_size, kMaxPuffSize);
  EXPECT_EQ(fake_ptr->read_calls(), 0u);
}

TEST(UtilsTest, FindPuffLocationsReadSizeBudgetRejectionSub4GiBTest) {
  // Pass 1 rejects when extent 0 is small and extent 1 exceeds
  // `2 * total_puff_budget + 2`, before reading any extent (`read_calls() ==
  // 0`).
  {
    auto fake = std::make_unique<FakeSizedStream>(23);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{0, 18}, {18, 166}}, 9));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  // Pass 2 rejects before reading extent 1 when extent 0 consumes enough puff
  // budget that extent 1 passes Pass 1 (`11 <= 2 * 9 + 2`) but exceeds the
  // shrunk Pass 2 budget (`11 > 2 * 2 + 2`).
  {
    const Buffer first_deflate_prefix = {0x62, 0x04, 0x88};
    auto fake = std::make_unique<FakeSizedStream>(13, first_deflate_prefix);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{0, 18}, {18, 80}}, 10));
    EXPECT_EQ(fake_ptr->read_calls(), 1u);
  }
}

TEST(UtilsTest, FindPuffLocationsZeroMaxPuffSizeTest) {
  // Zero limit allows only a zero-byte puffed stream (not unlimited).
  const Buffer empty_buf;
  auto empty_stream = MemoryStream::CreateForRead(empty_buf);
  vector<ByteExtent> puffs;
  uint64_t puff_size = 99;
  EXPECT_TRUE(FindPuffLocations(empty_stream, {}, &puffs, &puff_size, 0));
  EXPECT_TRUE(puffs.empty());
  EXPECT_EQ(puff_size, 0u);

  const Buffer one_byte_buf = {0x42};
  auto one_byte = MemoryStream::CreateForRead(one_byte_buf);
  EXPECT_TRUE(FailsWithoutSideEffects(one_byte, {}, 0));

  // A 2-byte empty deflate passes `MaxReadSizeForPuffBudget(0) == 2` and reads
  // once, then fails inside `BufferPuffWriter` when emitting block metadata.
  const Buffer empty_fixed_deflate = {0x03, 0x00};
  auto fake = std::make_unique<FakeSizedStream>(empty_fixed_deflate.size(),
                                                empty_fixed_deflate);
  auto* fake_ptr = fake.get();
  UniqueStreamPtr empty_deflate_stream(std::move(fake));
  EXPECT_TRUE(FailsWithoutSideEffects(empty_deflate_stream, {{0, 16}}, 0));
  EXPECT_EQ(fake_ptr->read_calls(), 1u);
}

TEST(UtilsTest, FindPuffLocationsNoLimitAboveInt64MaxTest) {
  // Unbounded mode supports sizes above `INT64_MAX` without signed overflow,
  // both with no deflates and with a real leading deflate extent.
  static constexpr uint64_t kAboveInt64Max =
      static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 100;

  {
    auto fake = std::make_unique<FakeSizedStream>(kAboveInt64Max);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    vector<ByteExtent> puffs;
    uint64_t puff_size = 0;
    EXPECT_TRUE(
        FindPuffLocations(stream, {}, &puffs, &puff_size, std::nullopt));
    EXPECT_EQ(puff_size, kAboveInt64Max);
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  {
    auto fake =
        std::make_unique<FakeSizedStream>(kAboveInt64Max, kDeflatesSample1);
    UniqueStreamPtr stream(std::move(fake));
    vector<ByteExtent> puffs;
    uint64_t puff_size = 0;
    ASSERT_TRUE(FindPuffLocations(stream, kSubblockDeflateExtentsSample1,
                                  &puffs, &puff_size, std::nullopt));
    EXPECT_EQ(puffs, kPuffExtentsSample1);
    EXPECT_EQ(puff_size,
              kAboveInt64Max - kDeflatesSample1.size() + kPuffsSample1.size());
  }

  // `max_puff_size` above `UINT64_MAX / 2` saturates `MaxReadSizeForPuffBudget`
  // without 64-bit multiplication overflow. `kDeflatesSample1` has 8 raw bytes,
  // so the puff budget is exactly `INT64_MAX`, where an unchecked
  // `budget * 2 + 2` wraps to 0.
  {
    static constexpr uint64_t kSaturatingMaxPuffSize =
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 8;
    auto stream = MemoryStream::CreateForRead(kDeflatesSample1);
    vector<ByteExtent> puffs;
    uint64_t puff_size = 0;
    ASSERT_TRUE(FindPuffLocations(stream, kSubblockDeflateExtentsSample1,
                                  &puffs, &puff_size, kSaturatingMaxPuffSize));
    EXPECT_EQ(puffs, kPuffExtentsSample1);
    EXPECT_EQ(puff_size, kPuffsSample1.size());
  }
}

TEST(UtilsTest, FindPuffLocationsRejectsInvalidExtentsTest) {
  {
    auto fake = std::make_unique<FakeSizedStream>(100);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{16, 50}, {65, 10}}));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  {
    // The first pass rejects out-of-order extents
    // (`deflate.offset < prev_end_bit`) before raw-byte computation and before
    // any stream reads.
    auto fake = std::make_unique<FakeSizedStream>(100);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{80, 10}, {16, 50}}));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  {
    auto fake = std::make_unique<FakeSizedStream>(100);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(
        stream, {{std::numeric_limits<uint64_t>::max() - 3, 10}}));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }

  {
    auto fake = std::make_unique<FakeSizedStream>(10);
    auto* fake_ptr = fake.get();
    UniqueStreamPtr stream(std::move(fake));
    EXPECT_TRUE(FailsWithoutSideEffects(stream, {{0, 81}}));
    EXPECT_EQ(fake_ptr->read_calls(), 0u);
  }
}

TEST(UtilsTest, FindPuffLocationsRejectsNullArgsTest) {
  const vector<ByteExtent> sentinel_puffs = {{1, 2}};
  static constexpr uint64_t kSentinelPuffSize = 123;

  {
    UniqueStreamPtr null_stream;
    vector<ByteExtent> puffs = sentinel_puffs;
    uint64_t puff_size = kSentinelPuffSize;
    EXPECT_FALSE(FindPuffLocations(null_stream, {}, &puffs, &puff_size));
    EXPECT_EQ(puffs, sentinel_puffs);
    EXPECT_EQ(puff_size, kSentinelPuffSize);
  }

  const Buffer empty_buf;
  auto stream = MemoryStream::CreateForRead(empty_buf);
  {
    uint64_t puff_size = kSentinelPuffSize;
    EXPECT_FALSE(FindPuffLocations(stream, {}, nullptr, &puff_size));
    EXPECT_EQ(puff_size, kSentinelPuffSize);
  }

  {
    vector<ByteExtent> puffs = sentinel_puffs;
    EXPECT_FALSE(FindPuffLocations(stream, {}, &puffs, nullptr));
    EXPECT_EQ(puffs, sentinel_puffs);
  }
}

TEST(UtilsTest, LocateDeflatesInZipArchiveSmoke) {
  Buffer zip_entries(kZipEntries, std::end(kZipEntries));
  vector<BitExtent> deflates;
  vector<BitExtent> expected_deflates = {{472, 46}, {992, 46}};
  EXPECT_TRUE(LocateDeflatesInZipArchive(zip_entries, &deflates));
  EXPECT_EQ(deflates, expected_deflates);
}

TEST(UtilsTest, LocateDeflatesInZipArchiveWithDataDescriptor) {
  Buffer zip_entries(kZipEntryWithDataDescriptor,
                     std::end(kZipEntryWithDataDescriptor));
  vector<BitExtent> deflates;
  vector<BitExtent> expected_deflates = {{472, 46}, {1120, 46}};
  EXPECT_TRUE(LocateDeflatesInZipArchive(zip_entries, &deflates));
  EXPECT_EQ(deflates, expected_deflates);
}

TEST(UtilsTest, LocateDeflatesInZipArchiveErrorChecks) {
  Buffer zip_entries(kZipEntries, std::end(kZipEntries));
  // Construct a invalid zip entry whose size overflows.
  zip_entries[29] = 0xff;
  vector<BitExtent> deflates_overflow;
  vector<BitExtent> expected_deflates = {{992, 46}};
  EXPECT_TRUE(LocateDeflatesInZipArchive(zip_entries, &deflates_overflow));
  EXPECT_EQ(deflates_overflow, expected_deflates);

  zip_entries.resize(128);
  vector<BitExtent> deflates_incomplete;
  EXPECT_TRUE(LocateDeflatesInZipArchive(zip_entries, &deflates_incomplete));
  EXPECT_TRUE(deflates_incomplete.empty());
}

TEST(UtilsTest, RemoveEqualBitExtents) {
  Buffer data1 = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  Buffer data2 = {1, 2, 3, 4, 5, 5, 6, 7, 8, 9};
  vector<BitExtent> ext1 = {{0, 10}, {10, 14}, {25, 15}, {40, 8}, {50, 23}};
  vector<BitExtent> ext2 = {{0, 10}, {17, 15}, {32, 8}, {40, 8}, {50, 23}};
  RemoveEqualBitExtents(data1, data2, &ext1, &ext2);
  vector<BitExtent> expected_ext1 = {{0, 10}, {10, 14}};
  EXPECT_EQ(expected_ext1, ext1);
  vector<BitExtent> expected_ext2 = {{0, 10}};
  EXPECT_EQ(expected_ext2, ext2);
  RemoveEqualBitExtents(data1, data2, &ext1, &ext1);
  EXPECT_EQ(expected_ext1, ext1);
  RemoveEqualBitExtents(data1, data1, &ext1, &ext1);
  EXPECT_TRUE(ext1.empty());
  expected_ext1 = ext1 = {{0, 0}, {1, 1}, {2, 7}};
  RemoveEqualBitExtents(data1, data2, &ext1, &ext2);
  EXPECT_EQ(expected_ext1, ext1);
  EXPECT_EQ(expected_ext2, ext2);
}

TEST(UtilsTest, RemoveDeflatesWithBadDistanceCaches) {
  vector<BitExtent> deflates(kProblematicCacheDeflateExtents), empty;
  EXPECT_TRUE(
      RemoveDeflatesWithBadDistanceCaches(kProblematicCache, &deflates));
  EXPECT_EQ(deflates, empty);

  // Just a sanity check to make sure this function is not removing anything
  // else.
  deflates = kSubblockDeflateExtentsSample1;
  EXPECT_TRUE(RemoveDeflatesWithBadDistanceCaches(kDeflatesSample1, &deflates));
  EXPECT_EQ(deflates, kSubblockDeflateExtentsSample1);

  // Now combine three deflates and make sure it is doing the right job.
  Buffer data;
  data.insert(data.end(), kDeflatesSample1.begin(), kDeflatesSample1.end());
  data.insert(data.end(), kProblematicCache.begin(), kProblematicCache.end());
  data.insert(data.end(), kDeflatesSample1.begin(), kDeflatesSample1.end());

  deflates = kSubblockDeflateExtentsSample1;
  size_t offset = kDeflatesSample1.size() * 8;
  for (const auto& deflate : kProblematicCacheDeflateExtents) {
    deflates.emplace_back(deflate.offset + offset, deflate.length);
  }
  offset += kProblematicCache.size() * 8;
  for (const auto& deflate : kSubblockDeflateExtentsSample1) {
    deflates.emplace_back(deflate.offset + offset, deflate.length);
  }

  auto expected_deflates(deflates);
  expected_deflates.erase(expected_deflates.begin() +
                          kSubblockDeflateExtentsSample1.size());

  EXPECT_TRUE(RemoveDeflatesWithBadDistanceCaches(data, &deflates));
  EXPECT_EQ(deflates, expected_deflates);
}

}  // namespace puffin
