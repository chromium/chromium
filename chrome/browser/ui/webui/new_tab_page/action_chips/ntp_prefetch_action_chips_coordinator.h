// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_NTP_PREFETCH_ACTION_CHIPS_COORDINATOR_H_
#define CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_NTP_PREFETCH_ACTION_CHIPS_COORDINATOR_H_

#include <optional>

#include "base/functional/callback.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/gurl.h"

class AutocompleteProviderClient;

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace action_chips {

// Coordinates the combined NTP zero-prefix suggest prefetch and action chips
// request for a single Desktop WebContents. Whichever of load-end or the action
// chips UI fires first starts the combined prefetch via OmniboxController; the
// other joins it (or skips a duplicate load-end prefetch).
class NtpPrefetchActionChipsCoordinator
    : public content::WebContentsObserver,
      public content::WebContentsUserData<NtpPrefetchActionChipsCoordinator> {
 public:
  enum class State {
    // No prefetch has run yet for this NTP load (initial state and after
    // PrimaryPageChanged). Both OnDidFinishLoad() and an early
    // RequestActionChips() can start the combined prefetch from here.
    kIdle,
    // A combined ZPS + action chips prefetch is currently in flight.
    kInFlight,
    // A combined prefetch completed and holds this NTP cycle's parsed action
    // chips results. Stays here (avoiding extra network requests if the UI
    // re-requests chips on the same NTP) until OnTabActivated() starts a fresh
    // cycle or PrimaryPageChanged() resets to kIdle.
    kReady,
    // The combined prefetch could not run, was skipped, or failed; callers
    // should fall back to a direct chrome-ntp-action request. Stays here rather
    // than returning to kIdle so a late OnDidFinishLoad() does not fire a
    // duplicate prefetch; reset by OnTabActivated() or PrimaryPageChanged().
    kNoChips,
  };

  using ChipsReadyCallback = base::OnceCallback<void(
      std::optional<SearchSuggestionParser::SuggestResults> chips_results)>;

  NtpPrefetchActionChipsCoordinator(const NtpPrefetchActionChipsCoordinator&) =
      delete;
  NtpPrefetchActionChipsCoordinator& operator=(
      const NtpPrefetchActionChipsCoordinator&) = delete;
  ~NtpPrefetchActionChipsCoordinator() override;

  // Handles active NTP load-end from ZeroSuggestPrefetchTabHelper. Skips if an
  // early prefetch already ran for this NTP load (`state_ != kIdle`).
  void OnDidFinishLoad();

  // Handles NTP tab reactivation from ZeroSuggestPrefetchTabHelper. Always
  // starts a fresh prefetch cycle.
  void OnTabActivated();

  // Requests action chips for the current NTP load. Returns true if the
  // coordinator will supply the result via `callback` (called synchronously if
  // already kReady, or asynchronously when kInFlight finishes with either the
  // results or std::nullopt on failure). Returns false if no matching combined
  // prefetch is coming (including when the current consented recent-tab URL
  // does not match the prefetched one) and the caller should fall back
  // immediately.
  //
  // Only a single pending callback is held at a time: a newer
  // RequestActionChips() call while kInFlight, or WebContentsDestroyed(), drops
  // any previous pending callback without invoking it.
  bool RequestActionChips(ChipsReadyCallback callback);

  // Records parsed action chips results delivered by ZeroSuggestProvider and
  // notifies any pending waiter.
  void OnChipsResultsReceived(
      SearchSuggestionParser::SuggestResults chips_results);

  // Records that the in-flight NTP prefetch was skipped or failed and notifies
  // any pending waiter with std::nullopt.
  void OnPrefetchSkippedOrFailed();

  State state() const { return state_; }
  const GURL& recent_tab_url() const { return recent_tab_url_; }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void WebContentsDestroyed() override;

 protected:
  explicit NtpPrefetchActionChipsCoordinator(
      content::WebContents* web_contents);

  // Overridden in tests to decouple state-machine behavior from Browser/Omnibox
  // wiring. StartPrefetch() returns true if a prefetch request was dispatched.
  virtual bool CanUseCombinedPrefetch() const;
  virtual GURL GetCurrentRecentTabUrl() const;
  virtual bool StartPrefetch();

 private:
  friend class content::WebContentsUserData<NtpPrefetchActionChipsCoordinator>;

  const AutocompleteProviderClient* GetAutocompleteProviderClient() const;

  // Starts a combined prefetch when eligible, or falls back to a plain ZPS
  // prefetch, waking any prior pending waiter with std::nullopt.
  void StartCombinedOrPlainPrefetch();

  // Invokes and clears `pending_callback_` if one is waiting, passing a copy of
  // `*chips_results` when non-null or std::nullopt when null.
  void NotifyPendingCallback(
      const SearchSuggestionParser::SuggestResults* chips_results);

  State state_ = State::kIdle;
  GURL recent_tab_url_;
  std::optional<SearchSuggestionParser::SuggestResults> chips_results_;
  ChipsReadyCallback pending_callback_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace action_chips

#endif  // CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_NTP_PREFETCH_ACTION_CHIPS_COORDINATOR_H_
