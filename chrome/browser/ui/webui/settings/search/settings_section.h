// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SETTINGS_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SETTINGS_SECTION_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"

namespace settings_search {

class SettingsSearchRegistry;

// Splits a comma-separated synonym list into individual search terms.
// Translators may delimit the list with the Arabic ('،'), ideographic ('、')
// or fullwidth ('，') comma instead of ',', so splits on all of them.
std::vector<std::u16string> SplitSynonyms(std::u16string_view synonyms);

// Splits the comma-separated synonym list stored in the string resource
// `message_id` into individual search terms.
std::vector<std::u16string> GetSynonyms(int message_id);

// Base class for the searchable settings of one top-level settings page and
// its subpages. Subclasses register their initial searchable settings in their
// constructors, and add or remove items as runtime state changes (prefs,
// policy, sign-in). SettingsSearchItem takes localized strings, so subclasses
// add items through a Page, which resolves them from string resources (or
// takes an already-formatted localized title).
// Sections need not remove their items on destruction; the registry is
// destroyed with them.
class SettingsSection {
 public:
  // Helper for adding items that share a route and breadcrumbs (pass empty
  // `breadcrumb_ids` for a top-level page's own item).
  class Page {
   public:
    // `registry` must be non-null and outlive `this`. `sub_page` is a route
    // path without the leading slash (e.g. `chrome::kAppearanceSubPage`).
    // `breadcrumb_ids` are string resource IDs for containing page titles,
    // outermost first.
    Page(SettingsSearchRegistry* registry,
         std::string_view sub_page,
         base::span<const int> breadcrumb_ids);
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
    ~Page();

    // Adds an item for a control on this page.
    void Add(mojom::SettingId id,
             int title_id,
             std::optional<int> synonyms_id = std::nullopt);

    // Adds an item for a control on this page whose localized title is already
    // formatted (for example via `l10n_util::GetStringFUTF16()`).
    void Add(mojom::SettingId id,
             std::u16string title,
             std::optional<int> synonyms_id = std::nullopt);

    // Adds an item for a row that opens `sub_page` (no leading slash), routing
    // there while keeping this page's breadcrumbs.
    void AddLink(mojom::SettingId id,
                 std::string_view sub_page,
                 int title_id,
                 std::optional<int> synonyms_id = std::nullopt);

   private:
    const raw_ptr<SettingsSearchRegistry> registry_;
    const std::string route_path_;
    const std::vector<std::u16string> breadcrumbs_;
  };

  // `registry` must outlive `this`.
  explicit SettingsSection(SettingsSearchRegistry* registry);
  SettingsSection(const SettingsSection&) = delete;
  SettingsSection& operator=(const SettingsSection&) = delete;
  virtual ~SettingsSection();

 protected:
  SettingsSearchRegistry* registry() const { return registry_; }

 private:
  const raw_ptr<SettingsSearchRegistry> registry_;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SETTINGS_SECTION_H_
