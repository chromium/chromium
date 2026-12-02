// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/privacy_section.h"

#include "base/check.h"
#include "base/containers/span.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kPrivacyBreadcrumbs[] = {IDS_SETTINGS_PRIVACY};
constexpr int kCookiesBreadcrumbs[] = {
    IDS_SETTINGS_PRIVACY, IDS_SETTINGS_THIRD_PARTY_COOKIES_PAGE_TITLE};
constexpr int kCookiesAndSiteDataBreadcrumbs[] = {
    IDS_SETTINGS_PRIVACY,
    IDS_SETTINGS_THIRD_PARTY_COOKIES_AND_SITE_DATA_PAGE_TITLE};

}  // namespace

PrivacySection::PrivacySection(SettingsSearchRegistry* registry,
                               Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

PrivacySection::~PrivacySection() = default;

void PrivacySection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the Privacy and security
  // page outside ChromeOS, and don't get Safety Check anywhere.
  const bool is_guest = settings_utils::IsGuest(profile);
#if !BUILDFLAG(IS_CHROMEOS)
  if (is_guest) {
    return;
  }
#endif
  Page(registry(), chrome::kPrivacySubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kPrivacy, IDS_SETTINGS_PRIVACY, IDS_SETTINGS_TAG_PRIVACY);

  Page privacy(registry(), chrome::kPrivacySubPage, kPrivacyBreadcrumbs);
  if (!is_guest) {
    privacy.AddLink(SettingId::kSafetyCheck, chrome::kSafetyHubSubPage,
                    IDS_SETTINGS_SAFETY_HUB, IDS_SETTINGS_TAG_SAFETY_HUB);
  }
  // The route opens the Privacy and security page with the dialog showing.
  privacy.AddLink(
      SettingId::kClearBrowsingData, chrome::kClearBrowserDataSubPage,
      IDS_SETTINGS_CLEAR_BROWSING_DATA, IDS_SETTINGS_TAG_CLEAR_BROWSING_DATA);

  // Mirrors loadTimeData "showUniversalOptOutSettings", which also renames
  // the Third-party cookies row and subpage.
  const bool show_universal_opt_out =
      settings_utils::ShouldShowUniversalOptOutSettings(profile);
  // The subpage's allow/block radio group shares this item rather than
  // registering a separate entry.
  privacy.AddLink(
      SettingId::kThirdPartyCookies, chrome::kCookieSettingsSubPage,
      show_universal_opt_out
          ? IDS_SETTINGS_THIRD_PARTY_COOKIES_AND_SITE_DATA_LINK_ROW_LABEL
          : IDS_SETTINGS_THIRD_PARTY_COOKIES_LINK_ROW_LABEL,
      IDS_SETTINGS_TAG_THIRD_PARTY_COOKIES);

  const base::span<const int> cookies_breadcrumbs =
      show_universal_opt_out ? base::span(kCookiesAndSiteDataBreadcrumbs)
                             : base::span(kCookiesBreadcrumbs);
  Page cookies(registry(), chrome::kCookieSettingsSubPage, cookies_breadcrumbs);
  cookies.Add(SettingId::kDoNotTrack, IDS_SETTINGS_ENABLE_DO_NOT_TRACK,
              IDS_SETTINGS_TAG_DO_NOT_TRACK);
  cookies.Add(SettingId::kThirdPartyCookiesAllowedSites,
              IDS_SETTINGS_TRACKING_PROTECTION_SITES_ALLOWED_COOKIES_TITLE);
  if (show_universal_opt_out) {
    cookies.Add(SettingId::kUniversalOptOut,
                IDS_SETTINGS_UNIVERSAL_OPT_OUT_LABEL);
  }
}

}  // namespace settings_search
