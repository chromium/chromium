// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "ui/base/l10n/l10n_util.h"

namespace settings_search {

namespace {

std::vector<std::u16string> ResolveBreadcrumbs(
    base::span<const int> breadcrumb_ids) {
  std::vector<std::u16string> breadcrumbs;
  breadcrumbs.reserve(breadcrumb_ids.size());
  for (int breadcrumb_id : breadcrumb_ids) {
    breadcrumbs.push_back(l10n_util::GetStringUTF16(breadcrumb_id));
  }
  return breadcrumbs;
}

std::unique_ptr<SettingsSearchItem> MakeSearchItem(
    mojom::SettingId id,
    std::string route_path,
    std::u16string title,
    std::vector<std::u16string> breadcrumbs,
    std::optional<int> synonyms_id) {
  return std::make_unique<SettingsSearchItem>(
      id, std::move(route_path), std::move(title), std::move(breadcrumbs),
      synonyms_id ? GetSynonyms(*synonyms_id) : std::vector<std::u16string>());
}

}  // namespace

std::vector<std::u16string> SplitSynonyms(std::u16string_view synonyms) {
  return base::SplitString(synonyms, u",،、，", base::TRIM_WHITESPACE,
                           base::SPLIT_WANT_NONEMPTY);
}

std::vector<std::u16string> GetSynonyms(int message_id) {
  return SplitSynonyms(l10n_util::GetStringUTF16(message_id));
}

SettingsSection::Page::Page(SettingsSearchRegistry* registry,
                            std::string_view sub_page,
                            base::span<const int> breadcrumb_ids)
    : registry_(registry),
      route_path_(base::StrCat({"/", sub_page})),
      breadcrumbs_(ResolveBreadcrumbs(breadcrumb_ids)) {
  CHECK(registry_);
}

SettingsSection::Page::~Page() = default;

void SettingsSection::Page::Add(mojom::SettingId id,
                                int title_id,
                                std::optional<int> synonyms_id) {
  Add(id, l10n_util::GetStringUTF16(title_id), synonyms_id);
}

void SettingsSection::Page::Add(mojom::SettingId id,
                                std::u16string title,
                                std::optional<int> synonyms_id) {
  registry_->AddItem(MakeSearchItem(id, route_path_, std::move(title),
                                    breadcrumbs_, synonyms_id));
}

void SettingsSection::Page::AddLink(mojom::SettingId id,
                                    std::string_view sub_page,
                                    int title_id,
                                    std::optional<int> synonyms_id) {
  registry_->AddItem(MakeSearchItem(id, base::StrCat({"/", sub_page}),
                                    l10n_util::GetStringUTF16(title_id),
                                    breadcrumbs_, synonyms_id));
}

SettingsSection::SettingsSection(SettingsSearchRegistry* registry)
    : registry_(registry) {
  CHECK(registry_);
}

SettingsSection::~SettingsSection() = default;

}  // namespace settings_search
