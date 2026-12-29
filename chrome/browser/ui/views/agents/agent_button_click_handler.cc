// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_button_click_handler.h"

#include <optional>

#include "base/functional/function_ref.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"

namespace agents {

void DispatchAgentButtonClick(BrowserWindowInterface* browser,
                              AgentService& agent_service,
                              const extensions::ExtensionId& extension_id,
                              const AgentButtonClickParams& params,
                              base::FunctionRef<void()> close_flyout,
                              base::FunctionRef<void()> toggle_flyout) {
  if (params.is_side_panel_active) {
    close_flyout();
    agent_service.MarkConversationsSeen(extension_id);
    if (SidePanelUI* side_panel_ui = SidePanelUI::From(browser)) {
      side_panel_ui->Close();
      return;
    }
  }
  Profile* profile = browser ? browser->GetProfile() : nullptr;
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  switch (prefs::GetLeftClickAction(prefs)) {
    case prefs::LeftClickAction::kOpenFlyout:
      if (params.suppress_flyout_toggle) {
        close_flyout();
        return;
      }
      if (params.flyout_disabled) {
        close_flyout();
        if (browser && browser->GetSessionID().is_valid()) {
          agent_service.NotifyEntryPointAction(
              extension_id,
              {.type = AgentService::EntryPointAction::Type::kClick,
               .window_id = browser->GetSessionID().id()});
        }
        return;
      }
      toggle_flyout();
      return;
    case prefs::LeftClickAction::kNewFullScreenChat:
      close_flyout();
      agent_service.MarkConversationsSeen(extension_id);
      agent_service.NotifyFlyoutAction(
          extension_id,
          {.type = AgentService::FlyoutAction::Type::kNewConversation});
      if (browser && browser->GetSessionID().is_valid()) {
        agent_service.NotifyEntryPointAction(
            extension_id,
            {.type = AgentService::EntryPointAction::Type::kNewConversation,
             .window_id = browser->GetSessionID().id()});
      }
      return;
    case prefs::LeftClickAction::kChatAboutCurrentTab: {
      close_flyout();
      agent_service.MarkConversationsSeen(extension_id);
      std::optional<int> tab_id;
      if (tabs::TabInterface* tab =
              browser ? browser->GetActiveTabInterface() : nullptr) {
        const SessionID session_id =
            sessions::SessionTabHelper::IdForTab(tab->GetContents());
        if (session_id.is_valid()) {
          tab_id = session_id.id();
        }
      }
      agent_service.NotifyFlyoutAction(
          extension_id,
          {.type = AgentService::FlyoutAction::Type::kChatAboutTab,
           .tab_id = tab_id});
      if (browser && browser->GetSessionID().is_valid()) {
        agent_service.NotifyEntryPointAction(
            extension_id,
            {.type = AgentService::EntryPointAction::Type::kChatAboutTab,
             .window_id = browser->GetSessionID().id(),
             .tab_id = tab_id});
      }
      return;
    }
  }
}

}  // namespace agents
