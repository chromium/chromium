// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/insecure_download_blocking.h"

#include <optional>

#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/common/pref_names.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/download/content/public/insecure_download_blocking.h"
#include "components/prefs/pref_service.h"
#include "url/gurl.h"
#include "url/origin.h"

using InsecureDownloadStatus = download::DownloadItem::InsecureDownloadStatus;

namespace {

bool IsDownloadPermittedByContentSettings(
    Profile* profile,
    const std::optional<url::Origin>& initiator) {
  // TODO(crbug.com/40117459): Checking content settings crashes unit tests on
  // Android. It shouldn't.
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  HostContentSettingsMap* host_content_settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile);
  ContentSettingsForOneType settings =
      host_content_settings_map->GetSettingsForOneType(
          ContentSettingsType::MIXEDSCRIPT);

  // When there's only one rule, it's the default wildcard rule.
  if (settings.size() == 1) {
    CHECK(settings[0].primary_pattern == ContentSettingsPattern::Wildcard(),
          base::NotFatalUntil::M161);
    CHECK(settings[0].secondary_pattern == ContentSettingsPattern::Wildcard(),
          base::NotFatalUntil::M161);
    return settings[0].GetContentSetting() == CONTENT_SETTING_ALLOW;
  }

  for (const auto& setting : settings) {
    if (setting.primary_pattern.Matches(initiator->GetURL())) {
      return setting.GetContentSetting() == CONTENT_SETTING_ALLOW;
    }
  }
  NOTREACHED();
#endif
}

bool IsHttpsFirstModeEnabled(Profile* profile) {
  PrefService* prefs = profile->GetPrefs();
  return prefs && prefs->GetBoolean(prefs::kHttpsOnlyModeEnabled);
}

}  // namespace

InsecureDownloadStatus GetInsecureDownloadStatusForDownload(
    Profile* profile,
    const base::FilePath& path,
    const download::DownloadItem* item) {
  return download::GetInsecureDownloadStatusForDownload(
      path, item, IsHttpsFirstModeEnabled(profile),
      [profile](const std::optional<url::Origin>& initiator) {
        return IsDownloadPermittedByContentSettings(profile, initiator);
      });
}
