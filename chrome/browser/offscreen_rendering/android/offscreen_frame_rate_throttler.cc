// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offscreen_rendering/android/offscreen_frame_rate_throttler.h"

#include <memory>
#include <set>
#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/frame_rate_throttling.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"

namespace offscreen_rendering {

namespace {

bool IsFrameRateThrottlingEnabled() {
  return base::FeatureList::IsEnabled(
             actor::kActorThrottleOffscreenFrameRate) &&
         actor::kActorOffscreenFrameInterval.Get().is_positive();
}

}  // namespace

// Owned by `OffscreenFrameRateThrottler` so primary-page navigation swaps,
// renderer recreations, and `WebContents` teardown update the throttled
// frame-sink set automatically.
class OffscreenFrameRateThrottler::TrackedWebContents
    : public content::WebContentsObserver {
 public:
  TrackedWebContents(content::WebContents* web_contents,
                     OffscreenFrameRateThrottler& throttler)
      : content::WebContentsObserver(web_contents), throttler_(throttler) {}

  TrackedWebContents(const TrackedWebContents&) = delete;
  TrackedWebContents& operator=(const TrackedWebContents&) = delete;

  ~TrackedWebContents() override = default;

  // content::WebContentsObserver:
  void RenderFrameCreated(
      content::RenderFrameHost* render_frame_host) override {
    if (render_frame_host == web_contents()->GetPrimaryMainFrame()) {
      throttler_->UpdateThrottledFrames(/*force=*/true);
    }
  }

  void PrimaryPageChanged(content::Page& page) override {
    throttler_->UpdateThrottledFrames(/*force=*/false);
  }

  void WebContentsDestroyed() override {  // nocheck
    throttler_->SetThrottled(web_contents(), /*should_throttle=*/false);
  }

 private:
  const raw_ref<OffscreenFrameRateThrottler> throttler_;
};

OffscreenFrameRateThrottler::OffscreenFrameRateThrottler()
    : OffscreenFrameRateThrottler(
          base::BindRepeating(&content::UpdateThrottlingFrameSinks)) {}

OffscreenFrameRateThrottler::~OffscreenFrameRateThrottler() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  tracked_contents_.clear();
  if (!throttled_frames_.empty()) {
    throttled_frames_.clear();
    update_throttling_callback_.Run({}, base::TimeDelta());
  }
}

// static
std::unique_ptr<OffscreenFrameRateThrottler>
OffscreenFrameRateThrottler::CreateForTesting(
    UpdateThrottlingCallback update_throttling_callback) {
  CHECK_IS_TEST();
  return base::WrapUnique(
      new OffscreenFrameRateThrottler(std::move(update_throttling_callback)));
}

bool OffscreenFrameRateThrottler::IsThrottledForTesting(
    const content::WebContents* web_contents) const {
  CHECK_IS_TEST();
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!web_contents) {
    return false;
  }
  const content::RenderFrameHost* main_frame =
      web_contents->GetPrimaryMainFrame();
  return main_frame && throttled_frames_.contains(main_frame->GetGlobalId());
}

void OffscreenFrameRateThrottler::SetThrottled(
    content::WebContents* web_contents,
    bool should_throttle) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(web_contents);
  if (should_throttle) {
    if (!IsFrameRateThrottlingEnabled()) {
      return;
    }
    if (!tracked_contents_.contains(web_contents)) {
      tracked_contents_.emplace(
          web_contents,
          std::make_unique<TrackedWebContents>(web_contents, *this));
    }
    UpdateThrottledFrames(/*force=*/false);
    return;
  }

  if (tracked_contents_.erase(web_contents) > 0) {
    UpdateThrottledFrames(/*force=*/false);
  }
}

OffscreenFrameRateThrottler::OffscreenFrameRateThrottler(
    UpdateThrottlingCallback update_throttling_callback)
    : update_throttling_callback_(std::move(update_throttling_callback)) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(update_throttling_callback_);
}

void OffscreenFrameRateThrottler::UpdateThrottledFrames(bool force) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  base::flat_set<content::GlobalRenderFrameHostId> new_throttled_frames;
  if (IsFrameRateThrottlingEnabled()) {
    for (const auto& [contents, observer] : tracked_contents_) {
      if (content::RenderFrameHost* main_frame =
              contents->GetPrimaryMainFrame()) {
        content::GlobalRenderFrameHostId frame_id = main_frame->GetGlobalId();
        if (frame_id) {
          new_throttled_frames.insert(frame_id);
        }
      }
    }
  }

  if (!force && throttled_frames_ == new_throttled_frames) {
    return;
  }

  throttled_frames_ = std::move(new_throttled_frames);
  const base::TimeDelta interval =
      throttled_frames_.empty() ? base::TimeDelta()
                                : actor::kActorOffscreenFrameInterval.Get();
  update_throttling_callback_.Run(
      std::set<content::GlobalRenderFrameHostId>(throttled_frames_.begin(),
                                                 throttled_frames_.end()),
      interval);
}

}  // namespace offscreen_rendering
