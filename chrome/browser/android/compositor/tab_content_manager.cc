// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/tab_content_manager.h"

#include <android/bitmap.h>
#include <stddef.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"  // IWYU pragma: keep
#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "base/timer/timer.h"
#include "cc/slim/layer.h"
#include "chrome/browser/android/compositor/layer/thumbnail_layer.h"
#include "chrome/browser/android/compositor/retry_strategy.h"
#include "chrome/browser/android/compositor/retryable_task.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/thumbnail/cc/thumbnail.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "skia/ext/image_operations.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/android/window_android_compositor.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/rect.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/tab_ui/android/jni_headers/TabContentManager_jni.h"

using base::android::AttachCurrentThread;
using base::android::JavaRef;

namespace {

using TabReadbackCallback = base::OnceCallback<void(float, const SkBitmap&)>;

// After this amount of time we will give up waiting for the readback as it is
// unlikely that it will complete. Having the callbacks continue to wait may
// leak memory or cause callbacks to hang indefinitely.
const base::TimeDelta kTabReadbackTimeout = base::Seconds(5);

constexpr int kMaxReadbackRetries = 5;
constexpr base::TimeDelta kReadbackRetryDelay = base::Milliseconds(100);
constexpr base::TimeDelta kMaxReadbackDeferralDelay = base::Milliseconds(150);

content::RenderWidgetHostView* GetRwhv(content::WebContents* web_contents) {
  content::RenderViewHost* rvh = web_contents->GetRenderViewHost();
  if (!rvh) {
    return nullptr;
  }
  content::RenderWidgetHost* rwh = rvh->GetWidget();
  return rwh ? rwh->GetView() : nullptr;
}

SkBitmap DownsampleThumbnail(bool need_downsampling, const SkBitmap& bitmap) {
  if (bitmap.isNull() || bitmap.drawsNothing() || bitmap.width() <= 0 ||
      bitmap.height() <= 0) {
    return SkBitmap();
  }
  int scale = need_downsampling ? 2 : 1;
  int width = std::max(1, bitmap.width() / scale);
  int height = std::max(1, bitmap.height() / scale);

  if (width == bitmap.width() && height == bitmap.height()) {
    return bitmap;
  }

  SkIRect dest_subset = {0, 0, width, height};
  return skia::ImageOperations::Resize(
      bitmap, skia::ImageOperations::RESIZE_GOOD, width, height, dest_subset);
}

}  // namespace

namespace android {

BASE_FEATURE(kDeferTabSwitchThumbnailCapture,
             base::FEATURE_DISABLED_BY_DEFAULT);

class TabContentManager::TabReadbackRequest : public RetryableTask {
 public:
  struct PendingBitmapCallback {
    BitmapCallback callback;
    bool return_bitmap;
  };

  TabReadbackRequest(content::WebContents* web_contents,
                     float thumbnail_scale,
                     TabReadbackCallback result_callback,
                     CopyFromSurfaceCallback copy_from_surface_for_testing)
      : weak_web_contents_(web_contents ? web_contents->GetWeakPtr() : nullptr),
        result_callback_(std::move(result_callback)),
        copy_from_surface_for_testing_(
            std::move(copy_from_surface_for_testing)),
        thumbnail_scale_(thumbnail_scale) {
    if (web_contents) {
      CHECK(GetRwhv(web_contents));
      // Cannot increment capturer count for rwhv that is null.
      decrementor_ = web_contents->IncrementCapturerCount(
          gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
          /*is_activity=*/false);
    }
  }

  TabReadbackRequest(const TabReadbackRequest&) = delete;
  TabReadbackRequest& operator=(const TabReadbackRequest&) = delete;
  ~TabReadbackRequest() override = default;

  void AddCallback(BitmapCallback callback, bool return_bitmap) {
    if (callback) {
      callbacks_.push_back({std::move(callback), return_bitmap});
    }
  }

  std::vector<PendingBitmapCallback> TakeCallbacks() {
    return std::move(callbacks_);
  }

