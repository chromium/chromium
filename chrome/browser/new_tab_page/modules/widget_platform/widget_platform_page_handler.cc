// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/icubridge/list_formatter.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "mojo/public/cpp/bindings/clone_traits.h"
#include "mojo/public/cpp/bindings/equals_traits.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {

using ntp::widget_platform::mojom::PresetDetails;
using ntp::widget_platform::mojom::PresetDetailsPtr;
using ntp::widget_platform::mojom::WidgetLayoutItem;
using ntp::widget_platform::mojom::WidgetLayoutItemPtr;
using ntp::widget_platform::mojom::WidgetPlatformState;
using ntp::widget_platform::mojom::WidgetPlatformStatePtr;
using ntp::widget_platform::mojom::WidgetSize;
using ntp::widget_platform::mojom::WidgetSizePtr;

struct BuiltInPreset {
  std::string_view id;
  int label_message_id;
  int description_message_id;
  std::string_view thumbnail_path;
};

constexpr auto kBuiltInPresets = std::to_array<BuiltInPreset>({
    {ntp::kClassicWidgetPresetId, IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_LABEL,
     IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_DESCRIPTION,
     "modules/widget_platform/icons/preset_classic.png"},
    {ntp::kProductivityWidgetPresetId,
     IDS_NTP_WIDGET_PLATFORM_PRESET_PRODUCTIVITY_LABEL,
     IDS_NTP_WIDGET_PLATFORM_PRESET_PRODUCTIVITY_DESCRIPTION,
     "modules/widget_platform/icons/preset_productivity.png"},
});

constexpr uint8_t kLaunchpadColSpan = 2;
constexpr uint8_t kLaunchpadRowSpan = 1;

bool HasFixedWidgetSize(std::string_view module_id) {
  return module_id == ntp_modules::kLaunchpadModuleId;
}

WidgetSizePtr GetDefaultWidgetSize(std::string_view module_id) {
  if (module_id == ntp_modules::kLaunchpadModuleId) {
    return WidgetSize::New(kLaunchpadColSpan, kLaunchpadRowSpan);
  }
  return WidgetSize::New(ntp::kDefaultWidgetColSpan,
                         ntp::kDefaultWidgetRowSpan);
}

base::DictValue MakeDefaultWidgetLayoutEntry(std::string_view module_id) {
  WidgetSizePtr size = GetDefaultWidgetSize(module_id);
  return base::DictValue()
      .Set(ntp::kWidgetIdKey, module_id)
      .Set(ntp::kWidgetColSpanKey, int{size->col_span})
      .Set(ntp::kWidgetRowSpanKey, int{size->row_span})
      .Set(ntp::kWidgetEnabledKey, true);
}

// Builds the initial layout for the `classic` preset. Its default is empty;
// when legacy NTP modules are visible, it is seeded with the profile's
// currently enabled legacy modules in legacy NTP order
// (`ntp_features::GetModulesOrder()` -> `ntp_modules::kOrderedModuleIds` ->
// remaining legacy module IDs in sorted order).
base::ListValue BuildInitialClassicLayout(
    const PrefService* pref_service,
    const WidgetPlatformPageHandler::LegacyModuleIdsGetter&
        legacy_module_ids_getter) {
  if (!legacy_module_ids_getter ||
      !pref_service->FindPreference(prefs::kNtpModulesVisible) ||
      !pref_service->GetBoolean(prefs::kNtpModulesVisible)) {
    return {};
  }

  std::set<std::string> remaining;
  for (const std::string& id : legacy_module_ids_getter.Run()) {
    if (!id.empty()) {
      remaining.insert(id);
    }
  }
  if (remaining.empty()) {
    return {};
  }
  for (const char* pref_name :
       {prefs::kNtpDisabledModules, prefs::kNtpHiddenModules}) {
    if (!pref_service->FindPreference(pref_name)) {
      continue;
    }
    for (const base::Value& value : pref_service->GetList(pref_name)) {
      if (value.is_string()) {
        remaining.erase(value.GetString());
      }
    }
  }

  base::ListValue layout;
  for (const std::string& id : ntp_features::GetModulesOrder()) {
    if (remaining.erase(id) > 0) {
      layout.Append(MakeDefaultWidgetLayoutEntry(id));
    }
  }
  for (std::string_view id : ntp_modules::kOrderedModuleIds) {
    if (remaining.erase(std::string(id)) > 0) {
      layout.Append(MakeDefaultWidgetLayoutEntry(id));
    }
  }
  for (const std::string& id : remaining) {
    layout.Append(MakeDefaultWidgetLayoutEntry(id));
  }
  return layout;
}

