// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PRELOADING_PREFETCH_ZERO_SUGGEST_PREFETCH_ZERO_SUGGEST_PREFETCH_TAB_HELPER_H_
#define CHROME_BROWSER_PRELOADING_PREFETCH_ZERO_SUGGEST_PREFETCH_ZERO_SUGGEST_PREFETCH_TAB_HELPER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"

class BrowserWindowInterface;

// Prefetches zero-prefix suggestions on opening or switching to a New Tab Page.
// It is owned by the tab's TabFeatures.
class ZeroSuggestPrefetchTabHelper : public content::WebContentsObserver {
 public:
  explicit ZeroSuggestPrefetchTabHelper(tabs::TabInterface& tab);
  ~ZeroSuggestPrefetchTabHelper() override;

  ZeroSuggestPrefetchTabHelper(const ZeroSuggestPrefetchTabHelper&) = delete;
  ZeroSuggestPrefetchTabHelper& operator=(const ZeroSuggestPrefetchTabHelper&) =
      delete;

  // content::WebContentsObserver:
  void DidFinishLoad(content::RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override;

 private:
  void WillDiscardContents(tabs::TabInterface* tab,
                           content::WebContents* old_contents,
                           content::WebContents* new_contents);
  void SubscribeToActiveTabChanges();
  void OnTabInserted(tabs::TabInterface* tab);
  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);
  void OnActiveTabChanged(BrowserWindowInterface* browser);

  // Starts an autocomplete prefetch request so that zero-prefix providers can
  // optionally start a prefetch request to warm up the their underlying
  // service(s) and/or optionally cache their otherwise async response.
  void StartPrefetch(bool is_tab_activation);

  const raw_ref<tabs::TabInterface> tab_;
  base::CallbackListSubscription will_discard_contents_subscription_;
  base::CallbackListSubscription active_tab_changed_subscription_;
  base::CallbackListSubscription tab_inserted_subscription_;
  base::CallbackListSubscription tab_will_detach_subscription_;
};

#endif  // CHROME_BROWSER_PRELOADING_PREFETCH_ZERO_SUGGEST_PREFETCH_ZERO_SUGGEST_PREFETCH_TAB_HELPER_H_
