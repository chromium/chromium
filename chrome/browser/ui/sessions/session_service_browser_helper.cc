// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/sessions/session_service_browser_helper.h"

#include "base/check_deref.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/app_session_service.h"
#include "chrome/browser/sessions/app_session_service_factory.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/sessions/session_service_lookup.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/sessions/session_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/range/range.h"

namespace {

void UpdateTabGroupSessionMetadata(Profile& profile,
                                   TabStripModel& tab_strip_model,
                                   SessionID session_id,
                                   const tab_groups::TabGroupId& group_id) {
  if (!session_tab_group_utils::IsPersistableTabGroup(tab_strip_model,
                                                      group_id)) {
    return;
  }
  SessionService* const session_service =
      SessionServiceFactory::GetForProfile(&profile);
  if (!session_service) {
    return;
  }

  const tab_groups::TabGroupVisualData* visual_data =
      tab_strip_model.group_model()->GetTabGroup(group_id)->visual_data();

  session_service->SetTabGroupMetadata(session_id, group_id, visual_data);
}

void PromoteClosedTabsForGroup(Profile& profile,
                               TabStripModel& tab_strip_model,
                               const tab_groups::TabGroupId& group_id) {
  if (!session_tab_group_utils::IsPersistableTabGroup(tab_strip_model,
                                                      group_id)) {
    return;
  }
  sessions::TabRestoreService* const tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(&profile);
  if (!tab_restore_service) {
    return;
  }

  const tab_groups::TabGroupVisualData* visual_data =
      tab_strip_model.group_model()->GetTabGroup(group_id)->visual_data();
  tab_restore_service->PromoteEphemeralTabGroup(group_id, *visual_data);
}

}  // namespace

DEFINE_USER_DATA(SessionServiceBrowserHelper);

// static
SessionServiceBrowserHelper* SessionServiceBrowserHelper::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

SessionServiceBrowserHelper::SessionServiceBrowserHelper(
    TabStripModel* tab_strip_model,
    SessionID session_id,
    BrowserWindowInterface::Type browser_type,
    Profile* profile,
    const BrowserWindowCreateParams* create_params,
    ui::UnownedUserDataHost& host)
    : scoped_unowned_user_data_(host, *this),
      tab_strip_model_(CHECK_DEREF(tab_strip_model)),
      session_id_(session_id),
      browser_type_(browser_type),
      profile_(CHECK_DEREF(profile)) {
  tab_strip_model_->AddObserver(this);

#if BUILDFLAG(IS_OZONE)
  SessionServiceBase* session_service =
      GetAppropriateSessionServiceForSessionRestore(&*profile_, browser_type_);
  if (session_service && session_service->GetPlatformSessionId()) {
    const int32_t restore_id = CHECK_DEREF(create_params).restore_id;
    platform_session_data_ = ui::PlatformSessionWindowData{
        .session_id = session_service->GetPlatformSessionId().value(),
        .window_id = session_id_.id(),
        .restore_id =
            restore_id > 0 ? std::optional<int32_t>(restore_id) : std::nullopt};
  }
#endif  // BUILDFLAG(IS_OZONE)
}

SessionServiceBrowserHelper::~SessionServiceBrowserHelper() = default;

void SessionServiceBrowserHelper::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  switch (change.type()) {
    case TabStripModelChange::kInserted: {
      for (const auto& contents : change.GetInsert()->contents) {
        sessions::SessionTabHelper::FromWebContents(contents.contents)
            ->SetWindowID(session_id_);

        SyncHistoryWithTabs(contents.index);

        SessionServiceBase* service = GetSessionService();
        if (service) {
          service->TabInserted(contents.contents);
          int new_active_index = tab_strip_model->active_index();
          if (contents.index < new_active_index) {
            service->SetSelectedTabInWindow(session_id_, new_active_index);
          }
        }
      }
      break;
    }
    case TabStripModelChange::kRemoved: {
      for (const auto& contents : change.GetRemove()->contents) {
        SessionServiceBase* service = GetSessionService();
        if (service &&
            TabRemoveReasonUtils::WillDeleteTab(contents.remove_reason)) {
          service->TabClosing(contents.contents);
        }

        if (!tab_strip_model->closing_all()) {
          SessionServiceBase* service_existing = GetSessionServiceIfExisting();
          if (service_existing) {
            service_existing->SetSelectedTabInWindow(
                session_id_, tab_strip_model->active_index());
          }
          SyncHistoryWithTabs(0);
        }
      }
      break;
    }
    case TabStripModelChange::kMoved: {
      auto* move = change.GetMove();
      SyncHistoryWithTabs(std::min(move->from_index, move->to_index));
      break;
    }
    case TabStripModelChange::kReplaced: {
      auto* replace = change.GetReplace();
      SessionServiceBase* session_service = GetSessionService();
      if (session_service) {
        session_service->TabClosing(replace->old_contents);
      }

      // Insert new session logic:
      sessions::SessionTabHelper::FromWebContents(replace->new_contents)
          ->SetWindowID(session_id_);
      SyncHistoryWithTabs(replace->index);
      if (session_service) {
        session_service->TabInserted(replace->new_contents);
        int new_active_index = tab_strip_model->active_index();
        if (replace->index < new_active_index) {
          session_service->SetSelectedTabInWindow(session_id_,
                                                  new_active_index);
        }

        // The new_contents may end up with a different navigation stack. Force
        // the session service to update itself.
        session_service->TabRestored(
            replace->new_contents,
            tab_strip_model->IsTabPinned(replace->index));
      }
      break;
    }
    case TabStripModelChange::kSelectionOnly:
      break;
  }

  if (!selection.active_tab_changed()) {
    return;
  }

  // Update sessions (selected tab index and last active time). Don't force
  // creation of sessions. If sessions doesn't exist, the change will be picked
  // up by sessions when created.
  SessionServiceBase* service = GetSessionServiceIfExisting();
  if (service && !tab_strip_model->closing_all()) {
    tabs::TabInterface* const new_tab = selection.new_state.active_tab();
    service->SetSelectedTabInWindow(session_id_,
                                    tab_strip_model->active_index());
    service->SetLastActiveTime(session_id_,
                               sessions::SessionTabHelper::IdForTab(
                                   new_tab ? new_tab->GetContents() : nullptr),
                               base::Time::Now());
  }
}

