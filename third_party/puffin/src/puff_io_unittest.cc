// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include "gtest/gtest.h"

#include "puffin/src/include/puffin/common.h"
#include "puffin/src/puff_data.h"
#include "puffin/src/puff_reader.h"
#include "puffin/src/puff_writer.h"

namespace puffin {

namespace {

constexpr uint8_t kSentinel = 0xAA;
constexpr size_t kLiteralsMaxLength = (1u << 16) + 127;

void TestLiteralLength(size_t length) {
  Buffer buf(length + 10);
  PuffData pd;

  BufferPuffWriter pw(buf.data(), buf.size());
  // We need to insert a metadata otherwise it will fail.
  pd.type = PuffData::Type::kBlockMetadata;
  pd.length = 1;
  ASSERT_TRUE(pw.Insert(pd));

  BufferPuffReader pr(buf.data(), buf.size());
  ASSERT_TRUE(pr.GetNext(&pd));
  ASSERT_EQ(pd.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(pd.length, 1);

  // We insert |length| bytes.
  pd.type = PuffData::Type::kLiterals;
  pd.length = length;
  pd.read_fn = [](uint8_t* buffer, size_t count) {
    std::fill(buffer, buffer + count, 10);
    return true;
  };
  ASSERT_TRUE(pw.Insert(pd));
  ASSERT_TRUE(pw.Flush());

  pd.type = PuffData::Type::kLenDist;
  pd.distance = 1;
  pd.length = 3;
  ASSERT_TRUE(pw.Insert(pd));

  ASSERT_TRUE(pr.GetNext(&pd));
  if (length == 0) {
    // If length is zero, then nothing should've been inserted.
    ASSERT_EQ(pd.type, PuffData::Type::kLenDist);
  } else {
    // We have to see |length| bytes.
    ASSERT_EQ(pd.type, PuffData::Type::kLiterals);
    ASSERT_EQ(pd.length, length);
    for (size_t i = 0; i < pd.length; i++) {
      uint8_t byte;
      pd.read_fn(&byte, 1);
      EXPECT_EQ(byte, 10);
    }
  }
}
}  // namespace

// Testing read/write from/into a puff buffer using |PuffReader|/|PuffWriter|.
TEST(PuffIOTest, InputOutputTest) {
  Buffer buf(100);
  BufferPuffReader pr(buf.data(), buf.size());
  BufferPuffWriter pw(buf.data(), buf.size());
  BufferPuffWriter epw(nullptr, 0);
  uint8_t block = 123;

  {
    PuffData pd;
    pd.type = PuffData::Type::kBlockMetadata;
    pd.block_metadata[0] = 0xCC;  // header
    memcpy(&pd.block_metadata[1], &block, sizeof(block));
    pd.length = sizeof(block) + 1;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    ASSERT_TRUE(epw.Flush());
  }
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kBlockMetadata);
    ASSERT_EQ(pd.length, sizeof(block) + 1);
    ASSERT_EQ(pd.block_metadata[0], 0xCC);
    ASSERT_EQ(pd.block_metadata[1], block);
  }
  {
    PuffData pd;
    pd.type = PuffData::Type::kLenDist;
    pd.distance = 321;
    pd.length = 3;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    pd.length = 127;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    pd.length = 258;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    ASSERT_TRUE(epw.Flush());

    pd.length = 259;
    ASSERT_FALSE(pw.Insert(pd));
    ASSERT_FALSE(epw.Insert(pd));
  }
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kLenDist);
    ASSERT_EQ(pd.distance, 321);
    ASSERT_EQ(pd.length, 3);
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kLenDist);
    ASSERT_EQ(pd.length, 127);
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kLenDist);
    ASSERT_EQ(pd.length, 258);
  }
  {
    PuffData pd;
    pd.type = PuffData::Type::kEndOfBlock;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    ASSERT_TRUE(epw.Flush());
  }
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kEndOfBlock);
  }
  {
    PuffData pd;
    pd.type = PuffData::Type::kBlockMetadata;
    block = 123;
    pd.block_metadata[0] = 0xCC;  // header
    memcpy(&pd.block_metadata[1], &block, sizeof(block));
    pd.length = sizeof(block) + 1;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    ASSERT_TRUE(epw.Flush());
  }
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kBlockMetadata);
    ASSERT_EQ(pd.length, sizeof(block) + 1);
    ASSERT_EQ(pd.block_metadata[0], 0xCC);
    ASSERT_EQ(pd.block_metadata[1], block);
  }

  uint8_t tmp[] = {1, 2, 100};
  {
    PuffData pd;
    size_t index = 0;
    pd.type = PuffData::Type::kLiterals;
    pd.length = 3;
    pd.read_fn = [&tmp, &index](uint8_t* buffer, size_t count) {
      if (count > 3 - index)
        return false;
      if (buffer != nullptr) {
        memcpy(buffer, &tmp[index], count);
      }
      index += count;
      return true;
    };
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    // We have to refresh the read_fn function for the second insert.
    index = 0;
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(epw.Flush());
  }
  {
    PuffData pd;
    pd.type = PuffData::Type::kLiteral;
    pd.byte = 10;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    ASSERT_TRUE(epw.Flush());
  }

  uint8_t tmp3[3];
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kLiterals);
    ASSERT_EQ(pd.length, 3);
    ASSERT_TRUE(pd.read_fn(tmp3, 3));
    ASSERT_FALSE(pd.read_fn(tmp3, 1));
    ASSERT_EQ(0, memcmp(tmp3, tmp, 3));
  }
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kLiterals);
    ASSERT_EQ(pd.length, 1);
    ASSERT_TRUE(pd.read_fn(tmp3, 1));
    ASSERT_EQ(tmp3[0], 10);
    ASSERT_FALSE(pd.read_fn(tmp3, 2));
  }
  {
    PuffData pd;
    pd.type = PuffData::Type::kEndOfBlock;
    ASSERT_TRUE(pw.Insert(pd));
    ASSERT_TRUE(epw.Insert(pd));
    ASSERT_TRUE(pw.Flush());
    ASSERT_TRUE(epw.Flush());
  }
  {
    PuffData pd;
    ASSERT_TRUE(pr.GetNext(&pd));
    ASSERT_EQ(pd.type, PuffData::Type::kEndOfBlock);
  }

  ASSERT_EQ(buf.size() - pr.BytesLeft(), pw.Size());
  ASSERT_EQ(buf.size() - pr.BytesLeft(), epw.Size());
}

