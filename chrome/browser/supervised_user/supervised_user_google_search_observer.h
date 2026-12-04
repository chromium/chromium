// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SUPERVISED_USER_SUPERVISED_USER_GOOGLE_SEARCH_OBSERVER_H_
#define CHROME_BROWSER_SUPERVISED_USER_SUPERVISED_USER_GOOGLE_SEARCH_OBSERVER_H_

#include <string_view>

#include "base/memory/raw_ref.h"
#include "components/prefs/pref_change_registrar.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace supervised_user {

// Defines observer that should manage Google Search result pages, in order to
// apply to them safety features such as safe search - when the supervised user
// settings change. Owned by the tab's `TabFeatures`.
class SupervisedUserGoogleSearchObserver {
 public:
  DECLARE_USER_DATA(SupervisedUserGoogleSearchObserver);

  SupervisedUserGoogleSearchObserver(tabs::TabInterface& tab,
                                     content::WebContents* web_contents);

  SupervisedUserGoogleSearchObserver(
      const SupervisedUserGoogleSearchObserver&) = delete;
  SupervisedUserGoogleSearchObserver& operator=(
      const SupervisedUserGoogleSearchObserver&) = delete;

  ~SupervisedUserGoogleSearchObserver();

  // Returns the SupervisedUserGoogleSearchObserver for the given tab.
  static SupervisedUserGoogleSearchObserver* From(tabs::TabInterface* tab);

 private:
  // Observes changes to the force Google safe search pref and reloads the
  // current page if client-side safe search was turned on for supervised users.
  void OnForceGoogleSafeSearchChanged(std::string_view safe_search_pref_name);

  const raw_ref<content::WebContents> web_contents_;

  // Observes safe search feature driver in pref service.
  PrefChangeRegistrar pref_change_registrar_;

  ui::ScopedUnownedUserData<SupervisedUserGoogleSearchObserver>
      scoped_unowned_user_data_;
};
}  // namespace supervised_user

#endif  // CHROME_BROWSER_SUPERVISED_USER_SUPERVISED_USER_GOOGLE_SEARCH_OBSERVER_H_
