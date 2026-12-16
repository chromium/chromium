// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/protocol/attachment_metadata.h"

#include <cstddef>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/trace_event/memory_usage_estimator.h"
#include "base/types/optional_ref.h"
#include "components/sync/base/attachment_id.h"
#include "components/sync/protocol/attachment.pb.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace syncer {

// static
AttachmentMetadata AttachmentMetadata::ForNew(std::string temporary_blob_id) {
  CHECK(!temporary_blob_id.empty());
  return AttachmentMetadata(TemporaryBlobId(std::move(temporary_blob_id)));
}

// static
std::optional<AttachmentMetadata> AttachmentMetadata::FromProto(
    const sync_pb::Attachment& proto) {
  switch (proto.blob_ref_case()) {
    case sync_pb::Attachment::kTemporaryBlobId:
      if (proto.temporary_blob_id().empty()) {
        return std::nullopt;
      }
      return AttachmentMetadata(TemporaryBlobId(proto.temporary_blob_id()));
    case sync_pb::Attachment::kAttachmentId:
      if (proto.attachment_id().empty()) {
        return std::nullopt;
      }
      return AttachmentMetadata(AttachmentId(proto.attachment_id()));
    case sync_pb::Attachment::BLOB_REF_NOT_SET:
      return std::nullopt;
  }
}

AttachmentMetadata::AttachmentMetadata(const AttachmentMetadata& other) =
    default;
AttachmentMetadata& AttachmentMetadata::operator=(
    const AttachmentMetadata& other) = default;
AttachmentMetadata::AttachmentMetadata(AttachmentMetadata&& other) = default;
AttachmentMetadata& AttachmentMetadata::operator=(AttachmentMetadata&& other) =
    default;
AttachmentMetadata::~AttachmentMetadata() = default;

std::optional<std::string_view> AttachmentMetadata::GetTemporaryBlobId() const {
  if (const auto* id = std::get_if<TemporaryBlobId>(&blob_ref_)) {
    return id->value();
  }
  return std::nullopt;
}

base::optional_ref<const AttachmentId> AttachmentMetadata::GetAttachmentId()
    const {
  return std::get_if<AttachmentId>(&blob_ref_);
}

sync_pb::Attachment AttachmentMetadata::ToProto() const {
  sync_pb::Attachment proto;
  std::visit(absl::Overload{
                 [&proto](const TemporaryBlobId& id) {
                   proto.set_temporary_blob_id(id.value());
                 },
                 [&proto](const AttachmentId& id) {
                   proto.set_attachment_id(id.value());
                 },
             },
             blob_ref_);
  return proto;
}

size_t AttachmentMetadata::EstimateMemoryUsage() const {
  return std::visit(
      [](const auto& id) {
        return base::trace_event::EstimateMemoryUsage(id.value());
      },
      blob_ref_);
}

AttachmentMetadata::AttachmentMetadata(BlobRef blob_ref)
    : blob_ref_(std::move(blob_ref)) {}

void PrintTo(const AttachmentMetadata& attachment_metadata, std::ostream* os) {
  std::visit(absl::Overload{
                 [os](const AttachmentMetadata::TemporaryBlobId& id) {
                   *os << "{ temporary_blob_id: '" << id.value() << "' }";
                 },
                 [os](const AttachmentId& id) {
                   *os << "{ attachment_id: '" << id.value() << "' }";
                 },
             },
             attachment_metadata.blob_ref_);
}

}  // namespace syncer