// Testing metadata boundary.
TEST(PuffIOTest, MetadataBoundaryTest) {
  PuffData pd;
  Buffer buf(3);
  BufferPuffWriter pw(buf.data(), buf.size());

  // Block metadata takes two + varied bytes, so on a thre byte buffer, only one
  // bytes is left for the varied part of metadata.
  pd.type = PuffData::Type::kBlockMetadata;
  pd.length = 2;
  ASSERT_FALSE(pw.Insert(pd));
  pd.length = 0;  // length should be at least 1.
  ASSERT_FALSE(pw.Insert(pd));
  pd.length = 1;
  ASSERT_TRUE(pw.Insert(pd));

  Buffer puff_buffer = {0x00, 0x03, 0x02, 0x00, 0x00};
  BufferPuffReader pr(puff_buffer.data(), puff_buffer.size());
  ASSERT_FALSE(pr.GetNext(&pd));
}

TEST(PuffIOTest, InvalidCopyLengthsDistanceTest) {
  PuffData pd;
  Buffer puff_buffer(20);
  BufferPuffWriter pw(puff_buffer.data(), puff_buffer.size());

  // Invalid Lenght values.
  pd.type = PuffData::Type::kLenDist;
  pd.distance = 1;
  pd.length = 0;
  EXPECT_FALSE(pw.Insert(pd));
  pd.length = 1;
  EXPECT_FALSE(pw.Insert(pd));
  pd.length = 2;
  EXPECT_FALSE(pw.Insert(pd));
  pd.length = 3;
  EXPECT_TRUE(pw.Insert(pd));
  pd.length = 259;
  EXPECT_FALSE(pw.Insert(pd));
  pd.length = 258;
  EXPECT_TRUE(pw.Insert(pd));

  // Invalid distance values.
  pd.length = 3;
  pd.distance = 0;
  EXPECT_FALSE(pw.Insert(pd));
  pd.distance = 1;
  EXPECT_TRUE(pw.Insert(pd));
  pd.distance = 32769;
  EXPECT_FALSE(pw.Insert(pd));
  pd.distance = 32768;
  EXPECT_TRUE(pw.Insert(pd));

  // First three bytes header, four bytes value lit/len, and four bytes
  // invalid lit/len.
  puff_buffer = {0x00, 0x00, 0xFF, 0xFF, 0x80, 0x00,
                 0x00, 0xFF, 0x82, 0x00, 0x00};
  BufferPuffReader pr(puff_buffer.data(), puff_buffer.size());
  EXPECT_TRUE(pr.GetNext(&pd));
  EXPECT_EQ(pd.type, PuffData::Type::kBlockMetadata);
  EXPECT_TRUE(pr.GetNext(&pd));
  EXPECT_EQ(pd.type, PuffData::Type::kLenDist);
  EXPECT_FALSE(pr.GetNext(&pd));
}

TEST(PuffIOTest, InvalidCopyLenghtDistanceBoundaryTest) {
  PuffData pd;
  Buffer puff_buffer(5);

  pd.type = PuffData::Type::kLenDist;
  pd.distance = 1;
  pd.length = 129;
  for (size_t i = 1; i < 2; i++) {
    BufferPuffWriter pw(puff_buffer.data(), i);
    EXPECT_FALSE(pw.Insert(pd));
  }

  pd.length = 130;
  for (size_t i = 1; i < 3; i++) {
    BufferPuffWriter pw(puff_buffer.data(), i);
    EXPECT_FALSE(pw.Insert(pd));
  }

  // First three bytes header, three bytes value lit/len.
  puff_buffer = {0x00, 0x00, 0xFF, 0xFF, 0x80, 0x00};
  BufferPuffReader pr(puff_buffer.data(), puff_buffer.size());
  EXPECT_TRUE(pr.GetNext(&pd));
  EXPECT_EQ(pd.type, PuffData::Type::kBlockMetadata);
  EXPECT_FALSE(pr.GetNext(&pd));
}

TEST(PuffIOTest, LiteralsTest) {
  TestLiteralLength(0);
  TestLiteralLength(1);
  TestLiteralLength(2);
  TestLiteralLength(126);
  TestLiteralLength(127);
  TestLiteralLength(128);
}