void SessionServiceBrowserHelper::OnTabGroupPromoted(
    const tab_groups::TabGroupId& group) {
  // See comment in `OnTabGroupChanged`.
  CHECK(!IsRelevantToAppSessionService(browser_type_),
        base::NotFatalUntil::M162);
  CHECK(tab_strip_model_->group_model(), base::NotFatalUntil::M162);
  // Promotion is only sent for a group that is in the model and is no longer
  // ephemeral, so it is always persistable.
  CHECK(tab_strip_model_->group_model()->ContainsTabGroup(group),
        base::NotFatalUntil::M162);

  // While the group was ephemeral, its tabs were written to the session as
  // ungrouped and its metadata was not written. Write both now. The focused
  // group is persisted by Browser::OnTabGroupPromoted().
  const gfx::Range tab_range =
      tab_strip_model_->group_model()->GetTabGroup(group)->ListTabs();
  for (tabs::TabInterface* tab :
       tab_strip_model_->GetTabsAtIndices(tab_range.ToIntVector())) {
    UpdateTabGroupSessionDataForTab(tab, group);
  }
  UpdateTabGroupSessionMetadata(*profile_, *tab_strip_model_, session_id_,
                                group);

  PromoteClosedTabsForGroup(*profile_, *tab_strip_model_, group);
}

void SessionServiceBrowserHelper::OnTabGroupChanged(
    const TabGroupChange& change) {
  // If apps ever get tab grouping, this function needs to be updated to
  // retrieve AppSessionService from the correct factory. Additionally,
  // AppSessionService doesn't support SetTabGroupMetadata, so some
  // work to refactor the code to support that into SessionServiceBase
  // would be the best way to achieve that.
  CHECK(!IsRelevantToAppSessionService(browser_type_),
        base::NotFatalUntil::M162);
  CHECK(tab_strip_model_->group_model(), base::NotFatalUntil::M162);

  if (change.type == TabGroupChange::kVisualsChanged) {
    UpdateTabGroupSessionMetadata(*profile_, *tab_strip_model_, session_id_,
                                  change.group);
  } else if (change.type == TabGroupChange::kCreated &&
             change.GetCreateChange()->reason() ==
                 TabGroupChange::TabGroupCreationReason::
                     kInsertedFromAnotherTabstrip) {
    // When a detached group is inserted, we need to update the group of all the
    // corresponding detached tab in session service.
    for (tabs::TabInterface* tab :
         change.GetCreateChange()->GetDetachedTabs()) {
      UpdateTabGroupSessionDataForTab(tab, change.group);
    }
  } else if (change.type == TabGroupChange::kClosed &&
             change.GetCloseChange()->reason() ==
                 TabGroupChange::TabGroupClosureReason::kGroupClosed) {
    sessions::TabRestoreService* tab_restore_service =
        TabRestoreServiceFactory::GetForProfile(&*profile_);
    // When a group is detached, we do not need to add the information for all
    // the detached tabs in tab restore service.
    if (tab_restore_service) {
      tab_restore_service->GroupClosed(change.group);
    }
  }
}

void SessionServiceBrowserHelper::OnTabPinnedStateChanged(tabs::TabHandle tab) {
  // See comment in `OnTabGroupChanged`.
  // TODO(crbug.com/575984047): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!IsRelevantToAppSessionService(browser_type_));
  tabs::TabInterface* tab_interface = tab.Get();
  SessionService* session_service =
      SessionServiceFactory::GetForProfileIfExisting(&*profile_);
  if (session_service && tab_interface) {
    session_service->SetPinnedState(
        session_id_,
        sessions::SessionTabHelper::IdForTab(tab_interface->GetContents()),
        tab_interface->IsPinned());
  }
}