  void Start(bool defer_until_next_frame) {
    if (!defer_until_next_frame) {
      StartReadback();
      return;
    }

    if (!weak_web_contents_) {
      deferral_timer_.Start(FROM_HERE, kMaxReadbackDeferralDelay, this,
                            &TabReadbackRequest::StartReadback);
      return;
    }
    ui::WindowAndroid* window = weak_web_contents_->GetTopLevelNativeWindow();
    ui::WindowAndroidCompositor* compositor =
        window ? window->GetCompositor() : nullptr;
    if (compositor) {
      compositor->PostRequestSuccessfulPresentationTimeForNextFrame(
          base::BindOnce(&TabReadbackRequest::OnNextFramePresented,
                         weak_factory_.GetWeakPtr()));
      deferral_timer_.Start(FROM_HERE, kMaxReadbackDeferralDelay, this,
                            &TabReadbackRequest::StartReadback);
      return;
    }

    StartReadback();
  }

  void StartReadback() {
    if (retry_strategy_ || drop_after_readback_) {
      return;
    }
    deferral_timer_.Stop();
    retry_strategy_ = std::make_unique<RetryStrategy>(kMaxReadbackRetries,
                                                      kReadbackRetryDelay);
    retry_strategy_->Start(
        this, base::BindOnce(&TabReadbackRequest::OnRetryLoopFinished,
                             weak_factory_.GetWeakPtr()));
  }

  void OnNextFramePresented(const viz::FrameTimingDetails&) { StartReadback(); }

  bool is_dropping() const { return drop_after_readback_; }

  void SetToDropAfterReadback() {
    if (drop_after_readback_) {
      return;
    }
    drop_after_readback_ = true;
    if (!retry_strategy_) {
      deferral_timer_.Stop();
      decrementor_.RunAndReset();
      auto result_callback = std::move(result_callback_);
      if (result_callback) {
        std::move(result_callback).Run(0.f, SkBitmap());
      }
    }
  }

  void Run(base::OnceCallback<void(bool)> should_retry_callback) override {
    auto* web_contents = weak_web_contents_.get();
    if (!web_contents) {
      SetToDropAfterReadback();
      OnFinishGetTabThumbnailBitmap(std::move(should_retry_callback),
                                    content::CopyFromSurfaceResult());
      return;
    }
    auto* rwhv = GetRwhv(web_contents);
    if (!rwhv) {
      SetToDropAfterReadback();
      OnFinishGetTabThumbnailBitmap(std::move(should_retry_callback),
                                    content::CopyFromSurfaceResult());
      return;
    }
    auto result_callback = base::BindOnce(
        &TabReadbackRequest::OnFinishGetTabThumbnailBitmap,
        weak_factory_.GetWeakPtr(), std::move(should_retry_callback));
    if (copy_from_surface_for_testing_) {
      copy_from_surface_for_testing_.Run(std::move(result_callback));
      return;
    }
    gfx::Size view_size_in_pixels = rwhv->GetNativeView()->GetSizeDevicePx();
    if (!rwhv->IsSurfaceAvailableForCopy() || view_size_in_pixels.IsEmpty()) {
      std::move(result_callback).Run(content::CopyFromSurfaceResult());
      return;
    }
    gfx::Rect source_rect = gfx::Rect(view_size_in_pixels);
    gfx::Size thumbnail_size(
        gfx::ScaleToCeiledSize(view_size_in_pixels, thumbnail_scale_));
    rwhv->CopyFromSurface(source_rect, thumbnail_size, kTabReadbackTimeout,
                          std::move(result_callback));
  }

  base::WeakPtr<RetryableTask> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  void OnFinishGetTabThumbnailBitmap(
      base::OnceCallback<void(bool)> should_retry_callback,
      const content::CopyFromSurfaceResult& result) {
    if (drop_after_readback_) {
      // Release the capturer count as the request is being dropped.
      decrementor_.RunAndReset();
      auto result_callback = std::move(result_callback_);
      std::move(should_retry_callback).Run(false);
      if (result_callback) {
        std::move(result_callback).Run(0.f, SkBitmap());
      }
      return;
    }

    if (!result.has_value()) {
      std::move(should_retry_callback).Run(true);
      return;
    }

    // Release the capturer count as the readback was successful.
    decrementor_.RunAndReset();
    SkBitmap result_bitmap = result->bitmap;
    result_bitmap.setImmutable();
    float scale = thumbnail_scale_;
    auto result_callback = std::move(result_callback_);
    std::move(should_retry_callback).Run(false);
    if (result_callback) {
      std::move(result_callback).Run(scale, result_bitmap);
    }
  }

  void OnRetryLoopFinished(bool success) {
    if (success) {
      // result_callback_ should have already been consumed on the success path.
      CHECK(!result_callback_, base::NotFatalUntil::M161);
      return;
    }

    // Release the capturer count as no more retry attempts will be made.
    decrementor_.RunAndReset();

    if (result_callback_) {
      std::move(result_callback_).Run(0.f, SkBitmap());
    }
  }

