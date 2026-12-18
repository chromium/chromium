// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AUTOFILL_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AUTOFILL_SECTION_H_

#include "base/scoped_observation.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/signin/public/identity_manager/identity_manager.h"

class Profile;

namespace settings_search {

// Searchable settings on the Autofill and passwords page and its subpages. Each
// item is registered under the same conditions that show its control on the
// page. Observes the original profile's `IdentityManager` when Gmail OTP
// filling is enabled to keep `kGmailOtpFilling` in sync with primary account
// sign-in state.
class AutofillSection : public SettingsSection,
                        public signin::IdentityManager::Observer {
 public:
  // `registry` must be non-null and outlive this. `profile` must be non-null
  // and is not retained; when Gmail OTP filling is enabled, `AutofillSection`
  // observes the original profile's `IdentityManager` and stops observing on
  // `OnIdentityManagerShutdown()`.
  AutofillSection(SettingsSearchRegistry* registry, Profile* profile);
  AutofillSection(const AutofillSection&) = delete;
  AutofillSection& operator=(const AutofillSection&) = delete;
  ~AutofillSection() override;

 private:
  void RegisterSearchItems(Profile* profile);

  // Registers or removes `kGmailOtpFilling` based on whether a primary account
  // is signed in, mirroring `contact_info_page.ts`.
  void UpdateGmailOtpFillingItem();

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  bool gmail_otp_filling_shown_ = false;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AUTOFILL_SECTION_H_
