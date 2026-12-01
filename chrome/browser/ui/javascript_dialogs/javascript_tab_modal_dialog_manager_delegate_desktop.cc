// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/javascript_dialogs/javascript_tab_modal_dialog_manager_delegate_desktop.h"

#include <algorithm>
#include <utility>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tab_modal_confirm_dialog.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/javascript_dialogs/app_modal_dialog_manager.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/javascript_dialogs/tab_modal_dialog_view.h"
#include "components/navigation_metrics/navigation_metrics.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "ui/gfx/text_elider.h"

JavaScriptTabModalDialogManagerDelegateDesktop::
    JavaScriptTabModalDialogManagerDelegateDesktop(
        content::WebContents* web_contents)
    : web_contents_(web_contents) {}

JavaScriptTabModalDialogManagerDelegateDesktop::
    ~JavaScriptTabModalDialogManagerDelegateDesktop() = default;

void JavaScriptTabModalDialogManagerDelegateDesktop::WillRunDialog() {
  browser_collection_observer_.Observe(ProfileBrowserCollection::GetForProfile(
      Profile::FromBrowserContext(web_contents_->GetBrowserContext())));
}

void JavaScriptTabModalDialogManagerDelegateDesktop::DidCloseDialog() {
  browser_collection_observer_.Reset();
}

void JavaScriptTabModalDialogManagerDelegateDesktop::SetTabNeedsAttention(
    bool attention) {
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents_);
  if (!tab) {
    // WebContents may be detached during tab close. See crbug.com/40727952.
    tab_will_discard_contents_subscription_ = {};
    tab_will_detach_subscription_ = {};
    return;
  }

  TabUIHelper::From(tab)->SetNeedsAttention(attention);
  if (attention) {
    tab_will_discard_contents_subscription_ = tab->RegisterWillDiscardContents(
        base::BindRepeating(&JavaScriptTabModalDialogManagerDelegateDesktop::
                                WillDiscardContents,
                            base::Unretained(this)));
    tab_will_detach_subscription_ = tab->RegisterWillDetach(base::BindRepeating(
        &JavaScriptTabModalDialogManagerDelegateDesktop::WillDetach,
        base::Unretained(this)));
  } else {
    tab_will_discard_contents_subscription_ = {};
    tab_will_detach_subscription_ = {};
  }
}

bool JavaScriptTabModalDialogManagerDelegateDesktop::IsWebContentsForemost() {
  BrowserWindowInterface* browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  if (!browser) {
    // It's rare, but there are crashes from where sites are trying to show
    // dialogs in the split second of time between when their Browser is gone
    // and they're gone. In that case, bail. https://crbug.com/40727952
    return false;
  }

  // A dialog can be shown on the inactive tab of a split so check if one of the
  // foreground tabs contains the web contents.
  std::vector<tabs::TabInterface*> tabs =
      browser->GetTabStripModel()->GetForegroundTabs();
  return std::any_of(tabs.begin(), tabs.end(),
                     [this](const tabs::TabInterface* tab) {
                       return tab->GetContents() == web_contents_;
                     });
}

bool JavaScriptTabModalDialogManagerDelegateDesktop::IsApp() {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents_);
  if (!tab) {
    // WebContents may be detached during tab close. See crbug.com/40727952.
    return false;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  return browser &&
         (browser->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
          browser->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP);
}

bool JavaScriptTabModalDialogManagerDelegateDesktop::CanShowModalUI() {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents_);
  return tab && tab->CanShowModalUI();
}

void JavaScriptTabModalDialogManagerDelegateDesktop::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  javascript_dialogs::TabModalDialogManager::FromWebContents(web_contents_)
      ->BrowserActiveStateChanged();
}

void JavaScriptTabModalDialogManagerDelegateDesktop::OnBrowserDeactivated(
    BrowserWindowInterface* browser) {
  javascript_dialogs::TabModalDialogManager::FromWebContents(web_contents_)
      ->BrowserActiveStateChanged();
}

void JavaScriptTabModalDialogManagerDelegateDesktop::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  SetTabNeedsAttention(false);
  javascript_dialogs::TabModalDialogManager::FromWebContents(web_contents_)
      ->CloseDialogWithReason(javascript_dialogs::TabModalDialogManager::
                                  DismissalCause::kTabSwitchedOut);
}

void JavaScriptTabModalDialogManagerDelegateDesktop::WillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  SetTabNeedsAttention(false);
  javascript_dialogs::TabModalDialogManager::FromWebContents(web_contents_)
      ->CloseDialogWithReason(javascript_dialogs::TabModalDialogManager::
                                  DismissalCause::kTabHelperDestroyed);
}
