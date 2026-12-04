// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/values.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"

namespace {

using ntp::widget_platform::mojom::WidgetLayoutItem;
using ntp::widget_platform::mojom::WidgetLayoutItemPtr;
using ntp::widget_platform::mojom::WidgetPlatformState;
using ntp::widget_platform::mojom::WidgetPlatformStatePtr;
using ntp::widget_platform::mojom::WidgetSize;
using ntp::widget_platform::mojom::WidgetSizePtr;

constexpr auto kBuiltInPresetIds = std::to_array<std::string_view>({
    ntp::kClassicWidgetPresetId,
    ntp::kProductivityWidgetPresetId,
});

base::DictValue MakeDefaultWidgetLayoutEntry(std::string_view module_id) {
  return base::DictValue()
      .Set(ntp::kWidgetIdKey, module_id)
      .Set(ntp::kWidgetColSpanKey, static_cast<int>(ntp::kDefaultWidgetColSpan))
      .Set(ntp::kWidgetRowSpanKey, static_cast<int>(ntp::kDefaultWidgetRowSpan))
      .Set(ntp::kWidgetEnabledKey, true);
}

// Builds the initial `presets` dictionary containing all built-in presets with
// their default layouts (`"classic"` starts empty with zero enabled widgets;
// `"productivity"` starts with Google Calendar, Drive, and Launchpad enabled).
// Future built-in presets add their ID to `kBuiltInPresetIds` and their default
// `layout` list here.
base::DictValue BuildInitialPresetsDict() {
  base::DictValue presets;
  presets.Set(
      ntp::kClassicWidgetPresetId,
      base::DictValue().Set(ntp::kWidgetPresetLayoutKey, base::ListValue()));
  presets.Set(
      ntp::kProductivityWidgetPresetId,
      base::DictValue().Set(
          ntp::kWidgetPresetLayoutKey,
          base::ListValue()
              .Append(MakeDefaultWidgetLayoutEntry(
                  ntp_modules::kGoogleCalendarModuleId))
              .Append(MakeDefaultWidgetLayoutEntry(ntp_modules::kDriveModuleId))
              .Append(MakeDefaultWidgetLayoutEntry(
                  ntp_modules::kLaunchpadModuleId))));
  return presets;
}

// Ensures every built-in preset exists inside `root.presets`. Returns true if
// any entry was added.
bool PopulateMissingBuiltInPresets(base::DictValue& root) {
  bool modified = false;
  base::DictValue* presets = root.FindDict(ntp::kWidgetPlatformPresetsKey);
  if (!presets) {
    presets = root.EnsureDict(ntp::kWidgetPlatformPresetsKey);
    modified = true;
  }
  base::DictValue defaults = BuildInitialPresetsDict();
  for (auto [id, value] : defaults) {
    if (!presets->FindDict(id)) {
      presets->Set(id, std::move(value));
      modified = true;
    }
  }
  return modified;
}

// Reads `preset_id`'s layout list from `root`. Preserves unavailable IDs so
// temporary sign-out or policy changes do not discard saved state. Returns
// empty if the expected dict/list is missing.
std::vector<WidgetLayoutItemPtr> ReadPresetLayout(const base::DictValue& root,
                                                  std::string_view preset_id) {
  const base::DictValue* presets =
      root.FindDict(ntp::kWidgetPlatformPresetsKey);
  const base::DictValue* preset =
      presets ? presets->FindDict(preset_id) : nullptr;
  const base::ListValue* raw_list =
      preset ? preset->FindList(ntp::kWidgetPresetLayoutKey) : nullptr;
  if (!raw_list) {
    return {};
  }

  std::vector<WidgetLayoutItemPtr> items;
  items.reserve(raw_list->size());
  for (const base::Value& entry : *raw_list) {
    const base::DictValue* dict = entry.GetIfDict();
    if (!dict) {
      continue;
    }
    const std::string* id = dict->FindString(ntp::kWidgetIdKey);
    if (!id || id->empty()) {
      continue;
    }
    const uint8_t col_span =
        static_cast<uint8_t>(dict->FindInt(ntp::kWidgetColSpanKey)
                                 .value_or(ntp::kDefaultWidgetColSpan));
    const uint8_t row_span =
        static_cast<uint8_t>(dict->FindInt(ntp::kWidgetRowSpanKey)
                                 .value_or(ntp::kDefaultWidgetRowSpan));
    const bool enabled = dict->FindBool(ntp::kWidgetEnabledKey).value_or(false);
    items.push_back(WidgetLayoutItem::New(
        *id, WidgetSize::New(col_span, row_span), enabled));
  }
  return items;
}

std::optional<std::string> GetStoredActivePresetId(
    const base::DictValue& root) {
  const std::string* active_id =
      root.FindString(ntp::kWidgetPlatformActivePresetIdKey);
  if (!active_id || active_id->empty()) {
    return std::nullopt;
  }
  return *active_id;
}

void SavePresetLayout(PrefService* pref_service,
                      std::string_view preset_id,
                      const std::vector<WidgetLayoutItemPtr>& items) {
  base::ListValue list;
  list.reserve(items.size());
  for (const auto& item : items) {
    list.Append(
        base::DictValue()
            .Set(ntp::kWidgetIdKey, item->module_id)
            .Set(ntp::kWidgetColSpanKey, static_cast<int>(item->size->col_span))
            .Set(ntp::kWidgetRowSpanKey, static_cast<int>(item->size->row_span))
            .Set(ntp::kWidgetEnabledKey, item->enabled));
  }

  base::DictValue root =
      pref_service->GetDict(ntp_prefs::kNtpWidgetPlatformPresets).Clone();
  base::DictValue* presets = root.EnsureDict(ntp::kWidgetPlatformPresetsKey);
  base::DictValue* preset_dict = presets->EnsureDict(preset_id);
  preset_dict->Set(ntp::kWidgetPresetLayoutKey, std::move(list));
  pref_service->SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(root));
}

}  // namespace