// Ensures every built-in preset exists inside `root.presets` (`"classic"`
// defaults to empty and is seeded with enabled legacy modules; `"productivity"`
// starts with Google Calendar, Drive, and Launchpad enabled). Future built-in
// presets add an entry to `kBuiltInPresets` and their default `layout` here.
// Returns true if any entry was added.
bool PopulateMissingBuiltInPresets(
    base::DictValue& root,
    const PrefService* pref_service,
    const WidgetPlatformPageHandler::LegacyModuleIdsGetter&
        legacy_module_ids_getter) {
  bool modified = false;
  base::DictValue* presets = root.FindDict(ntp::kWidgetPlatformPresetsKey);
  if (!presets) {
    presets = root.EnsureDict(ntp::kWidgetPlatformPresetsKey);
    modified = true;
  }
  if (!presets->FindDict(ntp::kClassicWidgetPresetId)) {
    presets->Set(
        ntp::kClassicWidgetPresetId,
        base::DictValue().Set(
            ntp::kWidgetPresetLayoutKey,
            BuildInitialClassicLayout(pref_service, legacy_module_ids_getter)));
    modified = true;
  }
  if (!presets->FindDict(ntp::kProductivityWidgetPresetId)) {
    presets->Set(
        ntp::kProductivityWidgetPresetId,
        base::DictValue().Set(ntp::kWidgetPresetLayoutKey,
                              base::ListValue()
                                  .Append(MakeDefaultWidgetLayoutEntry(
                                      ntp_modules::kGoogleCalendarModuleId))
                                  .Append(MakeDefaultWidgetLayoutEntry(
                                      ntp_modules::kDriveModuleId))
                                  .Append(MakeDefaultWidgetLayoutEntry(
                                      ntp_modules::kLaunchpadModuleId))));
    modified = true;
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
    WidgetSizePtr size = GetDefaultWidgetSize(*id);
    if (!HasFixedWidgetSize(*id)) {
      size->col_span = base::saturated_cast<uint8_t>(
          dict->FindInt(ntp::kWidgetColSpanKey)
              .value_or(ntp::kDefaultWidgetColSpan));
      size->row_span = base::saturated_cast<uint8_t>(
          dict->FindInt(ntp::kWidgetRowSpanKey)
              .value_or(ntp::kDefaultWidgetRowSpan));
    }
    const bool enabled = dict->FindBool(ntp::kWidgetEnabledKey).value_or(false);
    items.push_back(WidgetLayoutItem::New(*id, std::move(size), enabled));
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

// The onboarding preview ends once this many impressions are recorded.
constexpr int kWidgetOnboardingMaxImpressionCount = 30;

// A missing or non-bool `previewing` means onboarding has not finished.
bool IsPreviewing(const base::DictValue& root) {
  return root.FindBool(ntp::kWidgetPlatformPreviewingKey).value_or(true);
}

bool HasEnabledEligibleWidget(
    const base::DictValue& root,
    std::string_view preset_id,
    const base::flat_map<std::string, int>& eligible_module_name_ids) {
  return std::ranges::any_of(
      ReadPresetLayout(root, preset_id), [&](const WidgetLayoutItemPtr& item) {
        return item->enabled &&
               eligible_module_name_ids.contains(item->module_id);
      });
}

// Returns whether `UpdateWidgetPlatformState()` should end an active preview:
// true once the impression cap is reached, a preset has been selected during
// onboarding, a non-default preset is already active, or the active preset
// already has an enabled eligible widget.
bool ShouldEndPreviewOnUpdate(
    const base::DictValue& root,
    const PrefService* pref_service,
    const base::flat_map<std::string, int>& eligible_module_name_ids) {
  if (!IsPreviewing(root)) {
    return false;
  }
  if (pref_service->GetInteger(
          ntp_prefs::kNtpWidgetOnboardingImpressionCount) >=
      kWidgetOnboardingMaxImpressionCount) {
    return true;
  }
  if (root.FindBool(ntp::kWidgetPlatformOnboardingPresetSelectedKey)
          .value_or(false)) {
    return true;
  }
  const std::optional<std::string> active_id = GetStoredActivePresetId(root);
  return active_id.has_value() &&
         (*active_id != ntp::kClassicWidgetPresetId ||
          HasEnabledEligibleWidget(root, *active_id, eligible_module_name_ids));
}

void SavePresetLayout(PrefService* pref_service,
                      std::string_view preset_id,
                      const std::vector<WidgetLayoutItemPtr>& items,
                      bool end_preview = false) {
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
  if (end_preview) {
    root.Set(ntp::kWidgetPlatformPreviewingKey, false);
  }
  pref_service->SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(root));
}

}  // namespace

