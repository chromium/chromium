// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/controlled_frame/controlled_frame_media_permission_cache.h"

#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace controlled_frame {

class ControlledFrameMediaPermissionCacheTest : public testing::Test {
 protected:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    cache_ =
        std::make_unique<ControlledFrameMediaPermissionCache>(profile_.get());
  }

  void TearDown() override { cache_->Shutdown(); }

  TestingProfile* profile() { return profile_.get(); }
  ControlledFrameMediaPermissionCache* cache() { return cache_.get(); }
  HostContentSettingsMap* hcsm() {
    return HostContentSettingsMapFactory::GetForProfile(profile_.get());
  }

  void SetSetting(const url::Origin& origin,
                  ContentSettingsType type,
                  ContentSetting setting) {
    hcsm()->SetContentSettingDefaultScope(origin.GetURL(), origin.GetURL(),
                                          type, setting);
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<ControlledFrameMediaPermissionCache> cache_;
};

TEST_F(ControlledFrameMediaPermissionCacheTest, AddAndCheckPermission) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));
  url::Origin other = url::Origin::Create(GURL("https://other.example.com"));

  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));

  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);

  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_FALSE(cache()->HasPermission(embedder, other,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_FALSE(cache()->HasPermission(other, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));

  // Opaque origins must never be cached.
  url::Origin opaque;
  cache()->AddPermission(opaque, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, opaque,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  EXPECT_FALSE(cache()->HasPermission(opaque, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_FALSE(cache()->HasPermission(embedder, opaque,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
}

TEST_F(ControlledFrameMediaPermissionCacheTest, ClearsOnCameraSettingChanged) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin other_embedder =
      url::Origin::Create(GURL("https://other-embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW);
  SetSetting(other_embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);

  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_MIC);
  cache()->AddPermission(other_embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_BLOCK);

  // Only the revoked camera grant for `embedder` should be evicted.
  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(cache()->HasPermission(other_embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

TEST_F(ControlledFrameMediaPermissionCacheTest, ClearsOnMicSettingChanged) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW);

  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_MIC);

  // Resetting to DEFAULT (ASK) also revokes the embedder's permission.
  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_DEFAULT);

  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

TEST_F(ControlledFrameMediaPermissionCacheTest,
       DoesNotClearOnMetadataUpdateWhenStillAllowed) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  ASSERT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));

  // Background `UnusedSitePermissionsManager` last-visited backfills and media
  // capture last-used updates fire `OnContentSettingChanged` without revoking
  // `CONTENT_SETTING_ALLOW`.
  hcsm()->UpdateLastVisitedTime(
      ContentSettingsPattern::FromURLNoWildcard(embedder.GetURL()),
      ContentSettingsPattern::Wildcard(),
      ContentSettingsType::MEDIASTREAM_CAMERA);
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));

  hcsm()->UpdateLastUsedTime(embedder.GetURL(), embedder.GetURL(),
                             ContentSettingsType::MEDIASTREAM_CAMERA,
                             base::Time::Now());
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

TEST_F(ControlledFrameMediaPermissionCacheTest,
       DoesNotClearOnUnrelatedSettingChanged) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));
  url::Origin unrelated =
      url::Origin::Create(GURL("https://unrelated.example.com"));

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);

  SetSetting(embedder, ContentSettingsType::COOKIES, CONTENT_SETTING_BLOCK);
  SetSetting(requesting, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_BLOCK);
  SetSetting(unrelated, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_BLOCK);

  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

TEST_F(ControlledFrameMediaPermissionCacheTest,
       ClearsOnClearSettingsForOneType) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_MIC);

  hcsm()->ClearSettingsForOneType(ContentSettingsType::MEDIASTREAM_CAMERA);

  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_MIC));
}

TEST_F(ControlledFrameMediaPermissionCacheTest, RemovePermission) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));
  url::Origin other = url::Origin::Create(GURL("https://other.example.com"));

  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_MIC);
  cache()->AddPermission(embedder, other,
                         ContentSettingsType::MEDIASTREAM_CAMERA);

  cache()->RemovePermission(embedder, requesting,
                            ContentSettingsType::MEDIASTREAM_CAMERA);

  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(cache()->HasPermission(embedder, other,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

TEST_F(ControlledFrameMediaPermissionCacheTest,
       DoesNotEvictWhenAllowedByDevicePolicy) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));

  // Embedder has no HostContentSettingsMap ALLOW entry, only enterprise URL
  // allowlist policies.
  profile()->GetPrefs()->SetList(
      prefs::kVideoCaptureAllowedUrls,
      base::ListValue().Append(embedder.GetURL().spec()));
  profile()->GetPrefs()->SetList(
      prefs::kAudioCaptureAllowedUrls,
      base::ListValue().Append(embedder.GetURL().spec()));

  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_MIC);

  // Content setting changes must not spuriously evict entries allowed by
  // enterprise policy.
  hcsm()->ClearSettingsForOneType(ContentSettingsType::MEDIASTREAM_CAMERA);
  hcsm()->ClearSettingsForOneType(ContentSettingsType::MEDIASTREAM_MIC);
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_MIC));

  // Removing the embedder from the allowlist pref evicts only that type.
  profile()->GetPrefs()->SetList(prefs::kVideoCaptureAllowedUrls,
                                 base::ListValue());
  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_MIC));

  profile()->GetPrefs()->SetList(prefs::kAudioCaptureAllowedUrls,
                                 base::ListValue());
  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_MIC));
}

TEST_F(ControlledFrameMediaPermissionCacheTest,
       EvictsWhenDeniedByDevicePolicy) {
  url::Origin embedder =
      url::Origin::Create(GURL("https://embedder.example.com"));
  url::Origin requesting =
      url::Origin::Create(GURL("https://requesting.example.com"));

  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  SetSetting(embedder, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_CAMERA);
  cache()->AddPermission(embedder, requesting,
                         ContentSettingsType::MEDIASTREAM_MIC);

  // Disabling video capture by enterprise policy overrides HCSM ALLOW and
  // evicts only camera entries.
  profile()->GetPrefs()->SetBoolean(prefs::kVideoCaptureAllowed, false);
  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(cache()->HasPermission(embedder, requesting,
                                     ContentSettingsType::MEDIASTREAM_MIC));

  // Disabling audio capture evicts mic entries as well.
  profile()->GetPrefs()->SetBoolean(prefs::kAudioCaptureAllowed, false);
  EXPECT_FALSE(cache()->HasPermission(embedder, requesting,
                                      ContentSettingsType::MEDIASTREAM_MIC));
}

}  // namespace controlled_frame
