// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/permissions/google_search_host_override_permissions.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/safety_hub/abusive_notification_permissions_manager.h"
#include "chrome/browser/ui/safety_hub/safety_hub_util.h"
#include "chrome/browser/ui/safety_hub/unused_site_permissions_manager.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_constraints.h"
#include "components/content_settings/core/common/content_settings_enums.mojom.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/features.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/google/core/common/search_host_override.h"
#include "components/permissions/constants.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "url/gurl.h"

namespace permissions {
namespace {

constexpr char kOverrideHost[] = "alt.google.com";

enum class OverrideState {
  // No feature or field trial configures the override, as for clients outside
  // the study.
  kNotConfigured,
  kDisabled,
  // Enabled on `kOverrideHost`.
  kEnabled,
};

// Sets the override to `override_state`, and sets
// kApproximateGeolocationPermission if `approximate_geolocation` has a value.
base::test::ScopedFeatureList CreateFeatureList(
    OverrideState override_state,
    std::optional<bool> approximate_geolocation) {
  base::test::ScopedFeatureList feature_list;
  if (override_state == OverrideState::kNotConfigured) {
    CHECK(!approximate_geolocation.has_value());
    feature_list.InitWithEmptyFeatureAndFieldTrialLists();
    return feature_list;
  }
  std::vector<base::test::FeatureRefAndParams> enabled;
  std::vector<base::test::FeatureRef> disabled;
  if (override_state == OverrideState::kEnabled) {
    enabled.push_back({google_util::kGoogleSearchHostOverride,
                       {{google_util::kGoogleSearchHostOverrideHostname.name,
                         kOverrideHost}}});
  } else {
    disabled.push_back(google_util::kGoogleSearchHostOverride);
  }
  if (approximate_geolocation.has_value()) {
    if (*approximate_geolocation) {
      enabled.push_back(
          {content_settings::features::kApproximateGeolocationPermission, {}});
    } else {
      disabled.push_back(
          content_settings::features::kApproximateGeolocationPermission);
    }
  }
  feature_list.InitWithFeaturesAndParameters(enabled, disabled);
  return feature_list;
}

// Runs with the Google search host override explicitly disabled.
class GoogleSearchHostOverridePermissionsTest : public testing::Test {
 public:
  explicit GoogleSearchHostOverridePermissionsTest(
      OverrideState override_state = OverrideState::kDisabled,
      std::optional<bool> approximate_geolocation = std::nullopt)
      : feature_list_(
            CreateFeatureList(override_state, approximate_geolocation)) {
    // Created on first use, so that tests can set the default search engine
    // first.
    TemplateURLServiceFactory::GetInstance()->SetTestingFactory(
        &profile_,
        base::BindLambdaForTesting([this](content::BrowserContext* context) {
          template_url_service_created_ = true;
          return TemplateURLServiceFactory::BuildInstanceFor(context);
        }));
  }

 protected:
  ContentSetting GetSetting(const GURL& url, ContentSettingsType type) {
    return settings_map().GetContentSetting(url, url, type);
  }

  void SetSetting(
      const GURL& url,
      ContentSettingsType type,
      ContentSetting setting,
      const content_settings::ContentSettingConstraints& constraints = {}) {
    settings_map().SetContentSettingDefaultScope(url, url, type, setting,
                                                 constraints);
  }

  void Copy() { CopyGoogleSearchPermissionsToOverrideHost(profile_); }

  HostContentSettingsMap& settings_map() {
    return *HostContentSettingsMapFactory::GetForProfile(&profile_);
  }

  PrefService& prefs() { return *profile_.GetPrefs(); }

  sync_preferences::TestingPrefServiceSyncable& testing_prefs() {
    return *profile_.GetTestingPrefService();
  }

  TestingProfile& profile() { return profile_; }

  bool template_url_service_created() const {
    return template_url_service_created_;
  }

  // Returns whether the trial for the override has been activated.
  bool IsTrialActive() const {
    base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
        google_util::kGoogleSearchHostOverride);
    CHECK(trial);
    return base::FieldTrialList::IsTrialActive(trial->trial_name());
  }

  const GURL google_url_{"https://www.google.com/"};
  const GURL override_url_{base::StrCat({"https://", kOverrideHost, "/"})};