namespace ntp {

std::set<std::string> GetEnabledWidgetModuleIds(
    const PrefService* pref_service) {
  CHECK(pref_service);
  const base::DictValue& current =
      pref_service->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::optional<std::string> active_preset_id =
      GetStoredActivePresetId(current);
  if (!active_preset_id.has_value()) {
    return {};
  }

  std::set<std::string> enabled_ids;
  for (const auto& item : ReadPresetLayout(current, *active_preset_id)) {
    if (item->enabled) {
      enabled_ids.insert(item->module_id);
    }
  }
  return enabled_ids;
}

void SetWidgetModulesDisabled(PrefService* pref_service,
                              const std::vector<std::string>& module_ids,
                              bool disabled) {
  CHECK(pref_service);
  if (module_ids.empty()) {
    return;
  }

  const base::DictValue& current =
      pref_service->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::optional<std::string> active_preset_id =
      GetStoredActivePresetId(current);
  if (!active_preset_id.has_value()) {
    return;
  }

  std::vector<WidgetLayoutItemPtr> items =
      ReadPresetLayout(current, *active_preset_id);
  bool layout_modified = false;
  for (const std::string& module_id : module_ids) {
    auto it = std::ranges::find(
        items, module_id,
        [](const WidgetLayoutItemPtr& item) { return item->module_id; });
    if (it != items.end()) {
      if ((*it)->enabled != !disabled) {
        (*it)->enabled = !disabled;
        if (!disabled) {
          std::rotate(it, std::next(it), items.end());
        }
        layout_modified = true;
      }
    } else {
      items.push_back(WidgetLayoutItem::New(
          module_id, GetDefaultWidgetSize(module_id), !disabled));
      layout_modified = true;
    }
  }

  if (!layout_modified) {
    return;
  }

  // Enabling a widget on `classic` ends onboarding preview immediately so the
  // onboarding banner does not remain above the newly added widget.
  const bool end_preview =
      !disabled && *active_preset_id == ntp::kClassicWidgetPresetId;
  SavePresetLayout(pref_service, *active_preset_id, items, end_preview);
}

bool IsFocusModeEnabled(const PrefService* pref_service) {
  return IsWidgetPlatformEnabled(pref_service) &&
         pref_service->GetBoolean(ntp_prefs::kNtpFocusModeEnabled);
}

void SetFocusModeEnabled(PrefService* pref_service, bool enabled) {
  if (!IsWidgetPlatformEnabled(pref_service)) {
    return;
  }
  pref_service->SetBoolean(ntp_prefs::kNtpFocusModeEnabled, enabled);
}

bool IsEligibleForWidgetPresetsIPH(
    const PrefService* pref_service,
    const std::vector<ntp::ModuleIdDetail>& module_id_details) {
  if (!IsWidgetPlatformEnabled(pref_service) ||
      IsFocusModeEnabled(pref_service)) {
    return false;
  }
  if (pref_service->GetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount) >
      0) {
    return false;
  }
  const base::DictValue& root =
      pref_service->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::optional<std::string> active_preset_id =
      GetStoredActivePresetId(root);
  if (!active_preset_id.has_value() ||
      *active_preset_id != ntp::kClassicWidgetPresetId) {
    return false;
  }
  const std::set<std::string> enabled_ids =
      GetEnabledWidgetModuleIds(pref_service);
  return std::ranges::any_of(module_id_details,
                             [&](const ntp::ModuleIdDetail& detail) {
                               return enabled_ids.contains(detail.id_);
                             });
}

}  // namespace ntp

