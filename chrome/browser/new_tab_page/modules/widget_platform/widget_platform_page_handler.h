// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGET_PLATFORM_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGET_PLATFORM_PAGE_HANDLER_H_

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform.mojom.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class PrefService;

namespace ntp {

// Built-in preset ID for the initial default preset (defaults to empty and is
// seeded from enabled legacy NTP modules when first initialized).
inline constexpr char kClassicWidgetPresetId[] = "classic";

// Built-in preset ID for the productivity preset (Google Calendar, Drive, and
// Launchpad enabled at default size).
inline constexpr char kProductivityWidgetPresetId[] = "productivity";

// Defaults for a widget's grid span (`col_span` x `row_span`).
inline constexpr uint8_t kDefaultWidgetColSpan = 1;
inline constexpr uint8_t kDefaultWidgetRowSpan = 1;

// Dictionary keys inside `ntp_prefs::kNtpWidgetPlatformPresets`.
inline constexpr char kWidgetPlatformActivePresetIdKey[] = "active_preset_id";
inline constexpr char kWidgetPlatformPreviewingKey[] = "previewing";
inline constexpr char kWidgetPlatformOnboardingPresetSelectedKey[] =
    "onboarding_preset_selected";
inline constexpr char kWidgetPlatformPresetsKey[] = "presets";
inline constexpr char kWidgetPresetLayoutKey[] = "layout";
inline constexpr char kWidgetIdKey[] = "widget_id";
inline constexpr char kWidgetColSpanKey[] = "col_span";
inline constexpr char kWidgetRowSpanKey[] = "row_span";
inline constexpr char kWidgetEnabledKey[] = "enabled";

// Returns the set of enabled module IDs in the active preset stored in
// `ntp_prefs::kNtpWidgetPlatformPresets`, or empty if no preset is active.
std::set<std::string> GetEnabledWidgetModuleIds(
    const PrefService* pref_service);

// Updates the `enabled` state of `module_ids` in the active preset stored in
// `ntp_prefs::kNtpWidgetPlatformPresets`. Re-enabled modules preserve their
// saved size and are moved to the end of the layout. Enabling a module on
// `classic` while previewing also ends the onboarding preview.
void SetWidgetModulesDisabled(PrefService* pref_service,
                              const std::vector<std::string>& module_ids,
                              bool disabled);

// Returns whether Focus Mode is currently enabled. Returns false when
// `ntp::IsWidgetPlatformEnabled(pref_service)` is false (including when
// `pref_service` is null).
bool IsFocusModeEnabled(const PrefService* pref_service);

// Persists `enabled` to `ntp_prefs::kNtpFocusModeEnabled`. No-op when
// `ntp::IsWidgetPlatformEnabled(pref_service)` is false (including when
// `pref_service` is null).
void SetFocusModeEnabled(PrefService* pref_service, bool enabled);

// Returns whether the user is eligible for the NTP widget presets IPH:
// widget platform is enabled, Focus Mode is off, the onboarding banner has
// never been shown, and `classic` is active with at least one enabled eligible
// widget. Returns false when `pref_service` is null.
bool IsEligibleForWidgetPresetsIPH(
    const PrefService* pref_service,
    const std::vector<ntp::ModuleIdDetail>& module_id_details);

}  // namespace ntp

// Handles Mojo requests for NTP widget platform layout, presets (backed by
// `ntp_prefs::kNtpWidgetPlatformPresets`), and Focus Mode (backed by
// `ntp_prefs::kNtpFocusModeEnabled`). Observes pref changes so all open NTP
// tabs and Customize Chrome side panels stay in sync.
class WidgetPlatformPageHandler
    : public ntp::widget_platform::mojom::PageHandler {
 public:
  using LegacyModuleIdsGetter =
      base::RepeatingCallback<std::vector<std::string>()>;

  // `pref_service` must outlive this handler. `module_id_details` lists widgets
  // eligible on the widget platform; `legacy_module_ids_getter` returns enabled
  // legacy NTP module IDs and is invoked lazily only when initializing the
  // `classic` preset for the first time. Pass false for
  // `end_preview_on_update` to keep an active preview open on
  // `UpdateWidgetPlatformState()`. When non-null, `on_active_preset_changed`
  // runs only when `SetActiveWidgetPreset()` changes the active preset through
  // this handler.
  WidgetPlatformPageHandler(
      mojo::PendingReceiver<ntp::widget_platform::mojom::PageHandler>
          pending_page_handler,
      mojo::PendingRemote<ntp::widget_platform::mojom::Page> pending_page,
      PrefService* pref_service,
      const std::vector<ntp::ModuleIdDetail>& module_id_details,
      LegacyModuleIdsGetter legacy_module_ids_getter,
      bool end_preview_on_update = true,
      base::RepeatingClosure on_active_preset_changed = {});

  WidgetPlatformPageHandler(const WidgetPlatformPageHandler&) = delete;
  WidgetPlatformPageHandler& operator=(const WidgetPlatformPageHandler&) =
      delete;

  ~WidgetPlatformPageHandler() override;

  // ntp::widget_platform::mojom::PageHandler:
  void UpdateWidgetPlatformState() override;
  void RecordOnboardingImpression() override;
  void SetWidgetSize(
      const std::string& module_id,
      ntp::widget_platform::mojom::WidgetSizePtr new_size) override;
  void SetWidgetPosition(
      const std::string& module_id,
      const std::optional<std::string>& insert_before_module_id) override;
  void SetActiveWidgetPreset(const std::string& preset_id,
                             bool previewing) override;
  void UpdatePresetDetails() override;
  void SetFocusModeEnabled(bool enabled) override;
  void UpdateFocusModeEnabled() override;
  void SetBrowseWidgetsDismissed(bool dismissed) override;
  void ResetWidgetPreset(const std::string& preset_id) override;

 private:
  void OnWidgetPlatformPresetsPrefChanged();
  // Pushes the current `WidgetPlatformState` snapshot to `page_` without
  // modifying `pref_service_`.
  void PushWidgetPlatformState();
  // Builds built-in preset details without writing prefs; missing layouts fall
  // back to built-in defaults.
  std::vector<ntp::widget_platform::mojom::PresetDetailsPtr>
  BuildPresetDetails() const;
  bool IsFocusModeEnabled() const;

  raw_ptr<PrefService> const pref_service_;
  base::flat_map<std::string, int> eligible_module_name_ids_;
  LegacyModuleIdsGetter legacy_module_ids_getter_;
  const bool end_preview_on_update_;
  base::RepeatingClosure on_active_preset_changed_;
  // Last details pushed to `page_`; `std::nullopt` until
  // `UpdatePresetDetails()` is called, gating and deduplicating re-pushes.
  std::optional<std::vector<ntp::widget_platform::mojom::PresetDetailsPtr>>
      last_pushed_preset_details_;

  mojo::Remote<ntp::widget_platform::mojom::Page> page_;
  mojo::Receiver<ntp::widget_platform::mojom::PageHandler> receiver_;
  PrefChangeRegistrar pref_change_registrar_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_WIDGET_PLATFORM_WIDGET_PLATFORM_PAGE_HANDLER_H_