 private:
  // Declared first so that features are set before the task environment
  // starts threads and the profile reads them.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  bool template_url_service_created_ = false;
};

// Runs without any configuration of the Google search host override.
class GoogleSearchHostOverridePermissionsNotConfiguredTest
    : public GoogleSearchHostOverridePermissionsTest {
 public:
  GoogleSearchHostOverridePermissionsNotConfiguredTest()
      : GoogleSearchHostOverridePermissionsTest(OverrideState::kNotConfigured) {
  }
};

// Runs with the Google search host override on `kOverrideHost`.
class GoogleSearchHostOverridePermissionsEnabledTest
    : public GoogleSearchHostOverridePermissionsTest {
 public:
  GoogleSearchHostOverridePermissionsEnabledTest()
      : GoogleSearchHostOverridePermissionsTest(OverrideState::kEnabled) {}
};

// Runs with the override enabled and legacy ContentSettingsType::GEOLOCATION.
class GoogleSearchHostOverridePermissionsLegacyGeolocationTest
    : public GoogleSearchHostOverridePermissionsTest {
 public:
  GoogleSearchHostOverridePermissionsLegacyGeolocationTest()
      : GoogleSearchHostOverridePermissionsTest(
            OverrideState::kEnabled,
            /*approximate_geolocation=*/false) {}
};

// Runs with the override enabled and GEOLOCATION_WITH_OPTIONS.
class GoogleSearchHostOverridePermissionsGeolocationWithOptionsTest
    : public GoogleSearchHostOverridePermissionsTest {
 public:
  GoogleSearchHostOverridePermissionsGeolocationWithOptionsTest()
      : GoogleSearchHostOverridePermissionsTest(
            OverrideState::kEnabled,
            /*approximate_geolocation=*/true) {}
};

// Checks that nothing is copied while the override is off, even if an earlier
// run copied to an override host.
TEST_F(GoogleSearchHostOverridePermissionsTest, NoOpWhileOverrideIsOff) {
  prefs().SetString(kGoogleSearchHostOverridePermissionsCopiedHost,
                    kOverrideHost);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  Copy();
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ(kOverrideHost,
            prefs().GetString(kGoogleSearchHostOverridePermissionsCopiedHost));
}

// Checks that clients outside the study skip the copy without creating
// TemplateURLService.
TEST_F(GoogleSearchHostOverridePermissionsNotConfiguredTest,
       NoOpWithoutCreatingTemplateURLService) {
  ASSERT_FALSE(base::FeatureList::GetInstance()->IsFeatureOverridden(
      google_util::kGoogleSearchHostOverride.name));
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);

  Copy();
  EXPECT_FALSE(template_url_service_created());
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(prefs()
                  .GetString(kGoogleSearchHostOverridePermissionsCopiedHost)
                  .empty());
}

// Checks that grants and blocks for www.google.com are copied across camera,
// microphone, and notifications.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, CopiesDecisions) {
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  SetSetting(google_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_ALLOW);
  ASSERT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
  EXPECT_EQ(kOverrideHost,
            prefs().GetString(kGoogleSearchHostOverridePermissionsCopiedHost));
}

// Checks that legacy GEOLOCATION, which X-Geo depends on, is copied.
TEST_F(GoogleSearchHostOverridePermissionsLegacyGeolocationTest,
       CopiesGeolocation) {
  ASSERT_EQ(ContentSettingsType::GEOLOCATION,
            content_settings::GeolocationContentSettingsType());
  SetSetting(google_url_, ContentSettingsType::GEOLOCATION,
             CONTENT_SETTING_ALLOW);
  ASSERT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::GEOLOCATION));

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::GEOLOCATION));
}

// Checks that GEOLOCATION_WITH_OPTIONS (approximate/precise) is copied.
TEST_F(GoogleSearchHostOverridePermissionsGeolocationWithOptionsTest,
       CopiesGeolocationWithOptions) {
  ASSERT_EQ(ContentSettingsType::GEOLOCATION_WITH_OPTIONS,
            content_settings::GeolocationContentSettingsType());
  const PermissionSetting approximate_only =
      GeolocationSetting{PermissionOption::kAllowed, PermissionOption::kDenied};
  settings_map().SetPermissionSettingDefaultScope(
      google_url_, google_url_, ContentSettingsType::GEOLOCATION_WITH_OPTIONS,
      approximate_only);
  ASSERT_NE(approximate_only,
            settings_map().GetPermissionSetting(
                override_url_, override_url_,
                ContentSettingsType::GEOLOCATION_WITH_OPTIONS));

  Copy();
  EXPECT_EQ(approximate_only,
            settings_map().GetPermissionSetting(
                override_url_, override_url_,
                ContentSettingsType::GEOLOCATION_WITH_OPTIONS));
}

