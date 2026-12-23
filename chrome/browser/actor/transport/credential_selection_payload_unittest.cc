// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/credential_selection_payload.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/common/actor_webui.mojom-shared.h"
#include "components/actor/transport/proto/credential_selection_picker.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

gfx::Image MakeSolidImage(int width, int height, SkColor color) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(color);
  return gfx::Image::CreateFrom1xBitmap(bitmap);
}

SkBitmap DecodePng(const std::string& bytes) {
  return gfx::PNGCodec::Decode(base::as_byte_span(bytes));
}

actor_login::Credential MakePasswordCredential(
    int32_t id,
    const std::string& username,
    const std::string& source_site_or_app,
    const url::Origin& request_origin) {
  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(id);
  cred.username = base::UTF8ToUTF16(username);
  cred.source_site_or_app = base::UTF8ToUTF16(source_site_or_app);
  cred.request_origin = request_origin;
  cred.type = actor_login::CredentialType::kPassword;
  return cred;
}

actor_login::Credential MakeFederatedCredential(
    int32_t id,
    const std::string& username,
    const std::string& idp_display,
    const url::Origin& request_origin,
    gfx::Image account_picture,
    gfx::Image brand_icon) {
  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(id);
  cred.username = base::UTF8ToUTF16(username);
  cred.source_site_or_app = base::UTF8ToUTF16(idp_display);
  cred.request_origin = request_origin;
  cred.type = actor_login::CredentialType::kFederated;
  actor_login::FederationDetail detail;
  detail.idp_origin = url::Origin::Create(GURL("https://idp.example.com"));
  detail.account_id = "acct-1";
  detail.account_picture = std::move(account_picture);
  detail.brand_icon = std::move(brand_icon);
  cred.federation_detail = std::move(detail);
  return cred;
}

TEST(CredentialSelectionPayloadTest, RejectsInvalidInputs) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const base::Time valid_expiry =
      base::Time::UnixEpoch() + base::Seconds(1700000000);
  const std::vector<actor_login::Credential> single_cred = {
      MakePasswordCredential(1, "alice", "https://example.com", origin)};

  // Empty credentials.
  EXPECT_FALSE(BuildCredentialSelectionPayload({}, /*icons=*/{}, valid_expiry));

  // Opaque origin.
  EXPECT_FALSE(BuildCredentialSelectionPayload(
      {MakePasswordCredential(1, "alice", "https://example.com",
                              url::Origin())},
      /*icons=*/{}, valid_expiry));

  // Mismatched origins across credentials.
  EXPECT_FALSE(BuildCredentialSelectionPayload(
      {MakePasswordCredential(1, "alice", "https://example.com", origin),
       MakePasswordCredential(
           2, "bob", "https://other.example",
           url::Origin::Create(GURL("https://other.example")))},
      /*icons=*/{}, valid_expiry));

  // Invalid expire times: null, min, max, epoch, pre-epoch, sub-second epoch,
  // and beyond the `google.protobuf.Timestamp` maximum (9999-12-31T23:59:59Z).
  constexpr int64_t kMaxTimestampSeconds = 253402300799;
  EXPECT_FALSE(
      BuildCredentialSelectionPayload(single_cred, /*icons=*/{}, base::Time()));
  EXPECT_FALSE(BuildCredentialSelectionPayload(single_cred, /*icons=*/{},
                                               base::Time::Min()));
  EXPECT_FALSE(BuildCredentialSelectionPayload(single_cred, /*icons=*/{},
                                               base::Time::Max()));
  EXPECT_FALSE(BuildCredentialSelectionPayload(
      single_cred, /*icons=*/{}, base::Time::Max() - base::Seconds(1)));
  EXPECT_FALSE(BuildCredentialSelectionPayload(single_cred, /*icons=*/{},
                                               base::Time::UnixEpoch()));
  EXPECT_FALSE(BuildCredentialSelectionPayload(
      single_cred, /*icons=*/{}, base::Time::UnixEpoch() - base::Seconds(10)));
  EXPECT_FALSE(BuildCredentialSelectionPayload(
      single_cred, /*icons=*/{},
      base::Time::UnixEpoch() + base::Milliseconds(500)));
  EXPECT_FALSE(BuildCredentialSelectionPayload(
      single_cred, /*icons=*/{},
      base::Time::UnixEpoch() + base::Seconds(kMaxTimestampSeconds + 1)));
}

