// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_web_contents_listener.h"

#include <optional>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_tab_state.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_utils.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/utils.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

namespace tab_groups {
namespace {

// Returns whether this navigation is user triggered main frame navigation.
bool IsUserTriggeredMainFrameNavigation(
    content::NavigationHandle* navigation_handle) {
  // If this is not a primary frame, it shouldn't impact the state of the
  // tab.
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return false;
  }

  // For renderer initiated navigation, we shouldn't change the existing
  // tab state.
  if (navigation_handle->IsRendererInitiated()) {
    return false;
  }

  // For forward/backward or reload navigations, don't clear tab state if they
  // are be triggered by scripts.
  if (!navigation_handle->HasUserGesture()) {
    if (navigation_handle->GetPageTransition() &
        ui::PAGE_TRANSITION_FORWARD_BACK) {
      return false;
    }

    if (ui::PageTransitionCoreTypeIs(navigation_handle->GetPageTransition(),
                                     ui::PAGE_TRANSITION_RELOAD)) {
      return false;
    }
  }

  return true;
}

bool WasNavigationInitiatedFromSync(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle) {
    return false;
  }
  ChromeNavigationUIData* ui_data = static_cast<ChromeNavigationUIData*>(
      navigation_handle->GetNavigationUIData());
  return ui_data && ui_data->navigation_initiated_from_sync();
}

}  // namespace

DEFINE_USER_DATA(SavedTabGroupWebContentsListener);

void SavedTabGroupWebContentsListener::OnTabDiscarded(
    tabs::TabInterface* tab_interface,
    content::WebContents* old_content,
    content::WebContents* new_content) {
  Observe(new_content);
}

SavedTabGroupWebContentsListener::SavedTabGroupWebContentsListener(
    TabGroupSyncService* service,
    tabs::TabInterface* local_tab)
    : service_(service),
      local_tab_(local_tab),
      scoped_unowned_user_data_(local_tab->GetUnownedUserDataHost(), *this) {
  tab_discard_subscription_ = local_tab->RegisterWillDiscardContents(
      base::BindRepeating(&SavedTabGroupWebContentsListener::OnTabDiscarded,
                          base::Unretained(this)));
  Observe(local_tab->GetContents());
}

SavedTabGroupWebContentsListener::~SavedTabGroupWebContentsListener() {
  TabGroupSyncTabState::Reset(contents());
}

// static
SavedTabGroupWebContentsListener* SavedTabGroupWebContentsListener::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

void SavedTabGroupWebContentsListener::NavigateToUrl(
    base::PassKey<LocalTabGroupListener>,
    const GURL& url) {
  NavigateToUrlInternal(url);
}

void SavedTabGroupWebContentsListener::NavigateToUrlForTest(const GURL& url) {
  NavigateToUrlInternal(url);
}

void SavedTabGroupWebContentsListener::NavigateToUrlInternal(const GURL& url) {
  if (!url.is_valid()) {
    return;
  }

  std::optional<SavedTabGroup> group = saved_group();
  if (!group) {
    return;
  }
  SavedTabGroupTab* saved_tab = group->GetTab(local_tab_id());
  if (!saved_tab) {
    return;
  }

  // If the URL is inside current tab URL's redirect chain, there is no need to
  // navigate as the navigation will end up with the current tab URL.
  if (saved_tab->IsURLInRedirectChain(url)) {
    return;
  }

  // Dont navigate to the new URL if its not valid for local tabs.
  if (!IsURLValidForLocalTab(url)) {
    return;
  }

  PerformNavigation(url);
}

void SavedTabGroupWebContentsListener::PerformNavigation(const GURL& url) {
  // Start loading the URL. Mark the navigation as sync initiated to avoid ping
  // pong issues.
  content::NavigationController::LoadURLParams params(url);
  auto navigation_ui_data = std::make_unique<ChromeNavigationUIData>(
      /*navigation_initiator=*/std::nullopt);
  navigation_ui_data->set_navigation_initiated_from_sync(true);
  params.navigation_ui_data = std::move(navigation_ui_data);

  contents()->GetController().LoadURLWithParams(params).get();
}