WidgetPlatformPageHandler::WidgetPlatformPageHandler(
    mojo::PendingReceiver<ntp::widget_platform::mojom::PageHandler>
        pending_page_handler,
    mojo::PendingRemote<ntp::widget_platform::mojom::Page> pending_page,
    PrefService* pref_service,
    const std::vector<ntp::ModuleIdDetail>& module_id_details)
    : pref_service_(pref_service),
      page_(std::move(pending_page)),
      receiver_(this, std::move(pending_page_handler)) {
  CHECK(pref_service_);
  for (const auto& detail : module_id_details) {
    if (!detail.id_.empty()) {
      eligible_module_ids_.insert(detail.id_);
    }
  }

  pref_change_registrar_.Init(pref_service_);
  pref_change_registrar_.Add(
      ntp_prefs::kNtpWidgetPlatformPresets,
      base::BindRepeating(&WidgetPlatformPageHandler::PushWidgetPlatformState,
                          base::Unretained(this)));
  pref_change_registrar_.Add(
      ntp_prefs::kNtpFocusModeEnabled,
      base::BindRepeating(&WidgetPlatformPageHandler::UpdateFocusModeEnabled,
                          base::Unretained(this)));
}

WidgetPlatformPageHandler::~WidgetPlatformPageHandler() = default;

void WidgetPlatformPageHandler::UpdateWidgetPlatformState() {
  const base::DictValue& current =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  base::DictValue updated = current.Clone();
  if (PopulateMissingBuiltInPresets(updated)) {
    pref_service_->SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                           std::move(updated));
    // Writing to `kNtpWidgetPlatformPresets` already notifies
    // `pref_change_registrar_`, which calls `PushWidgetPlatformState()`.
    return;
  }
  PushWidgetPlatformState();
}