WidgetPlatformPageHandler::WidgetPlatformPageHandler(
    mojo::PendingReceiver<ntp::widget_platform::mojom::PageHandler>
        pending_page_handler,
    mojo::PendingRemote<ntp::widget_platform::mojom::Page> pending_page,
    PrefService* pref_service,
    const std::vector<ntp::ModuleIdDetail>& module_id_details,
    LegacyModuleIdsGetter legacy_module_ids_getter,
    bool end_preview_on_update,
    base::RepeatingClosure on_active_preset_changed)
    : pref_service_(pref_service),
      legacy_module_ids_getter_(std::move(legacy_module_ids_getter)),
      end_preview_on_update_(end_preview_on_update),
      on_active_preset_changed_(std::move(on_active_preset_changed)),
      page_(std::move(pending_page)),
      receiver_(this, std::move(pending_page_handler)) {
  CHECK(pref_service_);
  for (const auto& detail : module_id_details) {
    if (!detail.id_.empty()) {
      eligible_module_name_ids_.emplace(detail.id_, detail.name_message_id_);
    }
  }

  pref_change_registrar_.Init(pref_service_);
  pref_change_registrar_.Add(
      ntp_prefs::kNtpWidgetPlatformPresets,
      base::BindRepeating(
          &WidgetPlatformPageHandler::OnWidgetPlatformPresetsPrefChanged,
          base::Unretained(this)));
  pref_change_registrar_.Add(
      ntp_prefs::kNtpFocusModeEnabled,
      base::BindRepeating(&WidgetPlatformPageHandler::UpdateFocusModeEnabled,
                          base::Unretained(this)));
  pref_change_registrar_.Add(
      ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed,
      base::BindRepeating(&WidgetPlatformPageHandler::PushWidgetPlatformState,
                          base::Unretained(this)));
}

WidgetPlatformPageHandler::~WidgetPlatformPageHandler() = default;

void WidgetPlatformPageHandler::UpdateWidgetPlatformState() {
  const base::DictValue& current =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  base::DictValue updated = current.Clone();
  bool modified = PopulateMissingBuiltInPresets(updated, pref_service_,
                                                legacy_module_ids_getter_);

  // Without an active preset, initialize to `classic` and only start
  // onboarding preview when `classic` has no enabled eligible widgets.
  if (!GetStoredActivePresetId(updated).has_value()) {
    updated.Set(ntp::kWidgetPlatformActivePresetIdKey,
                ntp::kClassicWidgetPresetId);
    updated.Set(ntp::kWidgetPlatformPreviewingKey,
                !HasEnabledEligibleWidget(updated, ntp::kClassicWidgetPresetId,
                                          eligible_module_name_ids_));
    modified = true;
  }

  // Ending a pending preview keeps the active preset.
  if (end_preview_on_update_ &&
      ShouldEndPreviewOnUpdate(updated, pref_service_,
                               eligible_module_name_ids_)) {
    updated.Set(ntp::kWidgetPlatformPreviewingKey, false);
    modified = true;
  }

  if (modified) {
    pref_service_->SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                           std::move(updated));
    // `SetDict()` already notifies `OnWidgetPlatformPresetsPrefChanged()`.
    return;
  }
  PushWidgetPlatformState();
}