 private:
  base::WeakPtr<content::WebContents> weak_web_contents_;
  TabReadbackCallback result_callback_;
  std::vector<PendingBitmapCallback> callbacks_;
  CopyFromSurfaceCallback copy_from_surface_for_testing_;
  base::ScopedClosureRunner decrementor_;
  std::unique_ptr<RetryStrategy> retry_strategy_;
  base::OneShotTimer deferral_timer_;
  const float thumbnail_scale_;
  bool drop_after_readback_{false};

  base::WeakPtrFactory<TabReadbackRequest> weak_factory_{this};
};

// static
TabContentManager* TabContentManager::FromJavaObject(
    const JavaRef<jobject>& jobj) {
  if (jobj.is_null()) {
    return nullptr;
  }
  return Java_TabContentManager_getNativePtr(AttachCurrentThread(), jobj);
}

TabContentManager::TabContentManager(JNIEnv* env,
                                     const jni_zero::JavaRef<jobject>& obj,
                                     int32_t default_cache_size,
                                     int32_t compression_queue_max_size,
                                     int32_t write_queue_max_size,
                                     bool save_jpeg_thumbnails)
    : thumbnail_cache_(static_cast<size_t>(default_cache_size),
                       static_cast<size_t>(compression_queue_max_size),
                       static_cast<size_t>(write_queue_max_size),
                       save_jpeg_thumbnails),
      weak_java_tab_content_manager_(env, obj) {
  thumbnail_cache_.AddThumbnailCacheObserver(this);
}

TabContentManager::~TabContentManager() {
  thumbnail_cache_.RemoveThumbnailCacheObserver(this);
}

void TabContentManager::SetUIResourceProvider(
    base::WeakPtr<ui::UIResourceProvider> ui_resource_provider) {
  thumbnail_cache_.SetUIResourceProvider(ui_resource_provider);
}

scoped_refptr<cc::slim::Layer> TabContentManager::GetLiveLayer(int tab_id) {
  TabAndroid* tab = GetTab(tab_id);
  if (!tab) {
    return nullptr;
  }
  return tab->GetContentLayer();
}

TabAndroid* TabContentManager::GetTab(int tab_id) {
  CHECK_NE(tab_id, TabAndroid::kInvalidTabId);
  JNIEnv* env = AttachCurrentThread();
  return Java_TabContentManager_getTabById(
      env, weak_java_tab_content_manager_.get(env), tab_id);
}

ThumbnailLayer* TabContentManager::GetStaticLayer(int tab_id) {
  if (tab_id == TabAndroid::kInvalidTabId) {
    return nullptr;
  }
  auto it = static_layer_cache_.find(tab_id);
  // DCHECK is safe as nullptr is returned if layer is not found.
  DCHECK(it != static_layer_cache_.end())
      << "Missing " << tab_id << " in static_layer_cache_. "
      << "Call UpdateVisibleIds before using a static layer.";
  return it == static_layer_cache_.end() ? nullptr : it->second.get();
}

void TabContentManager::UpdateVisibleIds(const std::vector<int>& priority_ids,
                                         int primary_tab_id) {
  thumbnail_cache_.UpdateVisibleIds(priority_ids, primary_tab_id);
  base::EraseIf(static_layer_cache_, [&priority_ids](const auto& pair) {
    bool not_priority = !std::ranges::contains(priority_ids, pair.first);
    if (not_priority && pair.second) {
      pair.second->layer()->RemoveFromParent();
    }
    return not_priority;
  });
  for (int tab_id : priority_ids) {
    scoped_refptr<ThumbnailLayer>& static_layer = static_layer_cache_[tab_id];
    if (!static_layer) {
      static_layer = ThumbnailLayer::Create();
    }
    thumbnail::Thumbnail* thumbnail = thumbnail_cache_.Get(tab_id, false);
    if (thumbnail) {
      static_layer->SetThumbnail(thumbnail);
    }
  }
}

TabContentManager::ThumbnailCaptureTrackerPtr TabContentManager::TrackCapture(
    thumbnail::TabId tab_id) {
  CleanupTrackers();
  ThumbnailCaptureTrackerPtr tracker(
      new thumbnail::ThumbnailCaptureTracker(
          base::BindOnce(&TabContentManager::OnTrackingFinished,
                         weak_factory_.GetWeakPtr(), tab_id)),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));
  in_flight_captures_[tab_id] = tracker->GetWeakPtr();
  return tracker;
}

