// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_SEARCH_CUJ_CONTROLLER_H_
#define CHROME_BROWSER_UI_TABS_SEARCH_CUJ_CONTROLLER_H_

#include <cstdint>

#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class GURL;

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

// Lazy per-tab controller for an active Search Critical User Journey initiated
// from the Omnibox or NTP searchbox to a classic default-search-provider search
// results page (excluding AI Mode). Self-removes from `WebContents` user data
// on completion, navigation away, or failure.
class SearchCujController
    : public content::WebContentsUserData<SearchCujController>,
      public content::WebContentsObserver {
 public:
  enum class EntryPoint {
    kOmnibox,
    kNtpSearchbox,
  };

  SearchCujController(const SearchCujController&) = delete;
  SearchCujController& operator=(const SearchCujController&) = delete;
  ~SearchCujController() override;

  // Returns whether `disposition` opens the search in a foreground tab or
  // window eligible for Search journey tracking.
  static bool IsForegroundDisposition(
      ui::mojom::WindowOpenDisposition disposition);

  // Starts tracking a classic default-search-provider search for
  // `navigation_handle`, replacing any in-flight search tracker on the same
  // `WebContents`. No-op if `navigation_handle` is null, non-primary,
  // same-document, not a classic default-search-provider SRP, or not hosted in
  // an eligible normal browser window.
  static void MaybeStartSearch(EntryPoint entry_point,
                               content::NavigationHandle* navigation_handle);

 private:
  friend content::WebContentsUserData<SearchCujController>;

  // `web_contents` must be non-null and outlive this controller.
  SearchCujController(content::WebContents* web_contents,
                      int64_t tracked_navigation_id);

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void DidFailLoad(content::RenderFrameHost* render_frame_host,
                   const GURL& validated_url,
                   int error_code) override;

  void OnSearchResultsLoaded();
  void CompleteSearch();

  const int64_t tracked_navigation_id_;
  bool committed_ = false;
  base::OneShotTimer post_load_timer_;
  base::WeakPtrFactory<SearchCujController> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

#endif  // CHROME_BROWSER_UI_TABS_SEARCH_CUJ_CONTROLLER_H_
