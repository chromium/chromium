// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/protocol/attachment_metadata.h"

#include <optional>

#include "base/test/protobuf_matchers.h"
#include "components/sync/base/attachment_id.h"
#include "components/sync/protocol/attachment.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {
namespace {

using base::test::EqualsProto;
using testing::Eq;
using testing::Optional;

// Verifies round-tripping a new attachment carrying `temporary_blob_id`.
TEST(AttachmentMetadataTest, FromAndToProtoWithTemporaryBlobId) {
  sync_pb::Attachment proto;
  proto.set_temporary_blob_id("temp_blob_123");

  std::optional<AttachmentMetadata> metadata =
      AttachmentMetadata::FromProto(proto);
  ASSERT_TRUE(metadata.has_value());
  EXPECT_THAT(metadata->GetTemporaryBlobId(), Optional(Eq("temp_blob_123")));
  EXPECT_EQ(metadata->GetAttachmentId(), std::nullopt);
  EXPECT_EQ(*metadata, AttachmentMetadata::ForNew("temp_blob_123"));
  EXPECT_THAT(metadata->ToProto(), EqualsProto(proto));
}

// Verifies round-tripping a committed attachment carrying `attachment_id`.
TEST(AttachmentMetadataTest, FromAndToProtoWithAttachmentId) {
  sync_pb::Attachment proto;
  proto.set_attachment_id("attachment_id_123");

  std::optional<AttachmentMetadata> metadata =
      AttachmentMetadata::FromProto(proto);
  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->GetTemporaryBlobId(), std::nullopt);
  EXPECT_THAT(metadata->GetAttachmentId(),
              Optional(AttachmentId("attachment_id_123")));
  EXPECT_THAT(metadata->ToProto(), EqualsProto(proto));
}

// Verifies that `FromProto` returns `std::nullopt` when neither blob reference
// is populated with a non-empty value.
TEST(AttachmentMetadataTest, FromProtoReturnsNulloptWhenUnsetOrEmpty) {
  EXPECT_EQ(AttachmentMetadata::FromProto(sync_pb::Attachment()), std::nullopt);

  sync_pb::Attachment empty_temp_blob_id;
  empty_temp_blob_id.set_temporary_blob_id("");
  EXPECT_EQ(AttachmentMetadata::FromProto(empty_temp_blob_id), std::nullopt);

  sync_pb::Attachment empty_attachment_id;
  empty_attachment_id.set_attachment_id("");
  EXPECT_EQ(AttachmentMetadata::FromProto(empty_attachment_id), std::nullopt);
}

// Verifies that equality distinguishes between a `temporary_blob_id` and an
// `attachment_id` even when they carry the same string value.
TEST(AttachmentMetadataTest, EqualityDistinguishesBlobRefTypes) {
  sync_pb::Attachment existing_proto;
  existing_proto.set_attachment_id("same_id");
  std::optional<AttachmentMetadata> existing_metadata =
      AttachmentMetadata::FromProto(existing_proto);
  ASSERT_TRUE(existing_metadata.has_value());

  EXPECT_NE(AttachmentMetadata::ForNew("same_id"), *existing_metadata);
}

}  // namespace
}  // namespace syncer
