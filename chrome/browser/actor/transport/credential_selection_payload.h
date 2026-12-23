// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_CREDENTIAL_SELECTION_PAYLOAD_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_CREDENTIAL_SELECTION_PAYLOAD_H_

#include <stddef.h>

#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/time/time.h"
#include "chrome/common/actor_webui.mojom-shared.h"
#include "components/actor/transport/proto/credential_selection_picker.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "ui/gfx/image/image.h"

namespace actor {

// Maximum number of candidate credentials included in a single
// `CredentialSelectionPicker` payload, matching the limit enforced by the
// consumer.
inline constexpr size_t kMaxCredentialSelectionChoices = 25;

// Maximum edge length (in pixels) for encoded PNG icons inside
// `CredentialSelectionPicker::CredentialChoice`.
inline constexpr int kPrimaryIconMaxDimensionPx = 24;
inline constexpr int kSecondaryBadgeMaxDimensionPx = 12;

// RAM-only mapping target for an opaque choice UUID in a credential selection
// yield.
struct CredentialSelectionChoice {
  actor_login::Credential::Id credential_id;
  webui::mojom::UserGrantedPermissionDuration permission_duration =
      webui::mojom::UserGrantedPermissionDuration::kOneTime;
};

// Result of serializing candidate credentials into a
// `CredentialSelectionPicker` payload alongside its RAM-only choice ID
// resolution map.
struct CredentialSelectionPayload {
  CredentialSelectionPayload();
  CredentialSelectionPayload(CredentialSelectionPayload&&) noexcept;
  CredentialSelectionPayload& operator=(CredentialSelectionPayload&&) noexcept;
  ~CredentialSelectionPayload();

  // Proto to serialize and upload into encrypted TabContext storage.
  proto::CredentialSelectionPicker picker;
  // Whole-second truncated expiration timestamp matching `picker.expire_time`.
  // Callers should use this same timestamp for
  // `UserYield.expiration_timestamp_sec`.
  base::Time expire_time;
  // Maps each generated `allow_once_choice_id` and `allow_always_choice_id` to
  // its corresponding (`credential_id`, `permission_duration`). Kept strictly
  // in Chrome RAM.
  base::flat_map<std::string, CredentialSelectionChoice> choice_map;
};

// Updates `payload.expire_time` and `payload.picker.expire_time` using
// whole-second truncation. Returns false (leaving `payload` unchanged) if
// `expire_time` is null, min, max, not strictly after the Unix epoch, or after
// the `google.protobuf.Timestamp` maximum (`9999-12-31T23:59:59Z`) after
// whole-second truncation.
bool SetCredentialSelectionPayloadExpireTime(
    CredentialSelectionPayload& payload,
    base::Time expire_time);

// Builds a `CredentialSelectionPicker` payload and its RAM-only choice map from
// `credentials` and pre-fetched `icons`.
//
// For password credentials, `icons` is keyed by
// `GURL(credential.source_site_or_app).GetWithEmptyPath().spec()` (including
// the trailing slash, matching `AttemptLoginTool::OnIconFetched()`). For
// federated credentials, `icons` is ignored; `primary_icon_png` and
// `secondary_badge_png` are read directly from `credential.federation_detail`
// (`account_picture` and `brand_icon`).
//
// The caller is responsible for choosing `expire_time` within the allowed yield
// lifetime (for example, strictly after now and at most 24 hours ahead).
// Returns `std::nullopt` if `credentials` is empty, any credential has an
// opaque or mismatched `request_origin`, or `expire_time` is null, min, max,
// not strictly after the Unix epoch, or after the `google.protobuf.Timestamp`
// maximum (`9999-12-31T23:59:59Z`) after whole-second truncation.
std::optional<CredentialSelectionPayload> BuildCredentialSelectionPayload(
    const std::vector<actor_login::Credential>& credentials,
    const base::flat_map<std::string, gfx::Image>& icons,
    base::Time expire_time);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_CREDENTIAL_SELECTION_PAYLOAD_H_
