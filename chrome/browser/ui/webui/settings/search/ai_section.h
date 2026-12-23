// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AI_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AI_SECTION_H_

#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace settings_search {

// Searchable settings on the AI page and its subpages. Each item is registered
// under the same conditions that show its control on the page.
class AiSection : public SettingsSection {
 public:
  AiSection(SettingsSearchRegistry* registry, Profile* profile);
  AiSection(const AiSection&) = delete;
  AiSection& operator=(const AiSection&) = delete;
  ~AiSection() override;

 private:
  enum class ActiveGlicSection {
    kNone,
    kGemini,
    kGeminiEnterprise,
  };

  void RegisterSearchItems();
  void RegisterInlineCueMenuItems();
  void RegisterStaticGeminiItems();
  void RegisterStaticGeminiEnterpriseItems();
  void UpdateGlicItems();
  void UpdateGeminiDynamicItems(bool disallowed_by_admin);
  void UpdateProviderSwitcherItem();
  void UpdateGlicShortcutItems();
  void UpdateWebActuationItems();
  void UpdateExperimentalTriggeringItem();

  const raw_ptr<Profile> profile_;
  // Latched at construction to match loadTimeData ("aiSettingsSection",
  // "glicCanUseLive", "showGeminiPersonalContextLink", "showInstructionLink",
  // "showGlicExperimentalTriggering") and route.ts, which are evaluated once
  // when Settings loads.
  ActiveGlicSection active_glic_section_ = ActiveGlicSection::kNone;
  bool can_use_live_at_load_ = false;
  bool show_personal_context_at_load_ = false;
  bool show_instructions_at_load_ = false;
  bool show_experimental_triggering_at_load_ = false;
  // Live state pushed to the open Settings page by GlicHandler / prefs.
  std::optional<bool> glic_disallowed_by_admin_;
  bool provider_switcher_registered_ = false;
  bool shortcuts_registered_ = false;
  bool auto_browse_registered_ = false;
  bool experimental_triggering_registered_ = false;
  std::vector<mojom::SettingId> gemini_dynamic_item_ids_;
  base::CallbackListSubscription allowed_changed_subscription_;
  base::CallbackListSubscription web_actuation_pref_subscription_;
  PrefChangeRegistrar local_state_pref_change_registrar_;
  PrefChangeRegistrar profile_pref_change_registrar_;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AI_SECTION_H_
