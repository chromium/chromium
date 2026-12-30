// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_COMPOSITOR_TAB_CONTENT_MANAGER_H_
#define CHROME_BROWSER_ANDROID_COMPOSITOR_TAB_CONTENT_MANAGER_H_

#include <jni.h>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/tab_ui/android/jni_headers/TabContentManager_shared_jni.h"
#include "chrome/browser/thumbnail/cc/thumbnail_cache.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/render_widget_host_view.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"

class TabAndroid;

namespace cc::slim {
class Layer;
}

namespace content {
class WebContents;
}

namespace ui {
class UIResourceProvider;
}

namespace android {

BASE_DECLARE_FEATURE(kDeferTabSwitchThumbnailCapture);

class ThumbnailLayer;

// A native component of the Java TabContentManager class.
class TabContentManager : public thumbnail::ThumbnailCacheObserver {
 public:
  using BitmapCallback = base::OnceCallback<void(SkBitmap)>;

  static TabContentManager* FromJavaObject(
      jni_zero::JavaRef<JTabContentManager> jobj);

  TabContentManager(JNIEnv* env,
                    jni_zero::JavaRef<JTabContentManager> obj,
                    int32_t default_cache_size,
                    int32_t compression_queue_max_size,
                    int32_t write_queue_max_size,
                    bool save_jpeg_thumbnails);

  TabContentManager(const TabContentManager&) = delete;
  TabContentManager& operator=(const TabContentManager&) = delete;

  virtual ~TabContentManager();

  void SetUIResourceProvider(
      base::WeakPtr<ui::UIResourceProvider> ui_resource_provider);

  // Get the live layer from the cache. `tab_id` must not be
  // `TabAndroid::kInvalidTabId`.
  scoped_refptr<cc::slim::Layer> GetLiveLayer(int tab_id);

  // `tab_id` must not be `TabAndroid::kInvalidTabId`.
  TabAndroid* GetTab(int tab_id);

  // Returns the static ThumbnailLayer for a `tab_id`. Note that the lifecycle
  // of the thumbnail is managed by the ThumbnailCache and not the
  // ThumbnailLayer. When displaying a layer it is important that
  // UpdateVisibleIds is called with all the Tab IDs that are required for
  // before calling GetStaticLayer. ThumbnailLayer's should not be retained as
  // their lifecycle is managed by this class.
  virtual ThumbnailLayer* GetStaticLayer(int tab_id);

  // JNI methods.

  // Updates visible tab ids to page into the thumbnail cache.
  void UpdateVisibleIds(const std::vector<int>& priority_ids,
                        int primary_tab_id);

  void CaptureThumbnail(TabAndroid* tab_android,
                        float thumbnail_scale,
                        bool return_bitmap,
                        bool defer_until_next_frame,
                        BitmapCallback callback);
  void CacheTabWithBitmap(TabAndroid* tab_android,
                          SkBitmap bitmap,
                          float thumbnail_scale);
  void InvalidateIfChanged(int32_t tab_id, const GURL& url);
  void NativeRemoveTabThumbnail(int tab_id);
  void RemoveTabThumbnail(int32_t tab_id);
  void RemapTabThumbnail(int32_t old_tab_id, int32_t new_tab_id);
  void RemoveAllTabThumbnailsExceptForIds(std::vector<int32_t> tab_ids);
  void OnUIResourcesWereEvicted();
  void WaitForJpegTabThumbnail(int32_t tab_id,
                               base::OnceCallback<void(bool)> callback);
  void GetEtc1TabThumbnail(int32_t tab_id, BitmapCallback callback);
  void SetCaptureMinRequestTimeForTesting(int32_t time_ms);
  bool IsTabCaptureInFlightForTesting(int32_t tab_id);

  // ThumbnailCacheObserver implementation;
  void OnThumbnailAddedToCache(thumbnail::TabId tab_id) override;
  void OnFinishedThumbnailRead(thumbnail::TabId tab_id) override;

 private:
  friend class TabContentManagerTest;

  using CopyFromSurfaceCallback = base::RepeatingCallback<void(
      base::OnceCallback<void(const content::CopyFromSurfaceResult&)>)>;

  class TabReadbackRequest;
  using ThumbnailLayerMap = base::flat_map<int, scoped_refptr<ThumbnailLayer>>;
  using TabReadbackRequestMap =
      absl::flat_hash_map<int, std::unique_ptr<TabReadbackRequest>>;
  using ThumbnailCaptureTrackerPtr =
      std::unique_ptr<thumbnail::ThumbnailCaptureTracker,
                      base::OnTaskRunnerDeleter>;

  ThumbnailCaptureTrackerPtr TrackCapture(thumbnail::TabId tab_id);
  void CleanupTrackers();
  void OnTrackingFinished(int tab_id,
                          thumbnail::ThumbnailCaptureTracker* tracker);
  void FinishRemapTabThumbnail(int old_tab_id,
                               int new_tab_id,
                               ThumbnailCaptureTrackerPtr new_tracker,
                               bool old_capture_success);
  void OnTabReadback(int tab_id,
                     ThumbnailCaptureTrackerPtr tracker,
                     float thumbnail_scale,
                     const SkBitmap& bitmap);
  void CacheThumbnailBitmap(int tab_id,
                            ThumbnailCaptureTrackerPtr tracker,
                            float thumbnail_scale,
                            const SkBitmap& bitmap);
  std::unique_ptr<TabReadbackRequest> TakePendingReadback(
      TabReadbackRequestMap::iterator it,
      base::ScopedClosureRunner* notify_dropped);
  void StartTabReadbackRequest(int tab_id,
                               content::WebContents* web_contents,
                               float thumbnail_scale,
                               bool return_bitmap,
                               bool defer_until_next_frame,
                               BitmapCallback callback);

  void SeedDeferredReadbackForTesting(int tab_id, BitmapCallback callback);
  void SetCopyFromSurfaceForTesting(CopyFromSurfaceCallback callback);

  void SendThumbnailToJava(BitmapCallback callback,
                           bool need_downsampling,
                           bool result,
                           const SkBitmap& bitmap);

  absl::flat_hash_map<thumbnail::TabId,
                      base::WeakPtr<thumbnail::ThumbnailCaptureTracker>>
      in_flight_captures_;
  thumbnail::ThumbnailCache thumbnail_cache_;
  ThumbnailLayerMap static_layer_cache_;
  TabReadbackRequestMap pending_tab_readbacks_;
  CopyFromSurfaceCallback copy_from_surface_for_testing_;

  // Retained for GetTab() and async ThumbnailCacheObserver callbacks. The Java
  // TabContentManager owns `this` via JniUniquePtr and breaks the cycle in
  // destroy(); null only in C++ unit tests that do not call back into Java.
  jni_zero::ScopedJavaGlobalRef<JTabContentManager> java_tab_content_manager_;
  base::WeakPtrFactory<TabContentManager> weak_factory_{this};
};

}  // namespace android

namespace jni_zero {
template <>
struct FromJniTrait<android::TabContentManager*, JTabContentManager> {
  static android::TabContentManager* Convert(
      JavaRef<JTabContentManager> j_obj) {
    return android::TabContentManager::FromJavaObject(j_obj);
  }
};
}  // namespace jni_zero

#endif  // CHROME_BROWSER_ANDROID_COMPOSITOR_TAB_CONTENT_MANAGER_H_