LocalTabID SavedTabGroupWebContentsListener::local_tab_id() const {
  return local_tab_->GetHandle().raw_value();
}

content::WebContents* SavedTabGroupWebContentsListener::contents() const {
  return local_tab_->GetContents();
}

void SavedTabGroupWebContentsListener::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // Skip navigations that are not in tab groups.
  if (!local_tab_->GetGroup()) {
    return;
  }

  std::optional<SavedTabGroup> group = saved_group();
  if (!group) {
    // This could be a tab in a group where auto-save isn't enabled.
    return;
  }

  TabGroupSyncUtils::RecordSavedTabGroupNavigationUkmMetrics(
      local_tab_id(), SavedTabGroupType::SYNCED, navigation_handle, service_);

  // If the navigation was the result of a sync update we don't want to update
  // the SavedTabGroupModel.
  if (WasNavigationInitiatedFromSync(navigation_handle)) {
    // Update the redirect chain if the navigation is from sync, so that the
    // sync update of the same URL later will be ignored.
    UpdateTabRedirectChain(navigation_handle);
    // Create a tab state to indicate that the tab is restricted.
    TabGroupSyncTabState::Create(contents());
    return;
  }

  const bool is_user_triggered =
      IsUserTriggeredMainFrameNavigation(navigation_handle);
  if (is_user_triggered) {
    // Once the tab state is remove, restrictions will be removed from it.
    TabGroupSyncTabState::Reset(contents());
  }

  if (!TabGroupSyncUtils::IsSaveableNavigation(
          /*is_extension_navigation_allowed=*/true, navigation_handle)) {
    if (base::FeatureList::IsEnabled(kSkipSavingRestoreAndReloadNavigations) &&
        navigation_handle->IsInPrimaryMainFrame() &&
        navigation_handle->GetRestoreType() !=
            content::RestoreType::kNotRestored &&
        !(navigation_handle->GetPageTransition() &
          ui::PAGE_TRANSITION_FORWARD_BACK) &&
        navigation_handle->HasCommitted() &&
        !navigation_handle->IsErrorPage() &&
        !navigation_handle->IsSameDocument()) {
      UpdateTabRedirectChain(navigation_handle);
    }
    return;
  }

  // Only update the redirect chain for navigations that are sent to sync (and
  // committed non-back/forward restores above) so that the redirect chain
  // matches the entry stored in sync db. This prevents renderer-initiated
  // navigations from causing sync updates to reload the page.
  UpdateTabRedirectChain(navigation_handle);

  SavedTabGroupTab* tab = group->GetTab(local_tab_id());
  if (!tab) {
    return;
  }

  service_->NavigateTab(group->local_group_id().value(), local_tab_id(),
                        contents()->GetURL(), contents()->GetTitle());
}

void SavedTabGroupWebContentsListener::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  TabGroupSyncTabState::Reset(contents());
}

void SavedTabGroupWebContentsListener::UpdateTabRedirectChain(
    content::NavigationHandle* navigation_handle) {
  if (!ui::PageTransitionIsMainFrame(navigation_handle->GetPageTransition())) {
    return;
  }

  std::optional<SavedTabGroup> group = saved_group();
  if (!group) {
    return;
  }

  SavedTabGroupTabBuilder tab_builder;
  tab_builder.SetRedirectURLChain(navigation_handle->GetRedirectChain());
  service_->UpdateTabProperties(group->local_group_id().value(), local_tab_id(),
                                tab_builder);
}

std::optional<SavedTabGroup> SavedTabGroupWebContentsListener::saved_group() {
  std::optional<tab_groups::TabGroupId> local_group_id = local_tab_->GetGroup();
  return local_group_id ? service_->GetGroup(*local_group_id) : std::nullopt;
}

}  // namespace tab_groups
