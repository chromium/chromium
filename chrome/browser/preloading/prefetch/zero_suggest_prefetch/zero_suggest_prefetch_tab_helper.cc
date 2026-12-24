// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prefetch/zero_suggest_prefetch/zero_suggest_prefetch_tab_helper.h"

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/search/omnibox_utils.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/base_search_provider.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/webui/buildflags.h"

#if BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/ui/webui/new_tab_page/action_chips/ntp_prefetch_action_chips_coordinator.h"
#endif

ZeroSuggestPrefetchTabHelper::ZeroSuggestPrefetchTabHelper(
    tabs::TabInterface& tab)
    : content::WebContentsObserver(tab.GetContents()),
      tab_(tab),
      will_discard_contents_subscription_(
          tab.RegisterWillDiscardContents(base::BindRepeating(
              &ZeroSuggestPrefetchTabHelper::WillDiscardContents,
              base::Unretained(this)))) {}

ZeroSuggestPrefetchTabHelper::~ZeroSuggestPrefetchTabHelper() = default;

void ZeroSuggestPrefetchTabHelper::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  Observe(new_contents);
  active_tab_changed_subscription_ = {};
  tab_inserted_subscription_ = {};
  tab_will_detach_subscription_ = {};
}

void ZeroSuggestPrefetchTabHelper::DidFinishLoad(
    content::RenderFrameHost* render_frame_host,
    const GURL& validated_url) {
  if (!render_frame_host->IsInPrimaryMainFrame()) {
    return;
  }

  // Make sure to observe active tab changes, if not already, in order to get
  // notified when a New Tab Page is switched to.
  // Note that this is done here, i.e., after the New Tab Page is navigated to,
  // as opposed to the tab helper constructor which would have allowed us to get
  // notified when a new tab is opened in the foreground in the same
  // active-tab-change callback. We are however not interested to start
  // prefetching that early since the AutocompleteController machinery gets
  // started and stopped multiple times since a new tab is opened and until the
  // New Tab Page is navigated to; invalidating prefetch requests prematurely.
  SubscribeToActiveTabChanges();

  StartPrefetch(/*is_tab_activation=*/false);
}

void ZeroSuggestPrefetchTabHelper::SubscribeToActiveTabChanges() {
  if (!tab_inserted_subscription_) {
    tab_inserted_subscription_ = tab_->RegisterDidInsert(base::BindRepeating(
        &ZeroSuggestPrefetchTabHelper::OnTabInserted, base::Unretained(this)));
    tab_will_detach_subscription_ = tab_->RegisterWillDetach(
        base::BindRepeating(&ZeroSuggestPrefetchTabHelper::OnTabWillDetach,
                            base::Unretained(this)));
  }
  if (!active_tab_changed_subscription_) {
    active_tab_changed_subscription_ =
        tab_->GetBrowserWindowInterface()->RegisterActiveTabDidChange(
            base::BindRepeating(
                &ZeroSuggestPrefetchTabHelper::OnActiveTabChanged,
                base::Unretained(this)));
  }
}

void ZeroSuggestPrefetchTabHelper::OnTabInserted(tabs::TabInterface* tab) {
  active_tab_changed_subscription_ =
      tab->GetBrowserWindowInterface()->RegisterActiveTabDidChange(
          base::BindRepeating(&ZeroSuggestPrefetchTabHelper::OnActiveTabChanged,
                              base::Unretained(this)));
}

void ZeroSuggestPrefetchTabHelper::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  active_tab_changed_subscription_ = {};
}

void ZeroSuggestPrefetchTabHelper::OnActiveTabChanged(
    BrowserWindowInterface* browser) {
  if (browser->GetActiveTabInterface() != &*tab_) {
    return;
  }

  // We get here when a New Tab Page is brought to foreground (aka switched to).
  StartPrefetch(/*is_tab_activation=*/true);
}

void ZeroSuggestPrefetchTabHelper::StartPrefetch(bool is_tab_activation) {
  auto* omnibox_controller = search::GetOmniboxController(web_contents());
  if (!omnibox_controller) {
    return;
  }

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  if (base::FeatureList::IsEnabled(omnibox::kZeroSuggestPrefetchActionChips) &&
      tab_->IsActivated() &&
      omnibox_controller->client()->GetPageClassification(
          /*is_prefetch=*/true) ==
          metrics::OmniboxEventProto::NTP_ZPS_PREFETCH) {
    auto* coordinator = action_chips::NtpPrefetchActionChipsCoordinator::
        GetOrCreateForWebContents(web_contents());
    if (is_tab_activation) {
      coordinator->OnTabActivated();
    } else {
      coordinator->OnDidFinishLoad();
    }
    return;
  }
#endif

  omnibox_controller->StartZeroSuggestPrefetch();
}