void TabContentManager::OnTrackingFinished(
    int tab_id,
    thumbnail::ThumbnailCaptureTracker* tracker) {
  auto it = in_flight_captures_.find(tab_id);
  if (it == in_flight_captures_.end()) {
    return;
  }
  // Remove only the latest tracker.
  if (it->second.get() == tracker) {
    in_flight_captures_.erase(it);
  }
}

void TabContentManager::CleanupTrackers() {
  absl::erase_if(in_flight_captures_,
                 [](const auto& pair) -> bool { return !pair.second; });
}

void TabContentManager::CaptureThumbnail(TabAndroid* tab_android,
                                         float thumbnail_scale,
                                         bool return_bitmap,
                                         bool defer_until_next_frame,
                                         BitmapCallback callback) {
  // Ensure capture only happens on UI thread.
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  CHECK(tab_android, base::NotFatalUntil::M161);
  const int tab_id = tab_android->GetAndroidId();

  base::ScopedClosureRunner notify_dropped;
  std::unique_ptr<TabReadbackRequest> dropped_request;
  auto pending_it = pending_tab_readbacks_.find(tab_id);
  if (pending_it != pending_tab_readbacks_.end()) {
    if (!pending_it->second->is_dropping()) {
      pending_it->second->AddCallback(std::move(callback), return_bitmap);
      if (!defer_until_next_frame || return_bitmap) {
        pending_it->second->StartReadback();
      }
      return;
    }
    dropped_request = TakePendingReadback(pending_it, &notify_dropped);
  }

  content::WebContents* web_contents = tab_android->GetContents();
  if (!web_contents || web_contents->IsBeingDestroyed() ||
      !GetRwhv(web_contents) ||
      !thumbnail_cache_.CheckAndUpdateThumbnailMetaData(
          tab_id, tab_android->GetURL(), /*force_update=*/false)) {
    if (callback) {
      std::move(callback).Run(SkBitmap());
    }
    return;
  }

  const bool should_defer =
      defer_until_next_frame && !return_bitmap &&
      base::FeatureList::IsEnabled(kDeferTabSwitchThumbnailCapture);

  StartTabReadbackRequest(tab_id, web_contents, thumbnail_scale, return_bitmap,
                          should_defer, std::move(callback));
}

void TabContentManager::CacheTabWithBitmap(TabAndroid* tab_android,
                                           SkBitmap skbitmap,
                                           float thumbnail_scale) {
  CHECK(tab_android, base::NotFatalUntil::M161);
  int tab_id = tab_android->GetAndroidId();
  GURL url = tab_android->GetURL();

  skbitmap.setImmutable();

  // Native pages have their own throttling behavior so force the update if that
  // happens.
  if (thumbnail_cache_.CheckAndUpdateThumbnailMetaData(
          tab_id, url, tab_android->IsNativePage())) {
    base::ScopedClosureRunner notify_dropped;
    if (auto it = pending_tab_readbacks_.find(tab_id);
        it != pending_tab_readbacks_.end()) {
      TakePendingReadback(it, &notify_dropped).reset();
    }
    CacheThumbnailBitmap(tab_id, TrackCapture(tab_id), thumbnail_scale,
                         skbitmap);
  }
}

void TabContentManager::InvalidateIfChanged(int32_t tab_id, const GURL& url) {
  thumbnail_cache_.InvalidateThumbnailIfChanged(tab_id, url);
}

void TabContentManager::NativeRemoveTabThumbnail(int tab_id) {
  TabReadbackRequestMap::iterator readback_iter =
      pending_tab_readbacks_.find(tab_id);
  if (readback_iter != pending_tab_readbacks_.end()) {
    readback_iter->second->SetToDropAfterReadback();
  }
  thumbnail_cache_.Remove(tab_id);
  in_flight_captures_.erase(tab_id);
}

void TabContentManager::RemoveTabThumbnail(int32_t tab_id) {
  NativeRemoveTabThumbnail(tab_id);
}