void SessionServiceBrowserHelper::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabHandle tab) {
  if (tabs::TabInterface* tab_interface = tab.Get()) {
    UpdateTabGroupSessionDataForTab(tab_interface, new_group);
  }
}

void SessionServiceBrowserHelper::OnSplitTabChanged(
    const SplitTabChange& change) {
  switch (change.type) {
    case SplitTabChange::Type::kAdded: {
      for (tabs::TabHandle split_tab : change.GetAddedChange()->tab_handles()) {
        if (tabs::TabInterface* tab = split_tab.Get()) {
          UpdateSplitTabSessionData(tab, change.split_id);
        }
      }

      UpdateSplitTabSessionVisualData(change.split_id);
      break;
    }

    case SplitTabChange::Type::kVisualsChanged: {
      // Intermediate ratio updates from dragging shouldn't spam the session
      // storage. They are saved when the drag completes.
      if (!change.GetVisualsChange()->is_intermediate()) {
        UpdateSplitTabSessionVisualData(change.split_id);
      }
      break;
    }

    case SplitTabChange::Type::kContentsChanged: {
      // No need to do anything here since split is still present and no visual
      // information changed.
      break;
    }

    case SplitTabChange::Type::kRemoved: {
      for (tabs::TabHandle split_tab :
           change.GetRemovedChange()->tab_handles()) {
        if (tabs::TabInterface* tab = split_tab.Get()) {
          UpdateSplitTabSessionData(tab, std::nullopt);
        }
      }
      break;
    }
  }
}

void SessionServiceBrowserHelper::SyncHistoryWithTabs(int index) {
  SessionServiceBase* service = GetSessionService();

  SessionService* session_service =
      SessionServiceFactory::GetForProfileIfExisting(&*profile_);

  if (!service && !session_service) {
    return;
  }

  if (index >= tab_strip_model_->count()) {
    return;
  }

  int current_index = index;
  for (tabs::TabCollection::TabIterator it(
           tab_strip_model_->GetTabAtIndex(index));
       it != tab_strip_model_->end(); ++it) {
    content::WebContents* web_contents = it->GetContents();
    if (web_contents) {
      SessionID tab_id = sessions::SessionTabHelper::IdForTab(web_contents);
      if (service) {
        service->SetPinnedState(session_id_, tab_id, it->IsPinned());
      }

      if (!IsRelevantToAppSessionService(browser_type_) && session_service) {
        session_service->SetTabIndexInWindow(session_id_, tab_id,
                                             current_index);

        session_service->SetTabGroup(
            session_id_, tab_id,
            session_tab_group_utils::GetPersistableTabGroupForTab(
                *tab_strip_model_, current_index));
      }
    }
    current_index++;
  }
}

void SessionServiceBrowserHelper::UpdateTabGroupSessionDataForTab(
    tabs::TabInterface* tab,
    std::optional<tab_groups::TabGroupId> group) {
  // See comment in `OnTabGroupChanged`.
  CHECK(!IsRelevantToAppSessionService(browser_type_),
        base::NotFatalUntil::M162);
  if (group.has_value() && !session_tab_group_utils::IsPersistableTabGroup(
                               *tab_strip_model_, *group)) {
    group = std::nullopt;
  }
  SessionService* const session_service =
      SessionServiceFactory::GetForProfile(&*profile_);
  if (!session_service) {
    return;
  }

  session_service->SetTabGroup(
      session_id_, sessions::SessionTabHelper::IdForTab(tab->GetContents()),
      std::move(group));
}

void SessionServiceBrowserHelper::UpdateSplitTabSessionData(
    tabs::TabInterface* tab,
    std::optional<split_tabs::SplitTabId> split_id) {
  // TODO(crbug.com/587922488): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!IsRelevantToAppSessionService(browser_type_));
  SessionService* const session_service =
      SessionServiceFactory::GetForProfile(&*profile_);
  if (!session_service) {
    return;
  }

  session_service->SetSplitTab(
      session_id_, sessions::SessionTabHelper::IdForTab(tab->GetContents()),
      std::move(split_id));
}

void SessionServiceBrowserHelper::UpdateSplitTabSessionVisualData(
    const split_tabs::SplitTabId& split_id) {
  SessionService* const session_service =
      SessionServiceFactory::GetForProfile(&*profile_);
  if (!session_service) {
    return;
  }

  const split_tabs::SplitTabVisualData* visual_data =
      tab_strip_model_->GetSplitData(split_id)->visual_data();
  session_service->SetSplitTabData(session_id_, split_id, visual_data);
}

SessionServiceBase* SessionServiceBrowserHelper::GetSessionService() {
  if (IsRelevantToAppSessionService(browser_type_)) {
    return AppSessionServiceFactory::GetForProfile(&*profile_);
  }
  return SessionServiceFactory::GetForProfile(&*profile_);
}

SessionServiceBase* SessionServiceBrowserHelper::GetSessionServiceIfExisting() {
  if (IsRelevantToAppSessionService(browser_type_)) {
    return AppSessionServiceFactory::GetForProfileIfExisting(&*profile_);
  }
  return SessionServiceFactory::GetForProfileIfExisting(&*profile_);
}