// Testing maximum literals length.
TEST(PuffIOTest, MaxLiteralsTest) {
  Buffer buf(kLiteralsMaxLength + 20);
  PuffData pd;

  BufferPuffWriter pw(buf.data(), buf.size());
  // We need to insert a metadata otherwise it will fail.
  pd.type = PuffData::Type::kBlockMetadata;
  pd.length = 1;
  ASSERT_TRUE(pw.Insert(pd));

  pd.type = PuffData::Type::kLiterals;
  pd.length = (1 << 16);
  pd.read_fn = [](uint8_t* buffer, size_t count) {
    std::fill(buffer, buffer + count, 10);
    return true;
  };
  ASSERT_TRUE(pw.Insert(pd));
  ASSERT_TRUE(pw.Flush());

  BufferPuffReader pr(buf.data(), buf.size());
  ASSERT_TRUE(pr.GetNext(&pd));
  ASSERT_EQ(pd.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(pd.length, 1);

  ASSERT_TRUE(pr.GetNext(&pd));
  ASSERT_EQ(pd.type, PuffData::Type::kLiterals);
  ASSERT_EQ(pd.length, 1 << 16);
  for (size_t i = 0; i < pd.length; i++) {
    uint8_t byte;
    pd.read_fn(&byte, 1);
    ASSERT_EQ(byte, 10);
  }

  BufferPuffWriter pw2(buf.data(), buf.size());
  pd.type = PuffData::Type::kBlockMetadata;
  pd.length = 1;
  ASSERT_TRUE(pw2.Insert(pd));

  pd.type = PuffData::Type::kLiteral;
  pd.length = 1;
  pd.byte = 12;
  // We have to be able to fill 65663 bytes.
  for (size_t i = 0; i < kLiteralsMaxLength; i++) {
    ASSERT_TRUE(pw2.Insert(pd));
  }
  // If we add one more, then it should have been flushed.
  pd.byte = 13;
  ASSERT_TRUE(pw2.Insert(pd));
  ASSERT_TRUE(pw2.Flush());

  // Now read it back.
  BufferPuffReader pr2(buf.data(), buf.size());
  ASSERT_TRUE(pr2.GetNext(&pd));
  ASSERT_EQ(pd.type, PuffData::Type::kBlockMetadata);

  // Now we should read on kLiterals with lenght 1 << 16 and just one literal
  // after that.
  ASSERT_TRUE(pr2.GetNext(&pd));
  ASSERT_EQ(pd.type, PuffData::Type::kLiterals);
  ASSERT_EQ(pd.length, kLiteralsMaxLength);
  for (size_t i = 0; i < pd.length; i++) {
    uint8_t byte;
    pd.read_fn(&byte, 1);
    ASSERT_EQ(byte, 12);
  }

  ASSERT_TRUE(pr2.GetNext(&pd));
  ASSERT_EQ(pd.type, PuffData::Type::kLiterals);
  ASSERT_EQ(pd.length, 1);
  uint8_t byte;
  pd.read_fn(&byte, 1);
  ASSERT_EQ(byte, 13);
}

TEST(PuffIOTest, SizingModeZeroCapTest) {
  BufferPuffWriter pw(nullptr, /*puff_size=*/0, /*max_size=*/0);

  PuffData pd = {};
  pd.type = PuffData::Type::kLiterals;
  pd.length = 0;
  EXPECT_TRUE(pw.Insert(pd));
  EXPECT_EQ(pw.Size(), 0u);

  size_t read_calls = 0;
  pd.length = 1;
  pd.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };
  EXPECT_FALSE(pw.Insert(pd));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw.Size(), 0u);

  pd.type = PuffData::Type::kLiteral;
  pd.byte = 0x42;
  EXPECT_FALSE(pw.Insert(pd));
  EXPECT_EQ(pw.Size(), 0u);

  pd.type = PuffData::Type::kLenDist;
  pd.length = 3;
  pd.distance = 1;
  EXPECT_FALSE(pw.Insert(pd));
  EXPECT_EQ(pw.Size(), 0u);

  pd.type = PuffData::Type::kBlockMetadata;
  pd.length = 1;
  pd.block_metadata[0] = 0x80;
  EXPECT_FALSE(pw.Insert(pd));
  EXPECT_EQ(pw.Size(), 0u);

  pd.type = PuffData::Type::kEndOfBlock;
  EXPECT_FALSE(pw.Insert(pd));
  EXPECT_EQ(pw.Size(), 0u);

  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 0u);
}

TEST(PuffIOTest, SizingModeBlockMetadataCapTest) {
  // A `kBlockMetadata` with `length` 2 encodes to 4 bytes, so it fails at cap 3
  // and succeeds at cap 4.
  PuffData pd = {};
  pd.type = PuffData::Type::kBlockMetadata;
  pd.length = 2;

  BufferPuffWriter pw_fail(nullptr, /*puff_size=*/0, /*max_size=*/3);
  EXPECT_FALSE(pw_fail.Insert(pd));
  EXPECT_EQ(pw_fail.Size(), 0u);
  EXPECT_TRUE(pw_fail.Flush());

  BufferPuffWriter pw_ok(nullptr, /*puff_size=*/0, /*max_size=*/4);
  EXPECT_TRUE(pw_ok.Insert(pd));
  EXPECT_EQ(pw_ok.Size(), 4u);
  EXPECT_TRUE(pw_ok.Flush());
  EXPECT_EQ(pw_ok.Size(), 4u);
}

TEST(PuffIOTest, SizingModeSmallToLargeLiteralCapTest) {
  // Adding the 128th literal switches `state_` from `kWritingSmallLiteral` to
  // `kWritingLargeLiteral`.
  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;

  BufferPuffWriter pw_fail(nullptr, /*puff_size=*/0, /*max_size=*/130);
  for (size_t i = 0; i < 127; ++i) {
    ASSERT_TRUE(pw_fail.Insert(lit));
  }
  EXPECT_EQ(pw_fail.Size(), 128u);
  EXPECT_FALSE(pw_fail.Insert(lit));
  EXPECT_EQ(pw_fail.Size(), 128u);

  // State remains `kWritingSmallLiteral`, so `kEndOfBlock` (2 bytes) fits.
  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;
  EXPECT_TRUE(pw_fail.Insert(eob));
  EXPECT_EQ(pw_fail.Size(), 130u);
  EXPECT_TRUE(pw_fail.Flush());
  EXPECT_EQ(pw_fail.Size(), 130u);

  BufferPuffWriter pw_ok(nullptr, /*puff_size=*/0, /*max_size=*/131);
  for (size_t i = 0; i < 128; ++i) {
    ASSERT_TRUE(pw_ok.Insert(lit));
  }
  EXPECT_EQ(pw_ok.Size(), 131u);
  EXPECT_TRUE(pw_ok.Flush());
  EXPECT_EQ(pw_ok.Size(), 131u);
}