void TabContentManager::RemapTabThumbnail(int32_t old_tab_id,
                                          int32_t new_tab_id) {
  if (old_tab_id == new_tab_id || old_tab_id == TabAndroid::kInvalidTabId ||
      new_tab_id == TabAndroid::kInvalidTabId) {
    return;
  }

  auto pending_it = pending_tab_readbacks_.find(old_tab_id);
  if (pending_it != pending_tab_readbacks_.end()) {
    base::WeakPtr<TabContentManager> weak_this = weak_factory_.GetWeakPtr();
    pending_it->second->StartReadback();
    if (!weak_this) {
      return;
    }
  }

  auto it = in_flight_captures_.find(old_tab_id);
  if (it != in_flight_captures_.end() && it->second) {
    base::WeakPtr<thumbnail::ThumbnailCaptureTracker> old_tracker = it->second;
    ThumbnailCaptureTrackerPtr new_tracker = TrackCapture(new_tab_id);
    old_tracker->AddOnJpegFinishedCallback(base::BindOnce(
        &TabContentManager::FinishRemapTabThumbnail, weak_factory_.GetWeakPtr(),
        old_tab_id, new_tab_id, std::move(new_tracker)));
  } else {
    thumbnail_cache_.Remap(old_tab_id, new_tab_id, TrackCapture(new_tab_id));
  }
}

void TabContentManager::FinishRemapTabThumbnail(
    int old_tab_id,
    int new_tab_id,
    ThumbnailCaptureTrackerPtr new_tracker,
    bool /*old_capture_success*/) {
  auto it = in_flight_captures_.find(new_tab_id);
  if (it == in_flight_captures_.end() ||
      it->second.get() != new_tracker.get()) {
    return;
  }
  thumbnail_cache_.Remap(old_tab_id, new_tab_id, std::move(new_tracker));
}

void TabContentManager::RemoveAllTabThumbnailsExceptForIds(
    std::vector<int32_t> tab_ids) {
  thumbnail_cache_.RemoveAllTabThumbnailsExceptForIds(std::move(tab_ids));
}

void TabContentManager::WaitForJpegTabThumbnail(
    int32_t tab_id,
    base::OnceCallback<void(bool)> callback) {
  auto pending_it = pending_tab_readbacks_.find(tab_id);
  if (pending_it != pending_tab_readbacks_.end()) {
    pending_it->second->StartReadback();
  }
  auto it = in_flight_captures_.find(tab_id);
  if (it != in_flight_captures_.end() && it->second) {
    // A capture is currently ongoing wait till it finishes.
    it->second->AddOnJpegFinishedCallback(std::move(callback));
  } else {
    // Thumbnail is not currently being captured. Run the callback.
    std::move(callback).Run(true);
  }
}

void TabContentManager::GetEtc1TabThumbnail(int32_t tab_id,
                                            BitmapCallback callback) {
  thumbnail_cache_.DecompressEtc1ThumbnailFromFile(
      tab_id, base::BindOnce(&TabContentManager::SendThumbnailToJava,
                             weak_factory_.GetWeakPtr(), std::move(callback),
                             /*need_downsampling=*/false));
}

void TabContentManager::OnUIResourcesWereEvicted() {
  thumbnail_cache_.OnUIResourcesWereEvicted();
}

void TabContentManager::OnThumbnailAddedToCache(int tab_id) {
  auto it = static_layer_cache_.find(tab_id);
  if (it != static_layer_cache_.end()) {
    thumbnail::Thumbnail* thumbnail = thumbnail_cache_.Get(tab_id, false);
    it->second->SetThumbnail(thumbnail);
  }
}

void TabContentManager::OnFinishedThumbnailRead(int tab_id) {
  JNIEnv* env = AttachCurrentThread();
  Java_TabContentManager_notifyListenersOfThumbnailChange(
      env, weak_java_tab_content_manager_.get(env), tab_id);
}

void TabContentManager::OnTabReadback(int tab_id,
                                      ThumbnailCaptureTrackerPtr tracker,
                                      float thumbnail_scale,
                                      const SkBitmap& bitmap) {
  std::vector<TabReadbackRequest::PendingBitmapCallback> callbacks;
  auto it = pending_tab_readbacks_.find(tab_id);
  if (it != pending_tab_readbacks_.end()) {
    callbacks = it->second->TakeCallbacks();
    pending_tab_readbacks_.erase(it);
  }

  const bool needs_bitmap = std::ranges::any_of(
      callbacks, &TabReadbackRequest::PendingBitmapCallback::return_bitmap);
  SkBitmap downsampled_bitmap =
      needs_bitmap ? DownsampleThumbnail(/*need_downsampling=*/true, bitmap)
                   : SkBitmap();

  CacheThumbnailBitmap(tab_id, std::move(tracker), thumbnail_scale, bitmap);

  for (auto& entry : callbacks) {
    if (entry.callback) {
      std::move(entry.callback)
          .Run(entry.return_bitmap ? downsampled_bitmap : SkBitmap());
    }
  }
}

