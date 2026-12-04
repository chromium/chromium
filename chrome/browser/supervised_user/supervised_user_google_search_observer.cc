// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/supervised_user/supervised_user_google_search_observer.h"

#include <string_view>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "components/google/core/common/google_util.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/supervised_user/core/browser/device_parental_controls.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"

namespace supervised_user {

DEFINE_USER_DATA(SupervisedUserGoogleSearchObserver);

SupervisedUserGoogleSearchObserver::SupervisedUserGoogleSearchObserver(
    tabs::TabInterface& tab,
    content::WebContents* web_contents)
    : web_contents_(CHECK_DEREF(web_contents)),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  Profile* profile =
      Profile::FromBrowserContext(web_contents_->GetBrowserContext());

  pref_change_registrar_.Init(profile->GetPrefs());
  pref_change_registrar_.Add(
      policy::policy_prefs::kForceGoogleSafeSearch,
      base::BindRepeating(
          &SupervisedUserGoogleSearchObserver::OnForceGoogleSafeSearchChanged,
          base::Unretained(this)));
}

SupervisedUserGoogleSearchObserver::~SupervisedUserGoogleSearchObserver() =
    default;

// static
SupervisedUserGoogleSearchObserver* SupervisedUserGoogleSearchObserver::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

void SupervisedUserGoogleSearchObserver::OnForceGoogleSafeSearchChanged(
    std::string_view safe_search_pref_name) {
  // Reloads the current page when all conditions hold:
  // 1. Last committed URL is a Google search URL.
  // 2. Safe search is forced.
  // 3. Android parental controls have search settings enabled.

  if (!google_util::IsGoogleSearchUrl(web_contents_->GetLastCommittedURL())) {
    // Uninteresting navigation (not a search page).
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents_->GetBrowserContext());
  if (!profile->GetPrefs()->GetBoolean(safe_search_pref_name)) {
    // Safe search is off. We can't undo safe search url params, because they
    // might've been added by the user as well.
    return;
  }

  if (!g_browser_process->device_parental_controls().IsSafeSearchForced()) {
    // Safe search is forced but for different reason than supervision - do not
    // step into other features shoes.
    return;
  }

  web_contents_->GetController().Reload(content::ReloadType::NORMAL,
                                        /*check_for_repost=*/false);
}

}  // namespace supervised_user