TEST(PuffIOTest, SizingModeBulkLiteralsCapTest) {
  // A 128-byte `kLiterals` run needs 131 bytes and skips `read_fn` if it fails
  // the cap check.
  size_t read_calls = 0;
  PuffData pd = {};
  pd.type = PuffData::Type::kLiterals;
  pd.length = 128;
  pd.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };

  BufferPuffWriter pw_fail(nullptr, /*puff_size=*/0, /*max_size=*/130);
  EXPECT_FALSE(pw_fail.Insert(pd));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw_fail.Size(), 0u);

  BufferPuffWriter pw_ok(nullptr, /*puff_size=*/0, /*max_size=*/131);
  EXPECT_TRUE(pw_ok.Insert(pd));
  EXPECT_EQ(read_calls, 1u);
  EXPECT_EQ(pw_ok.Size(), 131u);
  EXPECT_TRUE(pw_ok.Flush());
  EXPECT_EQ(pw_ok.Size(), 131u);
}

TEST(PuffIOTest, SizingModeLenDistCapTest) {
  // `kLenDist` (< 130 uses 3 bytes; >= 130 uses 4 bytes).
  PuffData ld_short = {};
  ld_short.type = PuffData::Type::kLenDist;
  ld_short.length = 129;
  ld_short.distance = 1;

  BufferPuffWriter pw_short_fail(nullptr, /*puff_size=*/0, /*max_size=*/2);
  EXPECT_FALSE(pw_short_fail.Insert(ld_short));
  EXPECT_EQ(pw_short_fail.Size(), 0u);

  BufferPuffWriter pw_short_ok(nullptr, /*puff_size=*/0, /*max_size=*/3);
  EXPECT_TRUE(pw_short_ok.Insert(ld_short));
  EXPECT_EQ(pw_short_ok.Size(), 3u);
  EXPECT_TRUE(pw_short_ok.Flush());

  PuffData ld_long = {};
  ld_long.type = PuffData::Type::kLenDist;
  ld_long.length = 130;
  ld_long.distance = 1;

  BufferPuffWriter pw_long_fail(nullptr, /*puff_size=*/0, /*max_size=*/3);
  EXPECT_FALSE(pw_long_fail.Insert(ld_long));
  EXPECT_EQ(pw_long_fail.Size(), 0u);

  BufferPuffWriter pw_long_ok(nullptr, /*puff_size=*/0, /*max_size=*/4);
  EXPECT_TRUE(pw_long_ok.Insert(ld_long));
  EXPECT_EQ(pw_long_ok.Size(), 4u);
  EXPECT_TRUE(pw_long_ok.Flush());
}

TEST(PuffIOTest, SizingModeEndOfBlockCapTest) {
  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;

  BufferPuffWriter pw_eob_fail(nullptr, /*puff_size=*/0, /*max_size=*/1);
  EXPECT_FALSE(pw_eob_fail.Insert(eob));
  EXPECT_EQ(pw_eob_fail.Size(), 0u);

  BufferPuffWriter pw_eob_ok(nullptr, /*puff_size=*/0, /*max_size=*/2);
  EXPECT_TRUE(pw_eob_ok.Insert(eob));
  EXPECT_EQ(pw_eob_ok.Size(), 2u);
  EXPECT_TRUE(pw_eob_ok.Flush());
}

TEST(PuffIOTest, SizingModeFailedNonLiteralPreservesPendingLiteralsTest) {
  // Failed non-literal `Insert()` calls must not flush pending literals.
  BufferPuffWriter pw(nullptr, /*puff_size=*/0, /*max_size=*/3);
  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x22;
  ASSERT_TRUE(pw.Insert(lit));
  EXPECT_EQ(pw.Size(), 2u);

  PuffData bad_ld = {};
  bad_ld.type = PuffData::Type::kLenDist;
  bad_ld.length = 259;
  bad_ld.distance = 1;
  EXPECT_FALSE(pw.Insert(bad_ld));
  EXPECT_EQ(pw.Size(), 2u);

  bad_ld.length = 3;
  EXPECT_FALSE(pw.Insert(bad_ld));
  EXPECT_EQ(pw.Size(), 2u);

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  EXPECT_FALSE(pw.Insert(meta));
  EXPECT_EQ(pw.Size(), 2u);

  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;
  EXPECT_FALSE(pw.Insert(eob));
  EXPECT_EQ(pw.Size(), 2u);

  // Next literal fits in 1 byte only if `state_` stayed `kWritingSmallLiteral`.
  EXPECT_TRUE(pw.Insert(lit));
  EXPECT_EQ(pw.Size(), 3u);
  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 3u);
}