void WidgetPlatformPageHandler::RecordOnboardingImpression() {
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  if (!GetStoredActivePresetId(root).has_value() || !IsPreviewing(root)) {
    return;
  }
  const int count =
      pref_service_->GetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount);
  // Reaching the cap does not end the preview here; the next
  // `UpdateWidgetPlatformState()` does, so the open page keeps its banner.
  if (count >= kWidgetOnboardingMaxImpressionCount) {
    return;
  }
  pref_service_->SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount,
                            std::max(0, count) + 1);
}

void WidgetPlatformPageHandler::SetWidgetSize(const std::string& module_id,
                                              WidgetSizePtr new_size) {
  if (HasFixedWidgetSize(module_id)) {
    return;
  }
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::optional<std::string> active_preset_id =
      GetStoredActivePresetId(root);
  if (!active_preset_id.has_value() || IsPreviewing(root)) {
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
  if (!active_preset_id.has_value() || IsPreviewing(root)) {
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
    const std::string& preset_id,
    bool previewing) {
  if (!std::ranges::contains(kBuiltInPresets, preset_id, &BuiltInPreset::id)) {
    return;
  }
  const base::DictValue& current =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const std::string* stored_active_id =
      current.FindString(ntp::kWidgetPlatformActivePresetIdKey);
  const bool preset_changed =
      !stored_active_id || *stored_active_id != preset_id;
  if (!preset_changed && IsPreviewing(current) == previewing) {
    return;
  }

  base::DictValue root = current.Clone();
  PopulateMissingBuiltInPresets(root, pref_service_, legacy_module_ids_getter_);
  root.Set(ntp::kWidgetPlatformActivePresetIdKey, preset_id);
  root.Set(ntp::kWidgetPlatformPreviewingKey, previewing);
  if (previewing && preset_id != ntp::kClassicWidgetPresetId) {
    root.Set(ntp::kWidgetPlatformOnboardingPresetSelectedKey, true);
  }
  pref_service_->SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(root));
  if (preset_changed && on_active_preset_changed_) {
    on_active_preset_changed_.Run();
  }
}

void WidgetPlatformPageHandler::UpdatePresetDetails() {
  std::vector<PresetDetailsPtr> presets = BuildPresetDetails();
  last_pushed_preset_details_ = mojo::Clone(presets);
  page_->SetWidgetPresetDetails(std::move(presets));
}

void WidgetPlatformPageHandler::SetFocusModeEnabled(bool enabled) {
  ntp::SetFocusModeEnabled(pref_service_, enabled);
}

void WidgetPlatformPageHandler::UpdateFocusModeEnabled() {
  page_->SetFocusModeEnabled(IsFocusModeEnabled());
}

void WidgetPlatformPageHandler::SetBrowseWidgetsDismissed(bool dismissed) {
  if (pref_service_->GetBoolean(
          ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed) == dismissed) {
    return;
  }
  pref_service_->SetBoolean(ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed,
                            dismissed);
}

void WidgetPlatformPageHandler::ResetWidgetPreset(
    const std::string& preset_id) {
  if (!std::ranges::contains(kBuiltInPresets, preset_id, &BuiltInPreset::id)) {
    return;
  }

  base::DictValue defaults_root;
  PopulateMissingBuiltInPresets(defaults_root, pref_service_, {});
  SavePresetLayout(pref_service_, preset_id,
                   ReadPresetLayout(defaults_root, preset_id));
}

void WidgetPlatformPageHandler::OnWidgetPlatformPresetsPrefChanged() {
  PushWidgetPlatformState();
  if (!last_pushed_preset_details_.has_value()) {
    return;
  }
  std::vector<PresetDetailsPtr> presets = BuildPresetDetails();
  if (mojo::Equals(*last_pushed_preset_details_, presets)) {
    return;
  }
  last_pushed_preset_details_ = mojo::Clone(presets);
  page_->SetWidgetPresetDetails(std::move(presets));
}

void WidgetPlatformPageHandler::PushWidgetPlatformState() {
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  auto state = WidgetPlatformState::New();
  state->active_preset_id = GetStoredActivePresetId(root);
  state->previewing = IsPreviewing(root);
  state->browse_widgets_dismissed = pref_service_->GetBoolean(
      ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed);

  if (state->active_preset_id.has_value()) {
    std::vector<WidgetLayoutItemPtr> stored =
        ReadPresetLayout(root, *state->active_preset_id);
    state->layout.reserve(stored.size());

    for (auto& item : stored) {
      if (eligible_module_name_ids_.contains(item->module_id)) {
        state->layout.push_back(std::move(item));
      }
    }
  }

  page_->SetWidgetPlatformState(std::move(state));
}

std::vector<PresetDetailsPtr> WidgetPlatformPageHandler::BuildPresetDetails()
    const {
  const base::DictValue& root =
      pref_service_->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  const base::DictValue* stored_presets =
      root.FindDict(ntp::kWidgetPlatformPresetsKey);
  base::DictValue defaults_root;
  PopulateMissingBuiltInPresets(defaults_root, pref_service_, {});

  auto keep_enabled_eligible = [this](std::vector<WidgetLayoutItemPtr> items) {
    std::erase_if(items, [this](const WidgetLayoutItemPtr& item) {
      return !item->enabled ||
             !eligible_module_name_ids_.contains(item->module_id);
    });
    return items;
  };

  std::vector<PresetDetailsPtr> presets;
  presets.reserve(kBuiltInPresets.size());

  for (const BuiltInPreset& preset : kBuiltInPresets) {
    std::vector<WidgetLayoutItemPtr> active_items =
        keep_enabled_eligible(ReadPresetLayout(defaults_root, preset.id));
    bool edited = false;
    const base::DictValue* stored_preset =
        stored_presets ? stored_presets->FindDict(preset.id) : nullptr;
    if (stored_preset && stored_preset->FindList(ntp::kWidgetPresetLayoutKey)) {
      std::vector<WidgetLayoutItemPtr> stored_items =
          keep_enabled_eligible(ReadPresetLayout(root, preset.id));
      edited = !mojo::Equals(stored_items, active_items);
      active_items = std::move(stored_items);
    }

    std::vector<std::u16string> widget_names;
    widget_names.reserve(active_items.size());
    for (const WidgetLayoutItemPtr& item : active_items) {
      widget_names.push_back(l10n_util::GetStringUTF16(
          eligible_module_name_ids_.at(item->module_id)));
    }

    std::u16string summary;
    if (!widget_names.empty()) {
      summary = base::i18n::IcuBridge::GetInstance()
                    .list_formatter()
                    ->FormatStandardList(widget_names);
    } else if (preset.id == ntp::kClassicWidgetPresetId) {
      summary = l10n_util::GetStringUTF16(
          IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_SIDE_PANEL_DESCRIPTION);
    } else {
      summary = l10n_util::GetStringUTF16(
          IDS_NTP_WIDGET_PLATFORM_PRESET_EMPTY_SIDE_PANEL_DESCRIPTION);
    }

    std::string side_panel_description =
        edited
            ? l10n_util::GetStringFUTF8(
                  IDS_NTP_WIDGET_PLATFORM_PRESET_EDITED_SIDE_PANEL_DESCRIPTION,
                  summary)
            : base::UTF16ToUTF8(summary);

    presets.push_back(PresetDetails::New(
        std::string(preset.id),
        l10n_util::GetStringUTF8(preset.label_message_id),
        l10n_util::GetStringUTF8(preset.description_message_id),
        GURL(base::StrCat(
            {chrome::kChromeUINewTabPageURL, preset.thumbnail_path})),
        edited, std::move(side_panel_description)));
  }

  return presets;
}

bool WidgetPlatformPageHandler::IsFocusModeEnabled() const {
  return ntp::IsFocusModeEnabled(pref_service_);
}