TEST(CredentialSelectionPayloadTest, BuildsPasswordAndFederatedChoices) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://www.example.com"));
  const base::Time expire_time = base::Time::UnixEpoch() +
                                 base::Seconds(1700000123) +
                                 base::Milliseconds(789);

  std::vector<actor_login::Credential> credentials;
  credentials.push_back(MakePasswordCredential(
      11, "alice@example.com", "https://www.example.com/login", origin));
  credentials.push_back(
      MakePasswordCredential(12, "", "https://www.example.com/login", origin));
  credentials.push_back(
      MakeFederatedCredential(13, "alice.fed@gmail.com", "accounts.google.com",
                              origin, MakeSolidImage(48, 48, SK_ColorBLUE),
                              MakeSolidImage(24, 24, SK_ColorRED)));

  base::flat_map<std::string, gfx::Image> icons;
  icons["https://www.example.com/"] = MakeSolidImage(16, 16, SK_ColorGREEN);

  std::optional<CredentialSelectionPayload> payload =
      BuildCredentialSelectionPayload(credentials, icons, expire_time);
  ASSERT_TRUE(payload.has_value());

  // Whole-second truncated expiry.
  EXPECT_EQ(payload->expire_time,
            base::Time::UnixEpoch() + base::Seconds(1700000123));
  EXPECT_EQ(payload->picker.request_origin(), "https://www.example.com");
  EXPECT_EQ(payload->picker.expire_time().seconds(), 1700000123);
  EXPECT_EQ(payload->picker.expire_time().nanos(), 0);
  ASSERT_EQ(payload->picker.choices_size(), 3);
  EXPECT_EQ(payload->choice_map.size(), 6u);

  // Verify wire round-trip preserves explicit presence (including empty
  // username).
  std::string serialized;
  ASSERT_TRUE(payload->picker.SerializeToString(&serialized));
  proto::CredentialSelectionPicker parsed;
  ASSERT_TRUE(parsed.ParseFromString(serialized));
  ASSERT_EQ(parsed.choices_size(), 3);

  // Choice 0: password with favicon.
  const auto& c0 = parsed.choices(0);
  EXPECT_EQ(c0.username(), "alice@example.com");
  EXPECT_EQ(c0.source_site_or_app(), "https://www.example.com/login");
  EXPECT_EQ(c0.credential_type(),
            proto::CredentialSelectionPicker::CredentialChoice::
                CREDENTIAL_TYPE_PASSWORD);
  EXPECT_TRUE(base::Uuid::ParseLowercase(c0.allow_once_choice_id()).is_valid());
  EXPECT_TRUE(
      base::Uuid::ParseLowercase(c0.allow_always_choice_id()).is_valid());
  EXPECT_NE(c0.allow_once_choice_id(), c0.allow_always_choice_id());
  ASSERT_TRUE(c0.has_primary_icon_png());
  EXPECT_FALSE(c0.has_secondary_badge_png());
  SkBitmap decoded_favicon = DecodePng(c0.primary_icon_png());
  EXPECT_EQ(decoded_favicon.width(), 16);
  EXPECT_EQ(decoded_favicon.height(), 16);

  // Choice 1: password with empty username retains explicit presence on wire.
  const auto& c1 = parsed.choices(1);
  EXPECT_TRUE(c1.has_username());
  EXPECT_EQ(c1.username(), "");

  // Choice 2: federated with scaled avatar (24px) and badge (12px).
  const auto& c2 = parsed.choices(2);
  EXPECT_EQ(c2.username(), "alice.fed@gmail.com");
  EXPECT_EQ(c2.source_site_or_app(), "accounts.google.com");
  EXPECT_EQ(c2.credential_type(),
            proto::CredentialSelectionPicker::CredentialChoice::
                CREDENTIAL_TYPE_FEDERATED);
  ASSERT_TRUE(c2.has_primary_icon_png());
  ASSERT_TRUE(c2.has_secondary_badge_png());
  SkBitmap decoded_avatar = DecodePng(c2.primary_icon_png());
  EXPECT_EQ(decoded_avatar.width(), kPrimaryIconMaxDimensionPx);
  EXPECT_EQ(decoded_avatar.height(), kPrimaryIconMaxDimensionPx);
  SkBitmap decoded_badge = DecodePng(c2.secondary_badge_png());
  EXPECT_EQ(decoded_badge.width(), kSecondaryBadgeMaxDimensionPx);
  EXPECT_EQ(decoded_badge.height(), kSecondaryBadgeMaxDimensionPx);

  // Choice map resolves each choice ID to its exact credential + duration.
  const std::vector<int32_t> expected_ids = {11, 12, 13};
  for (size_t i = 0; i < expected_ids.size(); ++i) {
    const auto& choice = payload->picker.choices(i);
    auto once_it = payload->choice_map.find(choice.allow_once_choice_id());
    ASSERT_NE(once_it, payload->choice_map.end());
    EXPECT_EQ(once_it->second.credential_id,
              actor_login::Credential::Id(expected_ids[i]));
    EXPECT_EQ(once_it->second.permission_duration,
              webui::mojom::UserGrantedPermissionDuration::kOneTime);

    auto always_it = payload->choice_map.find(choice.allow_always_choice_id());
    ASSERT_NE(always_it, payload->choice_map.end());
    EXPECT_EQ(always_it->second.credential_id,
              actor_login::Credential::Id(expected_ids[i]));
    EXPECT_EQ(always_it->second.permission_duration,
              webui::mojom::UserGrantedPermissionDuration::kAlwaysAllow);
  }
}

