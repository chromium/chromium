// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_utils.h"

#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"

namespace {

content::WebContents* GetWebContents(tabs::TabHandle tab_handle) {
  tabs::TabInterface* tab = tab_handle.Get();
  // Prevent crashes with null WebContents (https://crbug.com/41362347).
  return tab ? tab->GetContents() : nullptr;
}

bool HasTabMuteOverride(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }

  switch (GetTabAudioMutedReason(web_contents)) {
    case TabMutedReason::kNone:
    case TabMutedReason::kContentSetting:
    case TabMutedReason::kContentSettingChrome:
      return false;
    // Per-tab mute states (extensions via `chrome.tabs`, AppleScript, or the
    // tab-strip audio indicator) override site-level sound content settings in
    // `SoundContentSettingObserver`.
    case TabMutedReason::kExtension:
    case TabMutedReason::kAudioIndicator:
    case TabMutedReason::kAppleScript:
      return true;
  }
}

}  // namespace

bool IsSiteMuted(tabs::TabHandle tab_handle) {
  content::WebContents* web_contents = GetWebContents(tab_handle);
  if (!web_contents) {
    return false;
  }

  GURL url = web_contents->GetLastCommittedURL();

  // chrome:// URLs don't have content settings but can be muted, so just check
  // the current muted state and TabMutedReason of the WebContents.
  if (url.SchemeIs(content::kChromeUIScheme)) {
    return web_contents->IsAudioMuted() &&
           GetTabAudioMutedReason(web_contents) ==
               TabMutedReason::kContentSettingChrome;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(profile);
  return settings->GetContentSetting(url, url, ContentSettingsType::SOUND) ==
         CONTENT_SETTING_BLOCK;
}

bool HasTabMuteOverride(tabs::TabHandle tab_handle) {
  return HasTabMuteOverride(GetWebContents(tab_handle));
}

bool IsTabEffectivelyMuted(tabs::TabHandle tab_handle) {
  content::WebContents* web_contents = GetWebContents(tab_handle);
  if (!web_contents) {
    return false;
  }

  // If a per-tab mute state is set (e.g. via an extension or AppleScript),
  // surface that tab's actual mute state so the tab menu offers the opposite
  // action and lets the user clear the per-tab override. Otherwise follow the
  // site-level setting just like before.
  if (HasTabMuteOverride(web_contents)) {
    return web_contents->IsAudioMuted();
  }
  return IsSiteMuted(tab_handle);
}

bool AreAllTabsEffectivelyMuted(const std::vector<tabs::TabHandle>& tabs) {
  for (tabs::TabHandle tab : tabs) {
    if (!IsTabEffectivelyMuted(tab)) {
      return false;
    }
  }
  return true;
}
