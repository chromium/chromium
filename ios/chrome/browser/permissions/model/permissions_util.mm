// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_util.h"

#import "base/notreached.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/supervised_user/core/browser/family_link_user_capabilities.h"
#import "ios/chrome/browser/permissions/model/permissions.h"
#import "url/gurl.h"

bool IsMicOrCameraAccessSubjectToParentalControls(
    signin::IdentityManager* identity_manager,
    const HostContentSettingsMap* settings_map,
    NSArray<NSNumber*>* permissions) {
  if (!identity_manager || !settings_map ||
      supervised_user::IsPrimaryAccountSubjectToParentalControls(
          identity_manager) != signin::Tribool::kTrue) {
    return false;
  }

  if ([permissions containsObject:@(web::PermissionMicrophone)] &&
      settings_map->GetDefaultContentSetting(
          ContentSettingsType::MEDIASTREAM_MIC, /*provider_id=*/nullptr) ==
          ContentSetting::CONTENT_SETTING_BLOCK) {
    return true;
  }

  if ([permissions containsObject:@(web::PermissionCamera)] &&
      settings_map->GetDefaultContentSetting(
          ContentSettingsType::MEDIASTREAM_CAMERA, /*provider_id=*/nullptr) ==
          ContentSetting::CONTENT_SETTING_BLOCK) {
    return true;
  }

  return false;
}

std::optional<web::PermissionDecision> DetermineDomainLevelDecision(
    const HostContentSettingsMap* settings_map,
    const GURL& url,
    NSArray<NSNumber*>* permissions) {
  if (!settings_map || !url.is_valid()) {
    return std::nullopt;
  }

  bool has_explicit_allow = false;
  bool has_unconfigured = false;

  for (NSNumber* permission_number in permissions) {
    web::Permission permission =
        static_cast<web::Permission>(permission_number.unsignedIntegerValue);
    ContentSettingsType type = ContentPermissionToContentSettingsType(
        WebPermissionToContentPermission(permission));
    ContentSetting setting = settings_map->GetContentSetting(url, url, type);
    switch (setting) {
      case CONTENT_SETTING_BLOCK:
        // Any explicit block denies immediately.
        return web::PermissionDecisionDeny;
      case CONTENT_SETTING_ALLOW:
        has_explicit_allow = true;
        break;
      case CONTENT_SETTING_ASK:
      case CONTENT_SETTING_DEFAULT:
        has_unconfigured = true;
        break;
      case CONTENT_SETTING_SESSION_ONLY:
      case CONTENT_SETTING_NUM_SETTINGS:
        NOTREACHED();
    }
  }

  if (has_explicit_allow && !has_unconfigured) {
    return web::PermissionDecisionGrant;
  }

  return std::nullopt;
}
