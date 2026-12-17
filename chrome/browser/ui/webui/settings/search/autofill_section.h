// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AUTOFILL_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AUTOFILL_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings on the Autofill and passwords page and its Payments,
// Contact info, and Passkeys subpages. Each item is registered under the same
// conditions that show its control on the page.
class AutofillSection : public SettingsSection {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and is only used during construction.
  AutofillSection(SettingsSearchRegistry* registry, Profile* profile);
  AutofillSection(const AutofillSection&) = delete;
  AutofillSection& operator=(const AutofillSection&) = delete;
  ~AutofillSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AUTOFILL_SECTION_H_