// Checks that non-durable grants (ONE_TIME and USER_SESSION) aren't copied.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, SkipsNonDurableGrants) {
  content_settings::ContentSettingConstraints one_time;
  one_time.set_session_model(content_settings::mojom::SessionModel::ONE_TIME);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW, one_time);

  content_settings::ContentSettingConstraints user_session;
  user_session.set_session_model(
      content_settings::mojom::SessionModel::USER_SESSION);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW, user_session);
  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(google_url_, ContentSettingsType::MEDIASTREAM_CAMERA));
  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC));

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that Safety Hub's last_visited auto-expiration tracking is preserved
// only for grants that had it enabled on www.google.com.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       PreservesSafetyHubAutoExpirationTracking) {
  content_settings::ContentSettingConstraints tracked;
  tracked.set_track_last_visit_for_autoexpiration(true);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW, tracked);

  content_settings::ContentSettingConstraints untracked;
  untracked.set_track_last_visit_for_autoexpiration(false);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_ALLOW, untracked);

  Copy();

  content_settings::SettingInfo mic_info;
  settings_map().GetWebsiteSetting(override_url_, override_url_,
                                   ContentSettingsType::MEDIASTREAM_MIC,
                                   &mic_info);
  EXPECT_FALSE(mic_info.metadata.last_visited().is_null());

  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_CAMERA));
  content_settings::SettingInfo camera_info;
  settings_map().GetWebsiteSetting(override_url_, override_url_,
                                   ContentSettingsType::MEDIASTREAM_CAMERA,
                                   &camera_info);
  EXPECT_TRUE(camera_info.metadata.last_visited().is_null());
}

// Checks that policy rules on www.google.com aren't copied as user rules.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, SkipsPolicyRules) {
  base::ListValue allowed;
  allowed.Append("https://www.google.com");
  testing_prefs().SetManagedPref(prefs::kManagedNotificationsAllowedForUrls,
                                 std::move(allowed));
  ASSERT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(google_url_, ContentSettingsType::NOTIFICATIONS));

  Copy();
  testing_prefs().RemoveManagedPref(prefs::kManagedNotificationsAllowedForUrls);
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
}

// Checks that a policy scoped to the override host prevents writing a latent
// user rule underneath it.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       SkipsWhenOverrideHostHasPolicyRule) {
  SetSetting(google_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_ALLOW);
  base::ListValue blocked;
  blocked.Append(base::StrCat({"https://", kOverrideHost}));
  testing_prefs().SetManagedPref(prefs::kManagedNotificationsBlockedForUrls,
                                 std::move(blocked));
  ASSERT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));

  Copy();
  testing_prefs().RemoveManagedPref(prefs::kManagedNotificationsBlockedForUrls);
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
}

// Checks that rules wider than www.google.com, which already apply to the
// override host, aren't copied.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, SkipsWiderRules) {
  const ContentSettingsPattern all_google =
      ContentSettingsPattern::FromString("[*.]google.com");
  settings_map().SetContentSettingCustomScope(
      all_google, ContentSettingsPattern::Wildcard(),
      ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);

  Copy();
  settings_map().SetContentSettingCustomScope(
      all_google, ContentSettingsPattern::Wildcard(),
      ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_DEFAULT);
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that a www.google.com decision is copied over a wider rule, which
// isn't scoped to the override host.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, CopiesOverWiderRule) {
  settings_map().SetContentSettingCustomScope(
      ContentSettingsPattern::FromString("[*.]google.com"),
      ContentSettingsPattern::Wildcard(), ContentSettingsType::MEDIASTREAM_MIC,
      CONTENT_SETTING_BLOCK);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW);
  ASSERT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that decisions the user already made on the override host are kept.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       KeepsOverrideHostDecisions) {
  SetSetting(google_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_ALLOW);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  SetSetting(override_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_BLOCK);

  Copy();
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that non-regular profiles (such as Incognito/OTR) are skipped without
// activating the field trial, while the regular profile activates it and
// copies.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       SkipsOffTheRecordProfileWithoutActivatingTrial) {
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  Profile* otr_profile =
      profile().GetPrimaryOTRProfile(/*create_if_needed=*/true);
  CopyGoogleSearchPermissionsToOverrideHost(*otr_profile);

  EXPECT_FALSE(IsTrialActive());
  EXPECT_TRUE(prefs()
                  .GetString(kGoogleSearchHostOverridePermissionsCopiedHost)
                  .empty());

  Copy();
  EXPECT_TRUE(IsTrialActive());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that a later change on the override host isn't undone, since the copy
// runs once per host.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, CopiesOnce) {
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  Copy();
  ASSERT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  SetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_DEFAULT);

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that the copy runs again when the override host changes.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, CopiesForNewHost) {
  prefs().SetString(kGoogleSearchHostOverridePermissionsCopiedHost,
                    "old.google.com");
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);

  Copy();
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

