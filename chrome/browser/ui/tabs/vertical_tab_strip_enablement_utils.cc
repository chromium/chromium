// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/vertical_tab_strip_enablement_utils.h"

#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/infobars/browser_infobar_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/common/pref_names.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/prefs/pref_service.h"

namespace tabs {

namespace {

base::WeakPtr<Profile>& ActiveUndoInfoBarProfile() {
  // TODO(crbug.com/595697697): Remove this workaround once
  // InfoBarShowParams / BrowserInfoBarManager supports profile filtering.
  static base::NoDestructor<base::WeakPtr<Profile>> profile;
  return *profile;
}

}  // namespace

void EnableVerticalTabsFromAsymmetricalEntryPoint(
    Profile* profile,
    VerticalTabStripStateController* controller,
    VerticalTabStripEntryPoint entry_point) {
  CHECK(profile);
  PrefService* const prefs = profile->GetPrefs();
  CHECK(prefs);
  if (prefs->GetBoolean(prefs::kVerticalTabsEnabled)) {
    return;
  }

  const bool is_first_time_entry =
      !prefs->GetBoolean(prefs::kVerticalTabsEnabledFirstTime);

  if (controller) {
    controller->SetVerticalTabsEnabled(true);
  } else {
    prefs->SetBoolean(prefs::kVerticalTabsEnabled, true);
  }
  RecordVerticalTabStripModeChanged(/*is_vertical=*/true, entry_point);

  if (is_first_time_entry) {
    if (auto* manager =
            infobars::BrowserInfoBarManager::From(g_browser_process)) {
      // Clear any leftover undo infobar from another profile so this profile's
      // prompt can be shown.
      manager->Hide(
          infobars::InfoBarDelegate::VERTICAL_TABS_UNDO_INFOBAR_DELEGATE);
      ActiveUndoInfoBarProfile() = profile->GetWeakPtr();
      if (!manager->ShowGlobally(
              infobars::InfoBarDelegate::VERTICAL_TABS_UNDO_INFOBAR_DELEGATE)) {
        ActiveUndoInfoBarProfile().reset();
      }
    }
  }
}

bool ShouldShowVerticalTabsUndoInfoBar(BrowserWindowInterface* browser) {
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return false;
  }
  const Profile* const profile = browser->GetProfile();
  if (!profile || profile->IsOffTheRecord() || profile->IsGuestSession()) {
    return false;
  }
  const base::WeakPtr<Profile>& active_profile = ActiveUndoInfoBarProfile();
  if (!active_profile || profile != active_profile.get()) {
    return false;
  }
  auto* const controller = VerticalTabStripStateController::From(browser);
  return controller && controller->ShouldDisplayVerticalTabs();
}

}  // namespace tabs
