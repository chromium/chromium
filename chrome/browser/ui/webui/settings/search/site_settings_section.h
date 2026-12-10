// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SITE_SETTINGS_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SITE_SETTINGS_SECTION_H_

#include <string_view>

#include "base/containers/span.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/content_settings/core/browser/content_settings_observer.h"
#include "components/content_settings/core/browser/content_settings_type_set.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings_types.h"

class ContentSettingsPattern;
class Profile;

namespace settings_search {

// Searchable settings on the Site settings page and its category subpages.
// Each item is registered under the same conditions that show its control on
// the page. A category's item covers both its row on the Site settings page
// and the subpage that row opens. A control inside a category's subpage has
// its own item, with the category in its breadcrumbs. Rows that open other
// pages (Third-party cookies, Performance, Offer writing help) belong to
// those pages' sections.
class SiteSettingsSection : public SettingsSection,
                            public content_settings::Observer {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and outlive this.
  SiteSettingsSection(SettingsSearchRegistry* registry, Profile* profile);
  SiteSettingsSection(const SiteSettingsSection&) = delete;
  SiteSettingsSection& operator=(const SiteSettingsSection&) = delete;
  ~SiteSettingsSection() override;

 private:
  // content_settings::Observer:
  void OnContentSettingChanged(
      const ContentSettingsPattern& primary_pattern,
      const ContentSettingsPattern& secondary_pattern,
      ContentSettingsTypeSet content_type_set) override;

  void RegisterSearchItems(Profile* profile);

  // Adds or removes the "How to show requests" items to match whether the
  // Location and Notifications subpages show that radio group.
  void UpdatePermissionRequestsItems();

  // Adds or removes the "How to show requests" item `id` of the category
  // `type`, whose subpage `sub_page` shows the radio group while the
  // category's default is to ask. `shown` is whether the item is registered
  // now; returns whether it is registered afterwards.
  [[nodiscard]] bool UpdatePermissionRequestsItem(
      ContentSettingsType type,
      mojom::SettingId id,
      std::string_view sub_page,
      base::span<const int> breadcrumb_ids,
      bool shown);

  bool location_requests_shown_ = false;
  bool notifications_requests_shown_ = false;
  base::ScopedObservation<HostContentSettingsMap, content_settings::Observer>
      content_settings_observation_{this};
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SITE_SETTINGS_SECTION_H_