// Checks that nothing is copied, and the trial isn't activated, while the
// default search engine isn't Google.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       SkipsNonGoogleDefaultSearchEngineWithoutActivatingTrial) {
  testing_prefs().SetUserPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName,
      TemplateURLDataToDictionary(*TemplateURLDataFromPrepopulatedEngine(
          TemplateURLPrepopulateData::bing)));
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);

  Copy();
  EXPECT_FALSE(IsTrialActive());
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(prefs()
                  .GetString(kGoogleSearchHostOverridePermissionsCopiedHost)
                  .empty());
}

// Checks that nothing is copied, and the trial isn't activated, while policy
// sets Google as the default search engine. DefaultSearchPolicyHandler sets
// such an engine with a policy origin and without a prepopulate ID, so it isn't
// the built-in engine and the override doesn't apply to it.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest, SkipsGoogleSetByPolicy) {
  std::unique_ptr<TemplateURLData> google_data =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  google_data->prepopulate_id = 0;
  google_data->policy_origin =
      TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
  base::DictValue google = TemplateURLDataToDictionary(*google_data);
  google.Set(DefaultSearchManager::kDisabledByPolicy, false);
  testing_prefs().SetManagedPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName,
      std::move(google));
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);

  Copy();
  EXPECT_FALSE(IsTrialActive());
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(prefs()
                  .GetString(kGoogleSearchHostOverridePermissionsCopiedHost)
                  .empty());
}

// Checks that nothing is copied, and the trial isn't activated, when
// TemplateURLService is null (as in tests that don't register a testing
// factory for it).
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       SkipsWhenTemplateURLServiceIsNullWithoutActivatingTrial) {
  TemplateURLServiceFactory::GetInstance()->SetTestingFactory(
      &profile(), TemplateURLServiceFactory::TestingFactory{});
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);

  Copy();
  EXPECT_FALSE(IsTrialActive());
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(prefs()
                  .GetString(kGoogleSearchHostOverridePermissionsCopiedHost)
                  .empty());
}

// Checks that camera and microphone decisions aren't copied while the
// AudioCaptureAllowed* or VideoCaptureAllowed* policies apply to either host,
// so that they don't take effect once the policies are lifted.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       SkipsMediaUnderDevicePolicy) {
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_CAMERA,
             CONTENT_SETTING_BLOCK);
  SetSetting(google_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_ALLOW);
  // Denies the microphone on both hosts and allows the camera on the override
  // host only.
  testing_prefs().SetManagedPref(prefs::kAudioCaptureAllowed,
                                 base::Value(false));
  base::ListValue camera_allowed;
  camera_allowed.Append(base::StrCat({"https://", kOverrideHost}));
  testing_prefs().SetManagedPref(prefs::kVideoCaptureAllowedUrls,
                                 std::move(camera_allowed));

  Copy();
  testing_prefs().RemoveManagedPref(prefs::kAudioCaptureAllowed);
  testing_prefs().RemoveManagedPref(prefs::kVideoCaptureAllowedUrls);
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
}

// Checks that Safety Hub's revocation of unused permissions on the override
// host is kept, while notifications, which it doesn't cover, are copied.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       KeepsUnusedSiteRevocationOnOverrideHost) {
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_ALLOW);
  SetSetting(google_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_ALLOW);
  base::DictValue revoked;
  revoked.EnsureList(permissions::kRevokedKey)
      ->Append(UnusedSitePermissionsManager::ConvertContentSettingsTypeToKey(
          ContentSettingsType::MEDIASTREAM_MIC));
  settings_map().SetWebsiteSettingDefaultScope(
      override_url_, override_url_,
      ContentSettingsType::REVOKED_UNUSED_SITE_PERMISSIONS,
      base::Value(std::move(revoked)));

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(
      safety_hub_util::IsUrlRevokedUnusedSite(&settings_map(), override_url_));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
}

// Checks that Safety Hub's revocation of abusive notifications on the override
// host is kept, while other permissions are copied.
TEST_F(GoogleSearchHostOverridePermissionsEnabledTest,
       KeepsAbusiveNotificationRevocationOnOverrideHost) {
  SetSetting(google_url_, ContentSettingsType::NOTIFICATIONS,
             CONTENT_SETTING_ALLOW);
  SetSetting(google_url_, ContentSettingsType::MEDIASTREAM_MIC,
             CONTENT_SETTING_BLOCK);
  AbusiveNotificationPermissionsManager::
      SetRevokedAbusiveNotificationPermission(&settings_map(), override_url_,
                                              /*is_ignored=*/false);

  Copy();
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetSetting(override_url_, ContentSettingsType::NOTIFICATIONS));
  EXPECT_TRUE(safety_hub_util::IsUrlRevokedAbusiveNotification(&settings_map(),
                                                               override_url_));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetSetting(override_url_, ContentSettingsType::MEDIASTREAM_MIC));
}

}  // namespace
}  // namespace permissions
