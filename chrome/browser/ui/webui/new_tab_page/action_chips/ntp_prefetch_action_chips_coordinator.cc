// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/ntp_prefetch_action_chips_coordinator.h"

#include <optional>
#include <utility>

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/omnibox/omnibox_controller.h"  // nogncheck
#include "chrome/browser/ui/search/omnibox_utils.h"        // nogncheck
#endif

namespace action_chips {

NtpPrefetchActionChipsCoordinator::NtpPrefetchActionChipsCoordinator(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<NtpPrefetchActionChipsCoordinator>(
          *web_contents) {}

NtpPrefetchActionChipsCoordinator::~NtpPrefetchActionChipsCoordinator() =
    default;

void NtpPrefetchActionChipsCoordinator::OnDidFinishLoad() {
  // If an early prefetch already ran for this NTP load, skip the redundant
  // load-end prefetch.
  if (state_ != State::kIdle) {
    return;
  }
  StartCombinedOrPlainPrefetch();
}

void NtpPrefetchActionChipsCoordinator::OnTabActivated() {
  StartCombinedOrPlainPrefetch();
}

bool NtpPrefetchActionChipsCoordinator::RequestActionChips(
    ChipsReadyCallback callback) {
  if (!CanUseCombinedPrefetch()) {
    return false;
  }

  const GURL current_recent_tab_url = GetCurrentRecentTabUrl();

  switch (state_) {
    case State::kReady:
      if (!chips_results_.has_value() ||
          recent_tab_url_ != current_recent_tab_url) {
        return false;
      }
      if (callback) {
        std::move(callback).Run(chips_results_);
      }
      return true;

    case State::kInFlight:
      if (recent_tab_url_ != current_recent_tab_url) {
        pending_callback_.Reset();
        return false;
      }
      pending_callback_ = std::move(callback);
      return true;

    case State::kIdle:
      if (!omnibox::kZeroSuggestPrefetchActionChipsEarlyPrefetch.Get()) {
        return false;
      }
      state_ = State::kInFlight;
      recent_tab_url_ = current_recent_tab_url;
      if (!StartPrefetch()) {
        // Nothing was dispatched; return to kIdle so a later DidFinishLoad()
        // can still run once the controller is available.
        state_ = State::kIdle;
        recent_tab_url_ = GURL();
        return false;
      }
      // StartPrefetch() may synchronously complete or fail/skip.
      if (state_ == State::kReady && chips_results_.has_value()) {
        if (callback) {
          std::move(callback).Run(chips_results_);
        }
        return true;
      }
      if (state_ != State::kInFlight) {
        return false;
      }
      pending_callback_ = std::move(callback);
      return true;

    case State::kNoChips:
      return false;
  }
}

void NtpPrefetchActionChipsCoordinator::OnChipsResultsReceived(
    SearchSuggestionParser::SuggestResults chips_results) {
  if (state_ != State::kInFlight) {
    return;
  }
  state_ = State::kReady;
  chips_results_ = std::move(chips_results);
  if (pending_callback_ && recent_tab_url_ != GetCurrentRecentTabUrl()) {
    NotifyPendingCallback(nullptr);
    return;
  }
  NotifyPendingCallback(&*chips_results_);
}

void NtpPrefetchActionChipsCoordinator::OnPrefetchSkippedOrFailed() {
  if (state_ != State::kInFlight) {
    return;
  }
  state_ = State::kNoChips;
  recent_tab_url_ = GURL();
  chips_results_.reset();
  NotifyPendingCallback(nullptr);
}

void NtpPrefetchActionChipsCoordinator::PrimaryPageChanged(
    content::Page& page) {
  state_ = State::kIdle;
  recent_tab_url_ = GURL();
  chips_results_.reset();
  NotifyPendingCallback(nullptr);
}

void NtpPrefetchActionChipsCoordinator::WebContentsDestroyed() {
  pending_callback_.Reset();
}

const AutocompleteProviderClient*
NtpPrefetchActionChipsCoordinator::GetAutocompleteProviderClient() const {
#if !BUILDFLAG(IS_ANDROID)
  const OmniboxController* omnibox_controller =
      search::GetOmniboxController(web_contents());
  if (!omnibox_controller || !omnibox_controller->autocomplete_controller()) {
    return nullptr;
  }
  return omnibox_controller->autocomplete_controller()
      ->autocomplete_provider_client();
#else
  return nullptr;
#endif
}

bool NtpPrefetchActionChipsCoordinator::CanUseCombinedPrefetch() const {
  if (!web_contents()) {
    return false;
  }
  const auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (!tab || !tab->IsActivated()) {
    return false;
  }
#if !BUILDFLAG(IS_ANDROID)
  const OmniboxController* omnibox_controller =
      search::GetOmniboxController(web_contents());
  if (!omnibox_controller ||
      omnibox_controller->client()->GetPageClassification(
          /*is_prefetch=*/true) !=
          metrics::OmniboxEventProto::NTP_ZPS_PREFETCH) {
    return false;
  }
#endif
  auto* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  return CanZeroSuggestPrefetchCarryActionChips(
      profile, GetAutocompleteProviderClient());
}

GURL NtpPrefetchActionChipsCoordinator::GetCurrentRecentTabUrl() const {
  auto* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  tabs::TabInterface* recent_tab = GetConsentedRecentTab(
      profile, GetAutocompleteProviderClient(), web_contents());
  return recent_tab ? recent_tab->GetContents()->GetLastCommittedURL() : GURL();
}

void NtpPrefetchActionChipsCoordinator::StartCombinedOrPlainPrefetch() {
  chips_results_.reset();
  auto old_callback = std::move(pending_callback_);

  if (CanUseCombinedPrefetch()) {
    state_ = State::kInFlight;
    recent_tab_url_ = GetCurrentRecentTabUrl();
  } else {
    state_ = State::kNoChips;
    recent_tab_url_ = GURL();
  }
  if (!StartPrefetch()) {
    // Nothing was dispatched; return to kIdle so a later DidFinishLoad() can
    // still run once the controller is available.
    state_ = State::kIdle;
    recent_tab_url_ = GURL();
  }

  if (old_callback) {
    std::move(old_callback).Run(std::nullopt);
  }
}

bool NtpPrefetchActionChipsCoordinator::StartPrefetch() {
#if !BUILDFLAG(IS_ANDROID)
  if (OmniboxController* omnibox_controller =
          search::GetOmniboxController(web_contents())) {
    omnibox_controller->StartZeroSuggestPrefetch();
    return true;
  }
#endif
  return false;
}

void NtpPrefetchActionChipsCoordinator::NotifyPendingCallback(
    const SearchSuggestionParser::SuggestResults* chips_results) {
  if (!pending_callback_) {
    return;
  }
  auto callback = std::move(pending_callback_);
  std::move(callback).Run(chips_results ? std::make_optional(*chips_results)
                                        : std::nullopt);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(NtpPrefetchActionChipsCoordinator);

}  // namespace action_chips
