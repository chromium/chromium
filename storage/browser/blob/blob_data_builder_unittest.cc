// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/blob/blob_data_builder.h"

#include <string>

#include "base/memory/ref_counted_memory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace storage {

TEST(BlobDataBuilderTest, TestFutureFiles) {
  const std::string kId = "id";
  const uint64_t kFileId = 13;

  auto item = BlobDataItem::CreateFutureFile(0, 10, kFileId);
  EXPECT_TRUE(item->IsFutureFileItem());
  EXPECT_EQ(kFileId, item->GetFutureFileID());

  BlobDataBuilder builder(kId);
  builder.AppendFutureFile(0, 10, kFileId);
  EXPECT_TRUE(builder.items()[0]->item()->IsFutureFileItem());
  EXPECT_EQ(kFileId, builder.items()[0]->item()->GetFutureFileID());
}

TEST(BlobDataBuilderTest, AppendRefCountedMemoryZeroCopy) {
  scoped_refptr<base::RefCountedString> data =
      base::MakeRefCounted<base::RefCountedString>("hello blob");
  const uint8_t* original_ptr = data->data();

  BlobDataBuilder builder("id");
  builder.AppendData(data);
  ASSERT_EQ(1u, builder.items().size());
  EXPECT_EQ(original_ptr, builder.items()[0]->item()->bytes().data());
  EXPECT_EQ(base::span(*data), builder.items()[0]->item()->bytes());
  EXPECT_EQ(data->size(), builder.total_size());

  // Empty RefCountedMemory should be a no-op.
  builder.AppendData(base::MakeRefCounted<base::RefCountedBytes>());
  EXPECT_EQ(1u, builder.items().size());
}

}  // namespace storage