TEST(CredentialSelectionPayloadTest, CapsAtTwentyFiveChoicesInOrder) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const base::Time expire_time =
      base::Time::UnixEpoch() + base::Seconds(1700000000);

  std::vector<actor_login::Credential> credentials;
  for (int i = 0; i < 30; ++i) {
    credentials.push_back(
        MakePasswordCredential(100 + i, "user" + base::NumberToString(i),
                               "https://example.com", origin));
  }

  std::optional<CredentialSelectionPayload> payload =
      BuildCredentialSelectionPayload(credentials, /*icons=*/{}, expire_time);
  ASSERT_TRUE(payload.has_value());
  ASSERT_EQ(payload->picker.choices_size(),
            static_cast<int>(kMaxCredentialSelectionChoices));
  EXPECT_EQ(payload->choice_map.size(), kMaxCredentialSelectionChoices * 2);
  EXPECT_EQ(payload->picker.choices(0).username(), "user0");
  EXPECT_EQ(
      payload->picker.choices(kMaxCredentialSelectionChoices - 1).username(),
      "user24");
}

TEST(CredentialSelectionPayloadTest,
     IconResizingPreservesAspectRatioAndHandlesEdgeCases) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const base::Time expire_time =
      base::Time::UnixEpoch() + base::Seconds(1700000000);

  std::vector<actor_login::Credential> credentials;
  // Non-URL password source (app credential) should not match a raw UTF-8 key
  // placed in `icons` for a federated brand icon.
  credentials.push_back(MakePasswordCredential(1, "app-user", "MyApp", origin));
  // Federated with non-square landscape avatar (64x32 -> 24x12) and portrait
  // badge (16x32 -> 6x12).
  credentials.push_back(
      MakeFederatedCredential(2, "fed-user", "idp.example.com", origin,
                              MakeSolidImage(64, 32, SK_ColorCYAN),
                              MakeSolidImage(16, 32, SK_ColorMAGENTA)));
  // Federated with empty images omits both icon fields.
  credentials.push_back(MakeFederatedCredential(
      3, "no-icons", "idp.example.com", origin, gfx::Image(), gfx::Image()));
  // Federated without `federation_detail` omits both icon fields safely.
  {
    actor_login::Credential missing_detail =
        MakePasswordCredential(4, "fed-no-detail", "idp.example.com", origin);
    missing_detail.type = actor_login::CredentialType::kFederated;
    credentials.push_back(std::move(missing_detail));
  }
  // Extreme aspect ratios clamp the smaller edge to a 1px floor (100x1 -> 24x1,
  // 1x100 -> 1x12).
  credentials.push_back(
      MakeFederatedCredential(5, "extreme-icons", "idp.example.com", origin,
                              MakeSolidImage(100, 1, SK_ColorCYAN),
                              MakeSolidImage(1, 100, SK_ColorMAGENTA)));

  base::flat_map<std::string, gfx::Image> icons;
  icons["MyApp"] = MakeSolidImage(16, 16, SK_ColorYELLOW);

  std::optional<CredentialSelectionPayload> payload =
      BuildCredentialSelectionPayload(credentials, icons, expire_time);
  ASSERT_TRUE(payload.has_value());
  ASSERT_EQ(payload->picker.choices_size(), 5);

  EXPECT_FALSE(payload->picker.choices(0).has_primary_icon_png());

  ASSERT_TRUE(payload->picker.choices(1).has_primary_icon_png());
  SkBitmap avatar = DecodePng(payload->picker.choices(1).primary_icon_png());
  EXPECT_EQ(avatar.width(), 24);
  EXPECT_EQ(avatar.height(), 12);

  ASSERT_TRUE(payload->picker.choices(1).has_secondary_badge_png());
  SkBitmap badge = DecodePng(payload->picker.choices(1).secondary_badge_png());
  EXPECT_EQ(badge.width(), 6);
  EXPECT_EQ(badge.height(), 12);

  EXPECT_FALSE(payload->picker.choices(2).has_primary_icon_png());
  EXPECT_FALSE(payload->picker.choices(2).has_secondary_badge_png());

  EXPECT_FALSE(payload->picker.choices(3).has_primary_icon_png());
  EXPECT_FALSE(payload->picker.choices(3).has_secondary_badge_png());

  ASSERT_TRUE(payload->picker.choices(4).has_primary_icon_png());
  SkBitmap wide_avatar =
      DecodePng(payload->picker.choices(4).primary_icon_png());
  EXPECT_EQ(wide_avatar.width(), kPrimaryIconMaxDimensionPx);
  EXPECT_EQ(wide_avatar.height(), 1);

  ASSERT_TRUE(payload->picker.choices(4).has_secondary_badge_png());
  SkBitmap tall_badge =
      DecodePng(payload->picker.choices(4).secondary_badge_png());
  EXPECT_EQ(tall_badge.width(), 1);
  EXPECT_EQ(tall_badge.height(), kSecondaryBadgeMaxDimensionPx);
}

