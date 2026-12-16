// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/hung_renderer/hung_renderer_tab_tracker.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/hung_renderer/hung_renderer_core.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/image/image.h"

class HungRendererTabTracker::AffectedTabObserver
    : public content::WebContentsObserver {
 public:
  // `tracker` must be non-null and outlive this observer.
  AffectedTabObserver(HungRendererTabTracker* tracker,
                      content::WebContents* web_contents,
                      bool is_primary)
      : content::WebContentsObserver(web_contents),
        tracker_(CHECK_DEREF(tracker)),
        is_primary_(is_primary) {}
  AffectedTabObserver(const AffectedTabObserver&) = delete;
  AffectedTabObserver& operator=(const AffectedTabObserver&) = delete;
  ~AffectedTabObserver() override = default;

  // content::WebContentsObserver:
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override {
    if (!new_host->IsInPrimaryMainFrame()) {
      return;
    }
    if (is_primary_ &&
        !new_host->GetRenderWidgetHost()->IsCurrentlyUnresponsive()) {
      tracker_->OnTabNoLongerHung();  // Destroys `this`.
      return;
    }
    tracker_->OnTabNavigatedWhileHung();  // Destroys `this`.
  }

  void WebContentsDestroyed() override {
    if (is_primary_) {
      tracker_->OnTabNoLongerHung();  // Destroys `this`.
      return;
    }
    tracker_->OnTabNavigatedWhileHung();  // Destroys `this`.
  }

 private:
  const raw_ref<HungRendererTabTracker> tracker_;
  const bool is_primary_;
};

HungRendererTabTracker::HungPages::HungPages() = default;
HungRendererTabTracker::HungPages::HungPages(HungPages&&) noexcept = default;
HungRendererTabTracker::HungPages& HungRendererTabTracker::HungPages::operator=(
    HungPages&&) = default;
HungRendererTabTracker::HungPages::~HungPages() = default;

HungRendererTabTracker::HungRendererTabTracker(
    base::RepeatingClosure on_no_longer_hung,
    base::RepeatingClosure on_navigation_while_hung)
    : on_no_longer_hung_(std::move(on_no_longer_hung)),
      on_navigation_while_hung_(std::move(on_navigation_while_hung)) {
  CHECK(on_no_longer_hung_);
  CHECK(on_navigation_while_hung_);
}

HungRendererTabTracker::~HungRendererTabTracker() = default;

HungRendererTabTracker::HungPages HungRendererTabTracker::CollectAndObserve(
    content::WebContents* primary_contents,
    content::RenderProcessHost* render_process_host) {
  CHECK(primary_contents);
  CHECK(render_process_host);
  Reset();

  HungPages pages;
  std::vector<content::WebContents*> hung_contents_list =
      GetHungWebContentsList(primary_contents, render_process_host);
  tab_observers_.reserve(hung_contents_list.size());
  pages.titles.reserve(hung_contents_list.size());
  pages.favicons.reserve(hung_contents_list.size());

  for (content::WebContents* affected_contents : hung_contents_list) {
    tab_observers_.push_back(std::make_unique<AffectedTabObserver>(
        this, affected_contents, affected_contents == primary_contents));
    pages.titles.push_back(
        GetHungWebContentsTitle(affected_contents, render_process_host));

    auto* favicon_driver =
        favicon::ContentFaviconDriver::FromWebContents(affected_contents);
    pages.favicons.push_back(favicon_driver && favicon_driver->FaviconIsValid()
                                 ? favicon_driver->GetFavicon().AsBitmap()
                                 : SkBitmap());
  }
  return pages;
}

void HungRendererTabTracker::Reset() {
  tab_observers_.clear();
}

void HungRendererTabTracker::OnTabNoLongerHung() {
  Reset();
  on_no_longer_hung_.Run();
}

void HungRendererTabTracker::OnTabNavigatedWhileHung() {
  Reset();
  on_navigation_while_hung_.Run();
}