TEST(PuffIOTest, SmallToLargeBulkLiteralsSizingModeCapTest) {
  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;

  size_t read_calls = 0;
  PuffData lits = {};
  lits.type = PuffData::Type::kLiterals;
  lits.length = 127;
  lits.read_fn = [&read_calls](uint8_t* buffer, size_t count) {
    ++read_calls;
    if (buffer != nullptr) {
      std::fill(buffer, buffer + count, 0x22);
    }
    return true;
  };

  // In sizing mode, 1 `kLiteral` (2 bytes) plus 127 `kLiterals` (adding a
  // 2-byte length shift plus 127 payload bytes) requires 131 bytes total.
  BufferPuffWriter pw_fail(nullptr, /*puff_size=*/0, /*max_size=*/130);
  ASSERT_TRUE(pw_fail.Insert(lit));
  EXPECT_EQ(pw_fail.Size(), 2u);
  EXPECT_FALSE(pw_fail.Insert(lits));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw_fail.Size(), 2u);

  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;
  EXPECT_TRUE(pw_fail.Insert(eob));
  EXPECT_EQ(pw_fail.Size(), 4u);
  EXPECT_TRUE(pw_fail.Flush());

  BufferPuffWriter pw_ok(nullptr, /*puff_size=*/0, /*max_size=*/131);
  ASSERT_TRUE(pw_ok.Insert(lit));
  EXPECT_TRUE(pw_ok.Insert(lits));
  EXPECT_EQ(read_calls, 1u);
  EXPECT_EQ(pw_ok.Size(), 131u);
  EXPECT_TRUE(pw_ok.Flush());
  EXPECT_EQ(pw_ok.Size(), 131u);
}