void TabContentManager::CacheThumbnailBitmap(int tab_id,
                                             ThumbnailCaptureTrackerPtr tracker,
                                             float thumbnail_scale,
                                             const SkBitmap& bitmap) {
  if (thumbnail_scale > 0 && !bitmap.empty()) {
    thumbnail_cache_.Put(tab_id, std::move(tracker), bitmap, thumbnail_scale);
  } else if (tracker) {
    tracker->MarkCaptureFailed();
  }
}

std::unique_ptr<TabContentManager::TabReadbackRequest>
TabContentManager::TakePendingReadback(
    TabReadbackRequestMap::iterator it,
    base::ScopedClosureRunner* notify_dropped) {
  auto request = std::move(it->second);
  pending_tab_readbacks_.erase(it);
  auto callbacks = request->TakeCallbacks();
  if (!callbacks.empty()) {
    notify_dropped->ReplaceClosure(base::BindOnce(
        [](std::vector<TabReadbackRequest::PendingBitmapCallback> dropped) {
          for (auto& pending : dropped) {
            if (pending.callback) {
              std::move(pending.callback).Run(SkBitmap());
            }
          }
        },
        std::move(callbacks)));
  }
  return request;
}

void TabContentManager::StartTabReadbackRequest(
    int tab_id,
    content::WebContents* web_contents,
    float thumbnail_scale,
    bool return_bitmap,
    bool defer_until_next_frame,
    BitmapCallback callback) {
  auto tracker = TrackCapture(tab_id);
  TabReadbackCallback readback_done_callback =
      base::BindOnce(&TabContentManager::OnTabReadback,
                     weak_factory_.GetWeakPtr(), tab_id, std::move(tracker));
  auto request = std::make_unique<TabReadbackRequest>(
      web_contents, thumbnail_scale, std::move(readback_done_callback),
      web_contents ? copy_from_surface_for_testing_
                   : CopyFromSurfaceCallback());
  request->AddCallback(std::move(callback), return_bitmap);
  TabReadbackRequest* raw_request = request.get();
  pending_tab_readbacks_[tab_id] = std::move(request);
  raw_request->Start(defer_until_next_frame);
}

void TabContentManager::SeedDeferredReadbackForTesting(
    int tab_id,
    BitmapCallback callback) {
  StartTabReadbackRequest(tab_id, /*web_contents=*/nullptr, 1.f,
                          /*return_bitmap=*/false,
                          /*defer_until_next_frame=*/true, std::move(callback));
}

void TabContentManager::SetCopyFromSurfaceForTesting(
    CopyFromSurfaceCallback callback) {
  copy_from_surface_for_testing_ = std::move(callback);
}

void TabContentManager::SendThumbnailToJava(BitmapCallback callback,
                                            bool need_downsampling,
                                            bool result,
                                            const SkBitmap& bitmap) {
  if (!callback) {
    return;
  }
  std::move(callback).Run(
      result ? DownsampleThumbnail(need_downsampling, bitmap) : SkBitmap());
}

void TabContentManager::SetCaptureMinRequestTimeForTesting(int32_t time_ms) {
  thumbnail_cache_.SetCaptureMinRequestTimeForTesting(time_ms);
}

bool TabContentManager::IsTabCaptureInFlightForTesting(int32_t tab_id) {
  return in_flight_captures_.find(tab_id) != in_flight_captures_.end();
}

// ----------------------------------------------------------------------------
// Native JNI methods
// ----------------------------------------------------------------------------

static jni_zero::JniUniquePtr<TabContentManager> JNI_TabContentManager_Init(
    JNIEnv* env,
    const JavaRef<jobject>& obj,
    int32_t default_cache_size,
    int32_t compression_queue_max_size,
    int32_t write_queue_max_size,
    bool save_jpeg_thumbnails) {
  // Ensure this and its thumbnail cache are created on the UI thread.
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  return jni_zero::MakeUnique<TabContentManager>(
      env, obj, default_cache_size, compression_queue_max_size,
      write_queue_max_size, save_jpeg_thumbnails);
}

}  // namespace android

DEFINE_JNI(TabContentManager)
