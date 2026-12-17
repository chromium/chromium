// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/contextual_search/desktop_query_contextualizer_delegate.h"

#include <algorithm>

#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace contextual_tasks {

DesktopQueryContextualizerDelegate::DesktopQueryContextualizerDelegate(
    Profile* profile,
    GetSessionHandleCallback get_session_callback,
    GetViewportEncodingOptionsCallback get_viewport_options_callback,
    ContextualTasksContextService* service,
    GetBrowserWindowInterfaceCallback get_browser_window_interface_callback)
    : profile_(profile),
      get_session_callback_(std::move(get_session_callback)),
      get_viewport_options_callback_(std::move(get_viewport_options_callback)),
      service_(service),
      get_browser_window_interface_callback_(
          std::move(get_browser_window_interface_callback)) {}

DesktopQueryContextualizerDelegate::~DesktopQueryContextualizerDelegate() =
    default;

GURL DesktopQueryContextualizerDelegate::GetTabUrl(
    QueryContextualizer::TabId id) {
  auto* tab = GetTab(id);
  if (!tab || !tab->GetContents()) {
    return GURL();
  }
  return tab->GetContents()->GetLastCommittedURL();
}

SessionID DesktopQueryContextualizerDelegate::GetTabSessionId(
    QueryContextualizer::TabId id) {
  auto* tab = GetTab(id);
  if (!tab || !tab->GetContents()) {
    return SessionID::InvalidValue();
  }
  return sessions::SessionTabHelper::IdForTab(tab->GetContents());
}

void DesktopQueryContextualizerDelegate::GetPageContext(
    QueryContextualizer::TabId id,
    base::OnceCallback<void(std::unique_ptr<lens::ContextualInputData>)>
        callback) {
  auto* tab = GetTab(id);
  if (!tab) {
    std::move(callback).Run(nullptr);
    return;
  }

  auto* tab_contextualization_controller =
      lens::TabContextualizationController::From(tab);
  if (!tab_contextualization_controller) {
    std::move(callback).Run(nullptr);
    return;
  }

  tab_contextualization_controller->GetPageContext(std::move(callback));
}

bool DesktopQueryContextualizerDelegate::IsTabValid(
    QueryContextualizer::TabId id) {
  return GetTab(id) != nullptr;
}

std::optional<lens::ImageEncodingOptions> DesktopQueryContextualizerDelegate::
    GetTabViewportEncodingOptionsForQueryContextualizer() {
  return get_viewport_options_callback_.Run();
}

contextual_search::ContextualSearchSessionHandle*
DesktopQueryContextualizerDelegate::
    GetOrCreateSessionHandleForQueryContextualizer() {
  return get_session_callback_.Run();
}

void DesktopQueryContextualizerDelegate::GetRelevantTabsForQuery(
    const std::string& query_text,
    const std::vector<GURL>& attached_context_urls,
    base::OnceCallback<void(std::vector<QueryContextualizer::TabId>)>
        callback) {
  BrowserWindowInterface* browser_window_interface =
      get_browser_window_interface_callback_.Run();
  if (!profile_ || !service_ || !browser_window_interface ||
      browser_window_interface->GetProfile() != profile_) {
    std::move(callback).Run({});
    return;
  }

  contextual_tasks::TabSelectionOptions tab_selection_options;
  tab_selection_options.tab_selection_timeout =
      contextual_tasks::GetSmartTabSharingTabSelectionTimeout();
  tab_selection_options.browser_window_interface =
      browser_window_interface->GetWeakPtr();

  contextual_tasks::ConversationThread conversation_thread;
  conversation_thread.query = query_text;

  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetOrCreateSessionHandleForQueryContextualizer();
  if (session_handle) {
    conversation_thread.previous_turns = session_handle->previous_turns();
    conversation_thread.shared_tab_titles =
        session_handle->GetSubmittedContextTabTitles();
  }

  service_->GetRelevantTabsForConversationThread(
      tab_selection_options, conversation_thread, attached_context_urls,
      base::BindOnce(
          [](base::WeakPtr<DesktopQueryContextualizerDelegate> self,
             base::WeakPtr<BrowserWindowInterface> browser_window_interface,
             base::OnceCallback<void(std::vector<QueryContextualizer::TabId>)>
                 cb,
             std::vector<base::WeakPtr<content::WebContents>> relevant_tabs) {
            if (!self) {
              std::move(cb).Run({});
              return;
            }
            std::vector<QueryContextualizer::TabId> tab_ids;
            for (const auto& weak_wc : relevant_tabs) {
              if (!weak_wc) {
                continue;
              }
              tabs::TabInterface* tab =
                  tabs::TabInterface::MaybeGetFromContents(weak_wc.get());
              if (tab && tab->GetProfile() == self->profile_) {
                tab_ids.push_back(tab->GetHandle().raw_value());
              }
            }
#if !BUILDFLAG(IS_ANDROID)
            if (browser_window_interface &&
                browser_window_interface->GetProfile() == self->profile_) {
              auto* controller = ContextualTasksPanelController::From(
                  browser_window_interface.get());
              if (controller && controller->IsPanelOpenForContextualTask()) {
                tabs::TabInterface* active_tab =
                    browser_window_interface->GetActiveTabInterface();
                if (active_tab && active_tab->GetProfile() == self->profile_) {
                  QueryContextualizer::TabId active_tab_id =
                      active_tab->GetHandle().raw_value();
                  if (!std::ranges::contains(tab_ids, active_tab_id)) {
                    tab_ids.push_back(active_tab_id);
                  }
                }
              }
            }
#endif  // !BUILDFLAG(IS_ANDROID)
            std::move(cb).Run(std::move(tab_ids));
          },
          weak_ptr_factory_.GetWeakPtr(),
          browser_window_interface->GetWeakPtr(), std::move(callback)));
}

tabs::TabInterface* DesktopQueryContextualizerDelegate::GetTab(
    QueryContextualizer::TabId id) {
  // Tab handles are global across profiles, so only return tabs from the
  // profile this delegate serves.
  return GetTabForProfile(id, profile_);
}

}  // namespace contextual_tasks