void WidgetPlatformPageHandler::SetWidgetSize(const std::string& module_id,
                                              WidgetSizePtr new_size) {
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::optional<std::string> active_preset_id =
      GetStoredActivePresetId(root);
  if (!active_preset_id.has_value()) {
    return;
  }
  std::vector<WidgetLayoutItemPtr> items =
      ReadPresetLayout(root, *active_preset_id);

  auto target_it = std::ranges::find(
      items, module_id,
      [](const WidgetLayoutItemPtr& item) { return item->module_id; });
  if (target_it == items.end() || (*target_it)->size.Equals(new_size)) {
    return;
  }

  (*target_it)->size = std::move(new_size);
  SavePresetLayout(pref_service_, *active_preset_id, items);
}

void WidgetPlatformPageHandler::SetWidgetPosition(
    const std::string& module_id,
    const std::optional<std::string>& insert_before_module_id) {
  if (insert_before_module_id == module_id) {
    return;
  }
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::optional<std::string> active_preset_id =
      GetStoredActivePresetId(root);
  if (!active_preset_id.has_value()) {
    return;
  }
  std::vector<WidgetLayoutItemPtr> items =
      ReadPresetLayout(root, *active_preset_id);

  auto target_it = std::ranges::find(
      items, module_id,
      [](const WidgetLayoutItemPtr& item) { return item->module_id; });
  if (target_it == items.end()) {
    return;
  }

  WidgetLayoutItemPtr moved = std::move(*target_it);
  items.erase(target_it);
  auto insert_it = items.end();
  if (insert_before_module_id.has_value()) {
    insert_it = std::ranges::find(
        items, *insert_before_module_id,
        [](const WidgetLayoutItemPtr& item) { return item->module_id; });
  }
  items.insert(insert_it, std::move(moved));

  SavePresetLayout(pref_service_, *active_preset_id, items);
}

void WidgetPlatformPageHandler::SetActiveWidgetPreset(
    const std::string& preset_id) {
  if (!std::ranges::contains(kBuiltInPresetIds, preset_id)) {
    return;
  }
  const base::DictValue& current =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::string* stored_active_id =
      current.FindString(ntp::kWidgetPlatformActivePresetIdKey);
  if (stored_active_id && *stored_active_id == preset_id) {
    return;
  }

  base::DictValue root = current.Clone();
  PopulateMissingBuiltInPresets(root);
  root.Set(ntp::kWidgetPlatformActivePresetIdKey, preset_id);
  pref_service_->SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(root));
}

void WidgetPlatformPageHandler::SetFocusModeEnabled(bool enabled) {
  if (!base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform)) {
    return;
  }
  pref_service_->SetBoolean(ntp_prefs::kNtpFocusModeEnabled, enabled);
}

void WidgetPlatformPageHandler::UpdateFocusModeEnabled() {
  page_->SetFocusModeEnabled(IsFocusModeEnabled());
}

void WidgetPlatformPageHandler::PushWidgetPlatformState() {
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  auto state = WidgetPlatformState::New();
  state->active_preset_id = GetStoredActivePresetId(root);
  state->presets.reserve(kBuiltInPresetIds.size());
  for (std::string_view id : kBuiltInPresetIds) {
    state->presets.emplace_back(id);
  }

  if (state->active_preset_id.has_value()) {
    std::vector<WidgetLayoutItemPtr> stored =
        ReadPresetLayout(root, *state->active_preset_id);
    state->layout.reserve(stored.size());

    for (auto& item : stored) {
      if (eligible_module_ids_.contains(item->module_id)) {
        state->layout.push_back(std::move(item));
      }
    }
  }

  page_->SetWidgetPlatformState(std::move(state));
}

bool WidgetPlatformPageHandler::IsFocusModeEnabled() const {
  return base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform) &&
         pref_service_->GetBoolean(ntp_prefs::kNtpFocusModeEnabled);
}