TEST(CredentialSelectionPayloadTest,
     SetExpireTimeTruncatesAndRejectsInvalidTimes) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const base::Time initial_expire =
      base::Time::UnixEpoch() + base::Seconds(1700000000);
  std::optional<CredentialSelectionPayload> payload =
      BuildCredentialSelectionPayload(
          {MakePasswordCredential(1, "alice", "https://example.com", origin)},
          /*icons=*/{}, initial_expire);
  ASSERT_TRUE(payload.has_value());

  // Sub-second precision is truncated to whole seconds.
  const base::Time updated_expire = base::Time::UnixEpoch() +
                                    base::Seconds(1700001800) +
                                    base::Milliseconds(750);
  EXPECT_TRUE(
      SetCredentialSelectionPayloadExpireTime(*payload, updated_expire));
  EXPECT_EQ(payload->expire_time,
            base::Time::UnixEpoch() + base::Seconds(1700001800));
  EXPECT_EQ(payload->picker.expire_time().seconds(), 1700001800);
  EXPECT_EQ(payload->picker.expire_time().nanos(), 0);

  // Exact `google.protobuf.Timestamp` maximum (`9999-12-31T23:59:59Z`) is
  // accepted (with sub-second truncation).
  constexpr int64_t kMaxTimestampSeconds = 253402300799;
  EXPECT_TRUE(SetCredentialSelectionPayloadExpireTime(
      *payload, base::Time::UnixEpoch() + base::Seconds(kMaxTimestampSeconds) +
                    base::Milliseconds(999)));
  EXPECT_EQ(payload->expire_time,
            base::Time::UnixEpoch() + base::Seconds(kMaxTimestampSeconds));
  EXPECT_EQ(payload->picker.expire_time().seconds(), kMaxTimestampSeconds);
  EXPECT_EQ(payload->picker.expire_time().nanos(), 0);

  // Restore `updated_expire` before verifying invalid values leave the payload
  // unchanged.
  ASSERT_TRUE(
      SetCredentialSelectionPayloadExpireTime(*payload, updated_expire));

  // Invalid expire times return false and leave the payload unchanged.
  for (base::Time invalid : {
           base::Time(),
           base::Time::Min(),
           base::Time::Max(),
           base::Time::Max() - base::Seconds(1),
           base::Time::UnixEpoch(),
           base::Time::UnixEpoch() + base::Milliseconds(999),
           base::Time::UnixEpoch() - base::Seconds(1),
           base::Time::UnixEpoch() + base::Seconds(kMaxTimestampSeconds + 1),
       }) {
    EXPECT_FALSE(SetCredentialSelectionPayloadExpireTime(*payload, invalid));
    EXPECT_EQ(payload->expire_time,
              base::Time::UnixEpoch() + base::Seconds(1700001800));
    EXPECT_EQ(payload->picker.expire_time().seconds(), 1700001800);
  }
}

}  // namespace
}  // namespace actor