TEST(PuffIOTest, SmallToLargeBulkLiteralsBufferedModeCapTest) {
  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;

  size_t read_calls = 0;
  PuffData lits = {};
  lits.type = PuffData::Type::kLiterals;
  lits.length = 127;
  lits.read_fn = [&read_calls](uint8_t* buffer, size_t count) {
    ++read_calls;
    if (buffer != nullptr) {
      std::fill(buffer, buffer + count, 0x22);
    }
    return true;
  };

  // Buffered mode rejects cap 130 without modifying `buf` and accepts cap 131.
  Buffer buf(135, kSentinel);
  BufferPuffWriter pw_fail(buf.data(), buf.size(), /*max_size=*/130);
  ASSERT_TRUE(pw_fail.Insert(lit));
  ASSERT_EQ(pw_fail.Size(), 2u);
  EXPECT_EQ(buf[1], 0x11);

  EXPECT_FALSE(pw_fail.Insert(lits));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw_fail.Size(), 2u);
  EXPECT_EQ(buf[1], 0x11);
  EXPECT_TRUE(std::all_of(buf.begin() + 2, buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  Buffer ok_buf(135, kSentinel);
  BufferPuffWriter pw_ok(ok_buf.data(), ok_buf.size(), /*max_size=*/131);
  ASSERT_TRUE(pw_ok.Insert(lit));
  EXPECT_TRUE(pw_ok.Insert(lits));
  EXPECT_EQ(read_calls, 1u);
  EXPECT_EQ(pw_ok.Size(), 131u);
  EXPECT_TRUE(pw_ok.Flush());
  EXPECT_EQ(pw_ok.Size(), 131u);
  EXPECT_EQ(ok_buf[0], 0x7F);
  EXPECT_EQ(ok_buf[1], 0x00);
  EXPECT_EQ(ok_buf[2], 0x00);
  EXPECT_EQ(ok_buf[3], 0x11);
  EXPECT_TRUE(std::all_of(ok_buf.begin() + 4, ok_buf.begin() + 131,
                          [](uint8_t b) { return b == 0x22; }));
  EXPECT_TRUE(std::all_of(ok_buf.begin() + 131, ok_buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));
}

TEST(PuffIOTest, SmallToLargeBulkLiteralsBufferedRoundTripTest) {
  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;

  size_t read_calls = 0;
  PuffData lits = {};
  lits.type = PuffData::Type::kLiterals;
  lits.length = 127;
  lits.read_fn = [&read_calls](uint8_t* buffer, size_t count) {
    ++read_calls;
    if (buffer != nullptr) {
      std::fill(buffer, buffer + count, 0x22);
    }
    return true;
  };

  // A leading 1-byte `kBlockMetadata` (3 bytes) plus 131 literal bytes needs
  // 134 bytes and round-trips through `BufferPuffReader`.
  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  meta.block_metadata[0] = 0x80;

  Buffer fail_buf(140, kSentinel);
  BufferPuffWriter pw_fail(fail_buf.data(), fail_buf.size(), /*max_size=*/133);
  ASSERT_TRUE(pw_fail.Insert(meta));
  ASSERT_TRUE(pw_fail.Insert(lit));
  ASSERT_EQ(pw_fail.Size(), 5u);
  EXPECT_FALSE(pw_fail.Insert(lits));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw_fail.Size(), 5u);
  EXPECT_TRUE(std::all_of(fail_buf.begin() + 5, fail_buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  Buffer ok_buf(140, kSentinel);
  BufferPuffWriter pw_ok(ok_buf.data(), ok_buf.size(), /*max_size=*/134);
  ASSERT_TRUE(pw_ok.Insert(meta));
  ASSERT_TRUE(pw_ok.Insert(lit));
  EXPECT_TRUE(pw_ok.Insert(lits));
  EXPECT_EQ(read_calls, 1u);
  EXPECT_EQ(pw_ok.Size(), 134u);
  EXPECT_TRUE(pw_ok.Flush());

  BufferPuffReader pr(ok_buf.data(), pw_ok.Size());
  PuffData out = {};
  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(out.length, 1u);
  EXPECT_EQ(out.block_metadata[0], 0x80);

  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kLiterals);
  ASSERT_EQ(out.length, 128u);
  Buffer round_tripped(out.length);
  ASSERT_TRUE(out.read_fn(round_tripped.data(), round_tripped.size()));
  EXPECT_EQ(round_tripped[0], 0x11);
  EXPECT_TRUE(std::all_of(round_tripped.begin() + 1, round_tripped.end(),
                          [](uint8_t b) { return b == 0x22; }));
  EXPECT_EQ(pr.BytesLeft(), 0u);
}

TEST(PuffIOTest, BufferedModeReadFnFailureInNonLiteralStateTest) {
  // Failing `read_fn` in `kWritingNonLiteral` leaves `Size()` unchanged and
  // allows a subsequent valid `Insert()` + `Flush()` to round-trip.
  Buffer buf(32, kSentinel);
  BufferPuffWriter pw(buf.data(), buf.size());

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  meta.block_metadata[0] = 0x80;
  ASSERT_TRUE(pw.Insert(meta));
  ASSERT_EQ(pw.Size(), 3u);

  PuffData fail_lits = {};
  fail_lits.type = PuffData::Type::kLiterals;
  fail_lits.length = 3;
  fail_lits.read_fn = [](uint8_t* /*buffer*/, size_t /*count*/) {
    return false;
  };
  EXPECT_FALSE(pw.Insert(fail_lits));
  EXPECT_EQ(pw.Size(), 3u);
  EXPECT_TRUE(std::all_of(buf.begin() + 3, buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  static constexpr uint8_t kValidBytes[] = {0x31, 0x32};
  PuffData ok_lits = {};
  ok_lits.type = PuffData::Type::kLiterals;
  ok_lits.length = sizeof(kValidBytes);
  ok_lits.read_fn = [](uint8_t* buffer, size_t count) {
    if (count != sizeof(kValidBytes)) {
      return false;
    }
    std::copy_n(kValidBytes, count, buffer);
    return true;
  };
  EXPECT_TRUE(pw.Insert(ok_lits));
  EXPECT_EQ(pw.Size(), 6u);

  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;
  EXPECT_TRUE(pw.Insert(eob));
  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 8u);

  BufferPuffReader pr(buf.data(), pw.Size());
  PuffData out = {};
  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(out.length, 1u);
  EXPECT_EQ(out.block_metadata[0], 0x80);

  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kLiterals);
  ASSERT_EQ(out.length, 2u);
  Buffer round_tripped(out.length);
  ASSERT_TRUE(out.read_fn(round_tripped.data(), round_tripped.size()));
  EXPECT_EQ(round_tripped[0], 0x31);
  EXPECT_EQ(round_tripped[1], 0x32);

  ASSERT_TRUE(pr.GetNext(&out));
  EXPECT_EQ(out.type, PuffData::Type::kEndOfBlock);
  EXPECT_EQ(pr.BytesLeft(), 0u);
}

TEST(PuffIOTest, BufferedModeReadFnFailureInSmallToLargeLiteralTest) {
  // Failing `read_fn` during `kWritingSmallLiteral` -> `kWritingLargeLiteral`
  // must not shift buffered bytes or advance `state_`/`Size()`.
  Buffer buf(140, kSentinel);
  BufferPuffWriter pw(buf.data(), buf.size());

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  meta.block_metadata[0] = 0x80;
  ASSERT_TRUE(pw.Insert(meta));

  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;
  ASSERT_TRUE(pw.Insert(lit));
  ASSERT_EQ(pw.Size(), 5u);
  EXPECT_EQ(buf[4], 0x11);

  PuffData fail_lits = {};
  fail_lits.type = PuffData::Type::kLiterals;
  fail_lits.length = 127;
  fail_lits.read_fn = [](uint8_t* /*buffer*/, size_t /*count*/) {
    return false;
  };
  EXPECT_FALSE(pw.Insert(fail_lits));
  EXPECT_EQ(pw.Size(), 5u);
  EXPECT_EQ(buf[4], 0x11);
  EXPECT_TRUE(std::all_of(buf.begin() + 5, buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  static constexpr uint8_t kValidBytes[] = {0x22, 0x23, 0x24, 0x25};
  PuffData ok_lits = {};
  ok_lits.type = PuffData::Type::kLiterals;
  ok_lits.length = sizeof(kValidBytes);
  ok_lits.read_fn = [](uint8_t* buffer, size_t count) {
    if (count != sizeof(kValidBytes)) {
      return false;
    }
    std::copy_n(kValidBytes, count, buffer);
    return true;
  };
  EXPECT_TRUE(pw.Insert(ok_lits));
  EXPECT_EQ(pw.Size(), 9u);

  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;
  EXPECT_TRUE(pw.Insert(eob));
  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 11u);

  BufferPuffReader pr(buf.data(), pw.Size());
  PuffData out = {};
  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(out.length, 1u);
  EXPECT_EQ(out.block_metadata[0], 0x80);

  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kLiterals);
  ASSERT_EQ(out.length, 5u);
  Buffer round_tripped(out.length);
  ASSERT_TRUE(out.read_fn(round_tripped.data(), round_tripped.size()));
  EXPECT_EQ(round_tripped[0], 0x11);
  EXPECT_EQ(round_tripped[1], 0x22);
  EXPECT_EQ(round_tripped[2], 0x23);
  EXPECT_EQ(round_tripped[3], 0x24);
  EXPECT_EQ(round_tripped[4], 0x25);

  ASSERT_TRUE(pr.GetNext(&out));
  EXPECT_EQ(out.type, PuffData::Type::kEndOfBlock);
  EXPECT_EQ(pr.BytesLeft(), 0u);
}

TEST(PuffIOTest, SizingModeRejectsSizeMaxLiteralsTest) {
  // Rejects `SIZE_MAX`-length `kLiterals` via the `kLiteralsMaxLength` check
  // without integer overflow or invoking `read_fn`.
  size_t read_calls = 0;
  PuffData oversized = {};
  oversized.type = PuffData::Type::kLiterals;
  oversized.length = std::numeric_limits<size_t>::max();
  oversized.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };

  BufferPuffWriter pw_size_max(nullptr, 0);
  EXPECT_FALSE(pw_size_max.Insert(oversized));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw_size_max.Size(), 0u);

  BufferPuffWriter pw_explicit_max(
      nullptr, /*puff_size=*/0,
      /*max_size=*/std::numeric_limits<size_t>::max());
  EXPECT_FALSE(pw_explicit_max.Insert(oversized));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw_explicit_max.Size(), 0u);
}

