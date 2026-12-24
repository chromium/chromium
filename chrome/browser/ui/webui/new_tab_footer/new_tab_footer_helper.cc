// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_footer/new_tab_footer_helper.h"

#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/extensions/settings_api_helpers.h"
#include "chrome/browser/search/search.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "extensions/common/constants.h"

namespace ntp_footer {

bool IsExtensionNtp(const GURL& url, Profile* profile) {
  if (!url.SchemeIs(extensions::kExtensionScheme)) {
    return false;
  }

  const extensions::Extension* extension_managing_ntp =
      extensions::GetExtensionOverridingNewTabPage(profile);

  if (!extension_managing_ntp) {
    return false;
  }

  return extension_managing_ntp->id() == url.host();
}

bool IsNtp(const GURL& url,
           content::WebContents* web_contents,
           Profile* profile) {
  content::NavigationEntry* entry =
      web_contents->GetController().GetLastCommittedEntry();
  if (entry->IsInitialEntry()) {
    entry = web_contents->GetController().GetVisibleEntry();
  }
  return search::IsWebUINewTabPageOrigin(url) ||
         search::NavEntryIsInstantNTP(web_contents, entry) ||
         ntp_footer::IsExtensionNtp(url, profile);
}

bool ShouldShowManagementNotice(Profile* profile) {
  switch (enterprise_util::GetManagementNoticeStateForNTPFooter(profile)) {
    case enterprise_util::BrowserManagementNoticeState::kNotApplicable:
    case enterprise_util::BrowserManagementNoticeState::kDisabled:
      return false;
    case enterprise_util::BrowserManagementNoticeState::kEnabled:
    case enterprise_util::BrowserManagementNoticeState::kEnabledByPolicy:
      return true;
  }
}
}  // namespace ntp_footer
