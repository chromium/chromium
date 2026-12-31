// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdfium/pdfium_mem_buffer_file_write.h"

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chrome_pdf {

namespace {

constexpr size_t kBlockSize = 1024;
constexpr size_t kBlockCount = 4096;

}  // namespace

TEST(PDFiumMemBufferFileWriteTest, AppendsBlocksInOrder) {
  PDFiumMemBufferFileWrite file_write;
  constexpr std::array<uint8_t, 3> kFirst = {1, 2, 3};
  constexpr std::array<uint8_t, 2> kSecond = {4, 5};

  EXPECT_EQ(1,
            file_write.WriteBlock(&file_write, kFirst.data(), kFirst.size()));
  EXPECT_EQ(1,
            file_write.WriteBlock(&file_write, kSecond.data(), kSecond.size()));

  EXPECT_THAT(file_write.TakeBuffer(), testing::ElementsAre(1, 2, 3, 4, 5));
}

// PDFium writes its output in many small blocks. Appending each block must grow
// capacity geometrically rather than reallocating on every block, or saving a
// large PDF takes quadratic time.
TEST(PDFiumMemBufferFileWriteTest, ManySmallBlocksGrowBufferGeometrically) {
  PDFiumMemBufferFileWrite file_write;
  constexpr std::array<uint8_t, kBlockSize> kBlock{};

  size_t capacity_changes = 0;
  size_t last_capacity = file_write.buffer().capacity();
  for (size_t i = 0; i < kBlockCount; ++i) {
    ASSERT_EQ(1,
              file_write.WriteBlock(&file_write, kBlock.data(), kBlock.size()));
    const size_t current_capacity = file_write.buffer().capacity();
    if (current_capacity != last_capacity) {
      ++capacity_changes;
      ASSERT_LT(capacity_changes, 64u);
      last_capacity = current_capacity;
    }
  }

  EXPECT_EQ(kBlockSize * kBlockCount, file_write.size());
}

}  // namespace chrome_pdf
