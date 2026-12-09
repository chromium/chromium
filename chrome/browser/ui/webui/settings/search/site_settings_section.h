// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SITE_SETTINGS_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SITE_SETTINGS_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings on the Site settings page and its category subpages.
// Each item is registered under the same conditions that show its control on
// the page. A category's item covers both its row on the Site settings page
// and the subpage that row opens. A control inside a category's subpage has
// its own item, with the category in its breadcrumbs. Rows that open other
// pages (Third-party cookies, Performance, Offer writing help) belong to
// those pages' sections.
class SiteSettingsSection : public SettingsSection {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and is only used during construction.
  SiteSettingsSection(SettingsSearchRegistry* registry, Profile* profile);
  SiteSettingsSection(const SiteSettingsSection&) = delete;
  SiteSettingsSection& operator=(const SiteSettingsSection&) = delete;
  ~SiteSettingsSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SITE_SETTINGS_SECTION_H_
