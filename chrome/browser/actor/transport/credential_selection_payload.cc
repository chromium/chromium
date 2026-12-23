// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/credential_selection_payload.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/logging.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

proto::CredentialSelectionPicker::CredentialChoice::CredentialType
ToProtoCredentialType(actor_login::CredentialType type) {
  switch (type) {
    case actor_login::CredentialType::kPassword:
      return proto::CredentialSelectionPicker::CredentialChoice::
          CREDENTIAL_TYPE_PASSWORD;
    case actor_login::CredentialType::kFederated:
      return proto::CredentialSelectionPicker::CredentialChoice::
          CREDENTIAL_TYPE_FEDERATED;
  }
}

std::optional<std::string> EncodeIconPng(const gfx::Image& image,
                                         int max_dimension_px) {
  if (image.IsEmpty()) {
    return std::nullopt;
  }

  SkBitmap bitmap = image.AsBitmap();
  if (bitmap.empty() || bitmap.drawsNothing() || bitmap.width() <= 0 ||
      bitmap.height() <= 0) {
    return std::nullopt;
  }

  if (bitmap.width() > max_dimension_px || bitmap.height() > max_dimension_px) {
    const int src_width = bitmap.width();
    const int src_height = bitmap.height();
    int dst_width = src_width;
    int dst_height = src_height;
    if (src_width >= src_height) {
      dst_width = max_dimension_px;
      dst_height = std::max(
          1, static_cast<int>(std::lround(static_cast<double>(src_height) *
                                          max_dimension_px / src_width)));
    } else {
      dst_height = max_dimension_px;
      dst_width = std::max(
          1, static_cast<int>(std::lround(static_cast<double>(src_width) *
                                          max_dimension_px / src_height)));
    }

    bitmap = skia::ImageOperations::Resize(
        bitmap, skia::ImageOperations::RESIZE_BEST, dst_width, dst_height);
    if (bitmap.empty() || bitmap.drawsNothing()) {
      return std::nullopt;
    }
  }

  std::optional<std::vector<uint8_t>> encoded =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                        /*discard_transparency=*/false);
  if (!encoded || encoded->empty()) {
    return std::nullopt;
  }
  return std::string(encoded->begin(), encoded->end());
}

}  // namespace

CredentialSelectionPayload::CredentialSelectionPayload() = default;
CredentialSelectionPayload::CredentialSelectionPayload(
    CredentialSelectionPayload&&) noexcept = default;
CredentialSelectionPayload& CredentialSelectionPayload::operator=(
    CredentialSelectionPayload&&) noexcept = default;
CredentialSelectionPayload::~CredentialSelectionPayload() = default;

bool SetCredentialSelectionPayloadExpireTime(
    CredentialSelectionPayload& payload,
    base::Time expire_time) {
  if (expire_time.is_null() || expire_time.is_min() || expire_time.is_max() ||
      expire_time <= base::Time::UnixEpoch()) {
    return false;
  }

  // Upper bound for `google.protobuf.Timestamp` (`9999-12-31T23:59:59Z`).
  static constexpr int64_t kMaxTimestampSeconds = 253402300799;
  const int64_t expire_seconds =
      (expire_time - base::Time::UnixEpoch()).InSeconds();
  if (expire_seconds <= 0 || expire_seconds > kMaxTimestampSeconds) {
    return false;
  }

  payload.expire_time = base::Time::UnixEpoch() + base::Seconds(expire_seconds);
  payload.picker.mutable_expire_time()->set_seconds(expire_seconds);
  payload.picker.mutable_expire_time()->set_nanos(0);
  return true;
}

std::optional<CredentialSelectionPayload> BuildCredentialSelectionPayload(
    const std::vector<actor_login::Credential>& credentials,
    const base::flat_map<std::string, gfx::Image>& icons,
    base::Time expire_time) {
  if (credentials.empty()) {
    return std::nullopt;
  }

  const url::Origin& request_origin = credentials.front().request_origin;
  if (request_origin.opaque()) {
    return std::nullopt;
  }
  for (const actor_login::Credential& credential : credentials) {
    if (credential.request_origin != request_origin) {
      return std::nullopt;
    }
  }

  CredentialSelectionPayload result;
  if (!SetCredentialSelectionPayloadExpireTime(result, expire_time)) {
    return std::nullopt;
  }
  result.picker.set_request_origin(request_origin.Serialize());

  const size_t choice_count =
      std::min(credentials.size(), kMaxCredentialSelectionChoices);
  if (credentials.size() > kMaxCredentialSelectionChoices) {
    VLOG(1) << "Truncating credential selection payload from "
            << credentials.size() << " to " << kMaxCredentialSelectionChoices
            << " choices.";
  }

  for (size_t i = 0; i < choice_count; ++i) {
    const actor_login::Credential& credential = credentials[i];
    proto::CredentialSelectionPicker::CredentialChoice* choice =
        result.picker.add_choices();

    const std::string allow_once_id =
        base::Uuid::GenerateRandomV4().AsLowercaseString();
    const std::string allow_always_id =
        base::Uuid::GenerateRandomV4().AsLowercaseString();

    choice->set_allow_once_choice_id(allow_once_id);
    choice->set_allow_always_choice_id(allow_always_id);
    choice->set_username(base::UTF16ToUTF8(credential.username));
    choice->set_source_site_or_app(
        base::UTF16ToUTF8(credential.source_site_or_app));
    choice->set_credential_type(ToProtoCredentialType(credential.type));

    CHECK(result.choice_map
              .emplace(
                  allow_once_id,
                  CredentialSelectionChoice{
                      .credential_id = credential.id,
                      .permission_duration =
                          webui::mojom::UserGrantedPermissionDuration::kOneTime,
                  })
              .second);
    CHECK(result.choice_map
              .emplace(allow_always_id,
                       CredentialSelectionChoice{
                           .credential_id = credential.id,
                           .permission_duration = webui::mojom::
                               UserGrantedPermissionDuration::kAlwaysAllow,
                       })
              .second);

    if (credential.type == actor_login::CredentialType::kPassword &&
        !credential.source_site_or_app.empty()) {
      const GURL source_url(credential.source_site_or_app);
      if (source_url.is_valid()) {
        const std::string icon_key = source_url.GetWithEmptyPath().spec();
        if (!icon_key.empty()) {
          if (const gfx::Image* icon = base::FindOrNull(icons, icon_key)) {
            if (std::optional<std::string> png =
                    EncodeIconPng(*icon, kPrimaryIconMaxDimensionPx)) {
              choice->set_primary_icon_png(std::move(*png));
            }
          }
        }
      }
    } else if (credential.type == actor_login::CredentialType::kFederated &&
               credential.federation_detail.has_value()) {
      if (std::optional<std::string> primary_png =
              EncodeIconPng(credential.federation_detail->account_picture,
                            kPrimaryIconMaxDimensionPx)) {
        choice->set_primary_icon_png(std::move(*primary_png));
      }
      if (std::optional<std::string> badge_png =
              EncodeIconPng(credential.federation_detail->brand_icon,
                            kSecondaryBadgeMaxDimensionPx)) {
        choice->set_secondary_badge_png(std::move(*badge_png));
      }
    }
  }

  return result;
}

}  // namespace actor
