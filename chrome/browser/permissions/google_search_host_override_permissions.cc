// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/permissions/google_search_host_override_permissions.h"

#include <string>

#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/media/webrtc/media_stream_device_permissions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/safety_hub/disruptive_notification_permissions_manager.h"
#include "chrome/browser/ui/safety_hub/safety_hub_util.h"
#include "components/content_settings/core/browser/content_settings_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_constraints.h"
#include "components/content_settings/core/common/content_settings_enums.mojom.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/google/core/common/google_util.h"
#include "components/google/core/common/search_host_override.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "url/gurl.h"

namespace permissions {

namespace {

// Returns whether the default search engine is the built-in Google engine,
// the only engine that the Google search host override applies to. Matches the
// check in TemplateURLRef::GetGoogleBaseURLValue(), which applies the override.
bool IsDefaultSearchEngineBuiltInGoogle(Profile& profile) {
  // TemplateURLServiceFactory::ServiceIsNULLWhileTesting() returns true.
  const TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  if (!template_url_service) {
    CHECK_IS_TEST();
    return false;
  }
  // Before TemplateURLService loads, this is the initial default search engine.
  const TemplateURL* default_search_engine =
      template_url_service->GetDefaultSearchProvider();
  // The default search engine is null when policy disables search.
  return default_search_engine &&
         default_search_engine->prepopulate_id() ==
             TemplateURLPrepopulateData::google.id &&
         !default_search_engine->CreatedByPolicy();
}

// Returns whether the AudioCaptureAllowed* or VideoCaptureAllowed* policies
// decide `type` for `url`. These apply outside HostContentSettingsMap, so a
// user rule copied under them would take effect only once the policy is
// lifted.
bool IsSetByDevicePolicy(const Profile& profile,
                         const GURL& url,
                         ContentSettingsType type) {
  if (type == ContentSettingsType::MEDIASTREAM_MIC) {
    return GetDevicePolicy(&profile, url, prefs::kAudioCaptureAllowed,
                           prefs::kAudioCaptureAllowedUrls) != POLICY_NOT_SET;
  }
  if (type == ContentSettingsType::MEDIASTREAM_CAMERA) {
    return GetDevicePolicy(&profile, url, prefs::kVideoCaptureAllowed,
                           prefs::kVideoCaptureAllowedUrls) != POLICY_NOT_SET;
  }
  return false;
}

// Returns whether Safety Hub has a revocation for `url` that a change to
// `type` would clear. RevokedPermissionsService treats any such change as the
// user's decision and removes the revocation, e.g. a camera change clears an
// unused-site revocation of the microphone.
bool HasSafetyHubRevocation(HostContentSettingsMap& settings_map,
                            const GURL& url,
                            ContentSettingsType type) {
  if (content_settings::IsPermissionEligibleForAutoRevocation(type) &&
      safety_hub_util::IsUrlRevokedUnusedSite(&settings_map, url)) {
    return true;
  }
  return type == ContentSettingsType::NOTIFICATIONS &&
         (safety_hub_util::IsUrlRevokedAbusiveNotification(&settings_map,
                                                           url) ||
          DisruptiveNotificationPermissionsManager::
              IsUrlRevokedDisruptiveNotification(&settings_map, url));
}

// Copies the user's decision for `type` from `google_url` to `override_url`,
// unless it shouldn't apply there.
void CopyDecision(const Profile& profile,
                  HostContentSettingsMap& settings_map,
                  const GURL& google_url,
                  const GURL& override_url,
                  ContentSettingsType type) {
  content_settings::SettingInfo google_info;
  base::Value value = settings_map.GetWebsiteSetting(google_url, google_url,
                                                     type, &google_info);
  // Copy only durable user decisions for www.google.com itself. Wider rules
  // already apply to the override host, and policy and extension rules
  // aren't the user's to copy.
  if (google_info.source != content_settings::SettingSource::kUser ||
      google_info.primary_pattern.Matches(override_url) ||
      google_info.metadata.session_model() !=
          content_settings::mojom::SessionModel::DURABLE) {
    return;
  }
  content_settings::SettingInfo override_info;
  settings_map.GetWebsiteSetting(override_url, override_url, type,
                                 &override_info);
  // Don't overwrite or shadow rules already scoped to the override host,
  // whatever their source.
  if (override_info.source != content_settings::SettingSource::kNone &&
      !override_info.primary_pattern.Matches(google_url)) {
    return;
  }
  // Keep enterprise device policies and Safety Hub revocations in effect.
  // Safety Hub revocations on www.google.com need no check: they reset the
  // revoked grants there, so those grants aren't copied.
  if (IsSetByDevicePolicy(profile, google_url, type) ||
      IsSetByDevicePolicy(profile, override_url, type) ||
      HasSafetyHubRevocation(settings_map, override_url, type)) {
    return;
  }
  // Keep Safety Hub's unused-permission tracking for grants that have it.
  content_settings::ContentSettingConstraints constraints;
  constraints.set_track_last_visit_for_autoexpiration(
      !google_info.metadata.last_visited().is_null());
  settings_map.SetWebsiteSettingDefaultScope(override_url, override_url, type,
                                             value, constraints);
}

}  // namespace

void RegisterGoogleSearchHostOverridePermissionsPrefs(
    user_prefs::PrefRegistrySyncable& registry) {
  registry.RegisterStringPref(kGoogleSearchHostOverridePermissionsCopiedHost,
                              std::string());
}

void CopyGoogleSearchPermissionsToOverrideHost(Profile& profile) {
  // TODO(crbug.com/601259301): Enable on Android once it's audited.
  if constexpr (BUILDFLAG(IS_ANDROID)) {
    return;
  }
  // Check the profile before the feature so that profiles not used for
  // browsing, such as Ash sign-in profiles, don't activate the trial.
  if (!profiles::IsRegularUserProfile(&profile)) {
    return;
  }
  // Clients outside the study skip creating TemplateURLService below. Unlike
  // checking whether the feature is enabled, this doesn't activate the trial.
  if (!base::FeatureList::GetInstance()->IsFeatureOverridden(
          google_util::kGoogleSearchHostOverride.name)) {
    return;
  }
  // Check the default search engine before the feature so that users of other
  // engines, which the override doesn't affect, don't activate the trial.
  if (!IsDefaultSearchEngineBuiltInGoogle(profile)) {
    return;
  }
  const std::string search_host_override =
      google_util::GetGoogleSearchHostOverride();
  if (search_host_override.empty()) {
    return;
  }
  PrefService& prefs = *profile.GetPrefs();
  // Copy only once, so that later changes on either host aren't undone.
  if (prefs.GetString(kGoogleSearchHostOverridePermissionsCopiedHost) ==
      search_host_override) {
    return;
  }
  prefs.SetString(kGoogleSearchHostOverridePermissionsCopiedHost,
                  search_host_override);

  HostContentSettingsMap& settings_map =
      *HostContentSettingsMapFactory::GetForProfile(&profile);
  // GetGoogleSearchHostOverride() is empty when --google-base-url is set, so
  // www.google.com is the Google base URL here.
  const GURL google_url(google_util::kGoogleHomepageURL);
  const GURL override_url(
      base::StrCat({"https://", search_host_override, "/"}));
  // The permissions that Google Search pages request.
  const ContentSettingsType types[] = {
      content_settings::GeolocationContentSettingsType(),
      ContentSettingsType::MEDIASTREAM_CAMERA,
      ContentSettingsType::MEDIASTREAM_MIC,
      ContentSettingsType::NOTIFICATIONS,
  };
  for (ContentSettingsType type : types) {
    CopyDecision(profile, settings_map, google_url, override_url, type);
  }
}

}  // namespace permissions