TEST(PuffIOTest, SizingModeDefaultIgnoresPuffSizeAndEnforcesMaxRunTest) {
  // Default sizing mode `BufferPuffWriter(nullptr, 0)` ignores `puff_size` (0),
  // rejects `kLiterals` exceeding `kLiteralsMaxLength` (65663), and accepts
  // runs up to `kLiteralsMaxLength`.
  BufferPuffWriter pw(nullptr, 0);
  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 2;
  EXPECT_TRUE(pw.Insert(meta));

  size_t read_calls = 0;
  PuffData over_max_lits = {};
  over_max_lits.type = PuffData::Type::kLiterals;
  over_max_lits.length = kLiteralsMaxLength + 1;
  over_max_lits.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };
  EXPECT_FALSE(pw.Insert(over_max_lits));
  EXPECT_EQ(read_calls, 0u);

  PuffData max_lits = {};
  max_lits.type = PuffData::Type::kLiterals;
  max_lits.length = kLiteralsMaxLength;
  max_lits.read_fn = [](uint8_t* /*buffer*/, size_t /*count*/) { return true; };
  EXPECT_TRUE(pw.Insert(max_lits));

  PuffData eob = {};
  eob.type = PuffData::Type::kEndOfBlock;
  EXPECT_TRUE(pw.Insert(eob));
  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 4u + 3u + kLiteralsMaxLength + 2u);
}

TEST(PuffIOTest, BufferedModeMaxSizeSmallerThanBufferTest) {
  Buffer buf(10, kSentinel);
  BufferPuffWriter pw_buf_max_cap(buf.data(), buf.size(), /*max_size=*/3);

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 2;
  EXPECT_FALSE(pw_buf_max_cap.Insert(meta));
  EXPECT_EQ(pw_buf_max_cap.Size(), 0u);
  EXPECT_TRUE(std::all_of(buf.begin(), buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  meta.length = 1;
  EXPECT_TRUE(pw_buf_max_cap.Insert(meta));
  EXPECT_EQ(pw_buf_max_cap.Size(), 3u);
}

TEST(PuffIOTest, BufferedModeBufferSmallerThanMaxSizeTest) {
  Buffer buf_small_cap(10, kSentinel);
  BufferPuffWriter pw_buf_size_cap(buf_small_cap.data(), /*puff_size=*/3,
                                   /*max_size=*/10);

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 2;
  EXPECT_FALSE(pw_buf_size_cap.Insert(meta));
  EXPECT_EQ(pw_buf_size_cap.Size(), 0u);
  EXPECT_TRUE(std::all_of(buf_small_cap.begin(), buf_small_cap.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  meta.length = 1;
  EXPECT_TRUE(pw_buf_size_cap.Insert(meta));
  EXPECT_EQ(pw_buf_size_cap.Size(), 3u);
}

TEST(PuffIOTest, SizingModePendingLiteralMaxLengthBoundaryTest) {
  // Sizing mode: 1 pending literal leaves room for `kLiteralsMaxLength - 1`,
  // not `kLiteralsMaxLength`.
  BufferPuffWriter pw(nullptr, 0);
  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;
  ASSERT_TRUE(pw.Insert(lit));
  EXPECT_EQ(pw.Size(), 2u);

  size_t read_calls = 0;
  PuffData over_limit = {};
  over_limit.type = PuffData::Type::kLiterals;
  over_limit.length = kLiteralsMaxLength;
  over_limit.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };
  EXPECT_FALSE(pw.Insert(over_limit));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw.Size(), 2u);

  PuffData at_limit = {};
  at_limit.type = PuffData::Type::kLiterals;
  at_limit.length = kLiteralsMaxLength - 1;
  at_limit.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };
  EXPECT_TRUE(pw.Insert(at_limit));
  EXPECT_EQ(read_calls, 1u);
  EXPECT_EQ(pw.Size(), 3u + kLiteralsMaxLength);

  // Reaching `kLiteralsMaxLength` flushed the literal run, so a new literal
  // starts fresh.
  PuffData next_lit = {};
  next_lit.type = PuffData::Type::kLiteral;
  next_lit.byte = 0x22;
  EXPECT_TRUE(pw.Insert(next_lit));
  EXPECT_EQ(pw.Size(), 3u + kLiteralsMaxLength + 2u);
  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 3u + kLiteralsMaxLength + 2u);
}

