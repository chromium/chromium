// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_receiving_ui_handler.h"

#include "base/i18n/message_formatter.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_activation_tracker.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/platform_util.h"
#endif

namespace send_tab_to_self {

namespace {

// Returns whether `bwi` is eligible to open received tabs or switch to tabs
// opened in the background.
bool CanShowOnBrowser(BrowserWindowInterface* bwi) {
  CHECK(bwi);
  if (bwi->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return false;
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (platform_util::IsBrowserLockedFullscreen(bwi)) {
    return false;
  }
#endif
  return true;
}

}  // namespace

SendTabToSelfReceivingUiHandler::SendTabToSelfReceivingUiHandler(
    Profile* profile)
    : profile_(profile) {
  SendTabToSelfModel* model = GetModel();
  model_observation_.Observe(model);
  if (model->IsReady()) {
    OnModelReady();
  }
}

// static
SendTabToSelfReceivingUiHandler*
SendTabToSelfReceivingUiHandler::FromReceivingUiHandlerInstance(
    send_tab_to_self::ReceivingUiHandler* ptr) {
  return static_cast<SendTabToSelfReceivingUiHandler*>(ptr);
}

void SendTabToSelfReceivingUiHandler::DisplayNewEntries(
    base::span<const send_tab_to_self::SendTabToSelfEntry* const> new_entries) {
  if (new_entries.empty()) {
    return;
  }

  BrowserWindowInterface* const browser = GetActiveBrowser();
  RecordAutoOpenedImmediately(browser != nullptr, new_entries.size());

  if (!browser) {
    // If no eligible browser is active, wait for one to be activated.
    StartObservingBrowserCollection();
    return;
  }

  // Open the first tab in the foreground and all the others in the background.
  OpenEntryInNewForegroundTab(browser, *new_entries[0],
                              ShareActivatedEntryPoint::kAutoOpened);
  RecordAutoOpenOutcome(AutoOpenOutcome::kTabOpenedInForeground);
  for (size_t ii = 1; ii < new_entries.size(); ++ii) {
    OpenEntryInNewBackgroundTab(browser, *new_entries[ii]);
    RecordAutoOpenOutcome(AutoOpenOutcome::kTabsOpenedImmediatelyInBackground);
  }

  // Show a toast.
  ToastParams params(ToastId::kSendTabToSelfTabOpened);
  params.body_string_override =
      base::i18n::MessageFormatter::FormatWithNumberedArgs(
          l10n_util::GetStringUTF16(IDS_SEND_TAB_RECEIVE_TOAST_FOREGROUND),
          static_cast<int>(new_entries.size()),
          base::UTF8ToUTF16(new_entries[0]->GetDeviceName()));
  ToastController::From(browser)->MaybeShowToast(std::move(params));
}

void SendTabToSelfReceivingUiHandler::DismissEntries(
    base::span<const std::string> guids) {}

void SendTabToSelfReceivingUiHandler::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  if (!CanShowOnBrowser(browser)) {
    // Skip if the browser is not eligible to display received tabs.
    return;
  }

  browser_collection_observer_.Reset();

  SendTabToSelfModel* model = GetModel();
  std::vector<const SendTabToSelfEntry*> unopened_entries =
      model->GetUnopenedEntriesTargetedToLocalDevice();
  if (unopened_entries.empty()) {
    return;
  }
  for (const SendTabToSelfEntry* entry : unopened_entries) {
    base::WeakPtr<content::WebContents> opened_contents =
        OpenEntryInNewBackgroundTab(browser, *entry);
    if (opened_contents) {
      latest_tabs_opened_in_background_.push_back(
          tabs::TabInterface::GetFromContents(opened_contents.get())
              ->GetWeakPtr());
    }
    RecordAutoOpenOutcome(
        AutoOpenOutcome::kTabsOpenedInBackgroundUponActivation);
  }
  // Show a toast (only if there are tabs that were successfully opened in
  // the background).
  if (!latest_tabs_opened_in_background_.empty()) {
    ToastParams params(ToastId::kSendTabToSelfTabsOpenedInBackground);
    // Only show the device name of the first tab. Note that the tabs might
    // have been sent from different devices, but it's not worth the extra
    // hassle to list them all.
    params.body_string_override =
        base::i18n::MessageFormatter::FormatWithNumberedArgs(
            l10n_util::GetStringUTF16(IDS_SEND_TAB_RECEIVE_TOAST_BACKGROUND),
            static_cast<int>(latest_tabs_opened_in_background_.size()),
            base::UTF8ToUTF16(unopened_entries[0]->GetDeviceName()));
    params.toast_close_callback = base::ScopedClosureRunner(
        base::BindOnce(&SendTabToSelfReceivingUiHandler::OnToastClosed,
                       weak_ptr_factory_.GetWeakPtr()));
    ToastController::From(browser)->MaybeShowToast(std::move(params));
  }
}

void SendTabToSelfReceivingUiHandler::OnModelReady() {
  SendTabToSelfModel* model = GetModel();
  if (!model->GetUnopenedEntriesTargetedToLocalDevice().empty()) {
    if (BrowserWindowInterface* const browser = GetActiveBrowser()) {
      OnBrowserActivated(browser);
    } else {
      StartObservingBrowserCollection();
    }
  }
}

void SendTabToSelfReceivingUiHandler::SwitchToLatestTabsOpenedInBackground(
    BrowserWindowInterface* browser) {
  CHECK(browser);
  if (!CanShowOnBrowser(browser)) {
    return;
  }

  for (const base::WeakPtr<tabs::TabInterface>& tab :
       latest_tabs_opened_in_background_) {
    if (!tab || tab->GetBrowserWindowInterface() != browser) {
      continue;
    }
    SendTabToSelfActivationTracker::SetEntryOpenedViaToast(tab->GetContents());
    browser->GetTabStripModel()->ActivateTab(tab.get());
    return;
  }
}

void SendTabToSelfReceivingUiHandler::OnToastClosed() {
  // Clear all the tabs that were opened in the background. It is possible for
  // another toast to be shown before this method is ever called for the first
  // toast, but that is very very rare, because this toast is shown for the
  // browser was not active when the tabs were received.
  latest_tabs_opened_in_background_.clear();
}

BrowserWindowInterface* SendTabToSelfReceivingUiHandler::GetActiveBrowser() {
  BrowserWindowInterface* const browser =
      ProfileBrowserCollection::GetForProfile(profile_)->GetLastActiveBrowser();
  return (browser && browser->IsActive() && CanShowOnBrowser(browser))
             ? browser
             : nullptr;
}

SendTabToSelfModel* SendTabToSelfReceivingUiHandler::GetModel() {
  return SendTabToSelfSyncServiceFactory::GetForProfile(profile_)
      ->GetSendTabToSelfModel();
}

void SendTabToSelfReceivingUiHandler::StartObservingBrowserCollection() {
  // Prevent adding the observer multiple times if this is called repeatedly
  // while the window is inactive (e.g. if the server sends multiple batches
  // of entries).
  if (!browser_collection_observer_.IsObserving()) {
    browser_collection_observer_.Observe(
        ProfileBrowserCollection::GetForProfile(profile_));
  }
}

SendTabToSelfReceivingUiHandler::~SendTabToSelfReceivingUiHandler() = default;

}  // namespace send_tab_to_self
