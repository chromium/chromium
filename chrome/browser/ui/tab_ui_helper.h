// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TAB_UI_HELPER_H_
#define CHROME_BROWSER_UI_TAB_UI_HELPER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/tabs/contents_observing_tab_feature.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/models/image_model.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserUiController;

namespace base {
class CancelableTaskTracker;
}  // namespace base

namespace content {
class NavigationEntry;
class NavigationHandle;
class Page;
}  // namespace content

namespace favicon_base {
struct FaviconImageResult;
}  // namespace favicon_base

namespace tabs {
class TabInterface;
}  // namespace tabs

// TabUIHelper is used by UI code to obtain the title and favicon for a
// WebContents. The values returned by TabUIHelper differ from the WebContents
// when the WebContents hasn't loaded.
class TabUIHelper : public tabs::ContentsObservingTabFeature {
 public:
  DECLARE_USER_DATA(TabUIHelper);

  explicit TabUIHelper(tabs::TabInterface& tab);
  ~TabUIHelper() override;

  static TabUIHelper* From(tabs::TabInterface* tab);
  static const TabUIHelper* From(const tabs::TabInterface* tab);

  base::CallbackListSubscription AddTabUIChangeCallback(
      base::RepeatingClosure callback);

  // Get the title of the tab. When the associated WebContents' title is empty,
  // a customized title is used.
  std::u16string GetTitle() const;

  bool ShouldRenderLoadingTitle();

  bool ShouldThemifyFavicon();

  bool ShouldDisplayFavicon();
  bool IsMonochromeFavicon();

  // Get the favicon of the tab. It will return a favicon from history service
  // if it needs to, otherwise, it will return the favicon of the WebContents.
  ui::ImageModel GetFavicon();

  // Return true if the throbber should be hidden during a page load.
  bool ShouldHideThrobber() const;

  void SetWasActiveAtLeastOnce();

  // Returns true if the tab is crashed and false otherwise.
  bool IsCrashed();

  struct DomainData {
    std::u16string domain;
    bool is_domain_url = false;
  };

  // Formats `url` for compact domain display in tab hover cards and split-view
  // mini toolbars. Returns an empty domain when `should_display_url` is false
  // or `url` is an NTP URL. `is_domain_url` is true when `domain` is a
  // formatted URL rather than a localized label or `about:blank`.
  static DomainData FormatDomain(const GURL& url, bool should_display_url);

  bool ShouldDisplayURL();

  GURL GetVisibleURL();

  GURL GetLastCommittedURL();

  // Overrides the tab's title and queries the favicon service for `url`'s
  // favicon while a navigation is pending for a background tab. Notifies UI
  // change callbacks immediately and again if a favicon is fetched.
  void SetPendingNavigationState(const GURL& url, const std::u16string& title);

  // Clears any pending navigation state and notifies UI change callbacks.
  void ClearPendingNavigationState();

  // tabs::ContentsObservingTabFeature override:
  void TitleWasSet(content::NavigationEntry* entry) override;
  void DidStopLoading() override;
  void OnVisibilityChanged(content::Visibility visiblity) override;
  void WasDiscarded() override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void PrimaryPageChanged(content::Page& page) override;

  void SetCreatedBySessionRestore(bool created_by_session_restore);
  bool is_created_by_session_restore_for_testing() {
    return created_by_session_restore_;
  }

  void SetNeedsAttention(bool needs_attention);
  bool needs_attention() const { return needs_attention_; }

  bool IsDiscarded();

  // Returns true if the tab is eligible to show the discard UI.
  bool ShouldShowDiscardStatus();

  // Returns the amount of bytes saved from discarding the tab.
  std::optional<base::ByteSize> GetDiscardedMemorySavings();

  void NotifyTabUIChanged(base::PassKey<BrowserUiController> pass_key);

  bool was_active_at_least_once_for_testing() const {
    return was_active_at_least_once_;
  }

  tabs::TabNetworkState GetTabNetworkState();

 private:
  struct PendingNavigationState {
    explicit PendingNavigationState(std::u16string title);
    PendingNavigationState(const PendingNavigationState&) = delete;
    PendingNavigationState& operator=(const PendingNavigationState&) = delete;
    ~PendingNavigationState();

    std::u16string title;
    ui::ImageModel favicon;
    std::unique_ptr<base::CancelableTaskTracker> favicon_tracker;
  };

  ui::ImageModel GetDefaultFavicon();

  void OnGetPendingNavigationFaviconImageResult(
      const favicon_base::FaviconImageResult& result);

  void OnTabPinnedStatusChange(tabs::TabInterface* tab_interface,
                               bool new_pinned_state);

  bool was_active_at_least_once_ = false;
  bool created_by_session_restore_ = false;
  bool needs_attention_ = false;
  base::CallbackListSubscription tab_did_activate_subscription_;
  base::CallbackListSubscription pin_tab_subscription_;

  std::optional<PendingNavigationState> pending_navigation_state_;

  // Cached tab-background-aware default globe favicon, returned for tabs with
  // no page-provided favicon. Created once (bound to this tab) so repeated
  // GetFavicon() calls return an equal model -- TabData compares favicons by
  // value -- while the bound generator still re-resolves the light/dark variant
  // at raster time. crbug.com/544891511
  ui::ImageModel default_favicon_model_;

  base::RepeatingClosureList tab_ui_change_callbacks_;

  ui::ScopedUnownedUserData<TabUIHelper> scoped_unowned_user_data_;
};

#endif  // CHROME_BROWSER_UI_TAB_UI_HELPER_H_
