// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_PROTOCOL_ATTACHMENT_METADATA_H_
#define COMPONENTS_SYNC_PROTOCOL_ATTACHMENT_METADATA_H_

#include <cstddef>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "base/compiler_specific.h"
#include "base/types/optional_ref.h"
#include "base/types/strong_alias.h"
#include "components/sync/base/attachment_id.h"

namespace sync_pb {
class Attachment;
}  // namespace sync_pb

namespace syncer {

// Metadata associated with a blob attachment referenced by a Sync entity.
// Represents either a newly uploaded (uncommitted) attachment identified by a
// `temporary_blob_id`, or an already-committed attachment identified by a
// server-assigned `attachment_id`.
class AttachmentMetadata {
 public:
  // Creates an `AttachmentMetadata` with a non-empty `temporary_blob_id` ready
  // to be committed to the Sync server.
  static AttachmentMetadata ForNew(std::string temporary_blob_id);

  // Constructs an `AttachmentMetadata` from the given `proto`, or returns
  // `std::nullopt` if `proto` does not carry a non-empty `temporary_blob_id` or
  // `attachment_id`.
  static std::optional<AttachmentMetadata> FromProto(
      const sync_pb::Attachment& proto);

  AttachmentMetadata(const AttachmentMetadata& other);
  AttachmentMetadata& operator=(const AttachmentMetadata& other);
  AttachmentMetadata(AttachmentMetadata&& other);
  AttachmentMetadata& operator=(AttachmentMetadata&& other);
  ~AttachmentMetadata();

  // The non-empty temporary blob ID assigned when uploading a new attachment,
  // or `std::nullopt` if this metadata references a committed attachment.
  std::optional<std::string_view> GetTemporaryBlobId() const LIFETIME_BOUND;

  // The non-empty server-assigned ID of a committed attachment, or
  // `std::nullopt` if this metadata carries an uncommitted temporary blob ID.
  base::optional_ref<const AttachmentId> GetAttachmentId() const LIFETIME_BOUND;

  sync_pb::Attachment ToProto() const;

  size_t EstimateMemoryUsage() const;

  friend bool operator==(const AttachmentMetadata&,
                         const AttachmentMetadata&) = default;

 private:
  friend void PrintTo(const AttachmentMetadata& attachment_metadata,
                      std::ostream* os);

  using TemporaryBlobId =
      base::StrongAlias<class TemporaryBlobIdTag, std::string>;
  using BlobRef = std::variant<TemporaryBlobId, AttachmentId>;

  explicit AttachmentMetadata(BlobRef blob_ref);

  BlobRef blob_ref_;
};

// gMock printer helper.
void PrintTo(const AttachmentMetadata& attachment_metadata, std::ostream* os);

}  // namespace syncer

#endif  // COMPONENTS_SYNC_PROTOCOL_ATTACHMENT_METADATA_H_