TEST(PuffIOTest, BufferedModePendingLiteralMaxLengthBoundaryTest) {
  Buffer buf(kLiteralsMaxLength + 16, kSentinel);
  BufferPuffWriter pw(buf.data(), buf.size());

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  meta.block_metadata[0] = 0x80;
  ASSERT_TRUE(pw.Insert(meta));

  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;
  ASSERT_TRUE(pw.Insert(lit));
  ASSERT_EQ(pw.Size(), 5u);
  EXPECT_EQ(buf[4], 0x11);

  size_t read_calls = 0;
  PuffData over_limit = {};
  over_limit.type = PuffData::Type::kLiterals;
  over_limit.length = kLiteralsMaxLength;
  over_limit.read_fn = [&read_calls](uint8_t* /*buffer*/, size_t /*count*/) {
    ++read_calls;
    return true;
  };
  EXPECT_FALSE(pw.Insert(over_limit));
  EXPECT_EQ(read_calls, 0u);
  EXPECT_EQ(pw.Size(), 5u);
  EXPECT_EQ(buf[4], 0x11);
  EXPECT_TRUE(std::all_of(buf.begin() + 5, buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  PuffData at_limit = {};
  at_limit.type = PuffData::Type::kLiterals;
  at_limit.length = kLiteralsMaxLength - 1;
  at_limit.read_fn = [&read_calls](uint8_t* buffer, size_t count) {
    ++read_calls;
    std::fill(buffer, buffer + count, 0x22);
    return true;
  };
  EXPECT_TRUE(pw.Insert(at_limit));
  EXPECT_EQ(read_calls, 1u);
  EXPECT_EQ(pw.Size(), 3u + 3u + kLiteralsMaxLength);

  PuffData tail_lit = {};
  tail_lit.type = PuffData::Type::kLiteral;
  tail_lit.byte = 0x33;
  EXPECT_TRUE(pw.Insert(tail_lit));
  EXPECT_EQ(pw.Size(), 3u + 3u + kLiteralsMaxLength + 2u);
  EXPECT_TRUE(pw.Flush());

  BufferPuffReader pr(buf.data(), pw.Size());
  PuffData out = {};
  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(out.length, 1u);
  EXPECT_EQ(out.block_metadata[0], 0x80);

  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kLiterals);
  ASSERT_EQ(out.length, kLiteralsMaxLength);
  Buffer first_run(out.length);
  ASSERT_TRUE(out.read_fn(first_run.data(), first_run.size()));
  EXPECT_EQ(first_run[0], 0x11);
  EXPECT_TRUE(std::all_of(first_run.begin() + 1, first_run.end(),
                          [](uint8_t b) { return b == 0x22; }));

  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kLiterals);
  ASSERT_EQ(out.length, 1u);
  uint8_t tail_byte = 0;
  ASSERT_TRUE(out.read_fn(&tail_byte, 1));
  EXPECT_EQ(tail_byte, 0x33);
  EXPECT_EQ(pr.BytesLeft(), 0u);
}

TEST(PuffIOTest, SizingModeEmptyReadFnLiteralsTest) {
  // Rejecting a non-empty `kLiterals` with an empty `read_fn` preserves
  // pending literal state in sizing mode; a zero-length `kLiterals` is a
  // no-op.
  BufferPuffWriter pw(nullptr, /*puff_size=*/0, /*max_size=*/64);

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  meta.block_metadata[0] = 0x80;
  ASSERT_TRUE(pw.Insert(meta));

  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;
  ASSERT_TRUE(pw.Insert(lit));
  const size_t size_before = pw.Size();
  ASSERT_EQ(size_before, 5u);

  PuffData empty_lits = {};
  empty_lits.type = PuffData::Type::kLiterals;
  empty_lits.length = 4;
  EXPECT_FALSE(pw.Insert(empty_lits));
  EXPECT_EQ(pw.Size(), size_before);

  PuffData zero_lits = {};
  zero_lits.type = PuffData::Type::kLiterals;
  zero_lits.length = 0;
  EXPECT_TRUE(pw.Insert(zero_lits));
  EXPECT_EQ(pw.Size(), size_before);

  PuffData next_lit = {};
  next_lit.type = PuffData::Type::kLiteral;
  next_lit.byte = 0x22;
  EXPECT_TRUE(pw.Insert(next_lit));
  EXPECT_TRUE(pw.Flush());
  EXPECT_EQ(pw.Size(), 6u);
}

TEST(PuffIOTest, BufferedModeEmptyReadFnLiteralsTest) {
  // Rejecting a non-empty `kLiterals` with an empty `read_fn` preserves
  // pending literal state and trailing sentinels in buffered mode; a
  // zero-length `kLiterals` is a no-op.
  Buffer buf(64, kSentinel);
  BufferPuffWriter pw(buf.data(), buf.size());

  PuffData meta = {};
  meta.type = PuffData::Type::kBlockMetadata;
  meta.length = 1;
  meta.block_metadata[0] = 0x80;
  ASSERT_TRUE(pw.Insert(meta));

  PuffData lit = {};
  lit.type = PuffData::Type::kLiteral;
  lit.byte = 0x11;
  ASSERT_TRUE(pw.Insert(lit));
  const size_t size_before = pw.Size();
  ASSERT_EQ(size_before, 5u);

  PuffData empty_lits = {};
  empty_lits.type = PuffData::Type::kLiterals;
  empty_lits.length = 4;
  EXPECT_FALSE(pw.Insert(empty_lits));
  EXPECT_EQ(pw.Size(), size_before);
  EXPECT_TRUE(std::all_of(buf.begin() + size_before, buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  PuffData zero_lits = {};
  zero_lits.type = PuffData::Type::kLiterals;
  zero_lits.length = 0;
  EXPECT_TRUE(pw.Insert(zero_lits));
  EXPECT_EQ(pw.Size(), size_before);
  EXPECT_TRUE(std::all_of(buf.begin() + size_before, buf.end(),
                          [](uint8_t b) { return b == kSentinel; }));

  PuffData next_lit = {};
  next_lit.type = PuffData::Type::kLiteral;
  next_lit.byte = 0x22;
  EXPECT_TRUE(pw.Insert(next_lit));
  EXPECT_TRUE(pw.Flush());

  BufferPuffReader pr(buf.data(), pw.Size());
  PuffData out = {};
  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kBlockMetadata);
  ASSERT_EQ(out.length, 1u);
  EXPECT_EQ(out.block_metadata[0], 0x80);

  ASSERT_TRUE(pr.GetNext(&out));
  ASSERT_EQ(out.type, PuffData::Type::kLiterals);
  ASSERT_EQ(out.length, 2u);
  Buffer round_tripped(out.length);
  ASSERT_TRUE(out.read_fn(round_tripped.data(), round_tripped.size()));
  EXPECT_EQ(round_tripped[0], 0x11);
  EXPECT_EQ(round_tripped[1], 0x22);
  EXPECT_EQ(pr.BytesLeft(), 0u);
}

}  // namespace puffin
