// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FAVICON_ANDROID_LARGE_ICON_BRIDGE_H_
#define COMPONENTS_FAVICON_ANDROID_LARGE_ICON_BRIDGE_H_

#include <jni.h>

#include "base/feature_list.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "components/favicon/android/jni_headers/LargeIconBridge_shared_jni.h"
#include "components/favicon_base/favicon_types.h"
#include "third_party/jni_zero/jni_zero.h"

namespace favicon {

BASE_DECLARE_FEATURE(kDontCacheNullFavicons);

// The C++ counterpart to Java's LargeIconBridge. Together these classes expose
// LargeIconService to Java.
class LargeIconBridge {
 public:
  LargeIconBridge();
  LargeIconBridge(const LargeIconBridge& bridge) = delete;
  LargeIconBridge& operator=(const LargeIconBridge& bridge) = delete;

  void Destroy();
  bool GetLargeIconForURL(
      JNIEnv* env,
      jni_zero::JavaRef<JBrowserContextHandle> j_browser_context,
      jni_zero::JavaRef<JGURL> j_page_url,
      int32_t min_source_size_px,
      int32_t desired_source_size_px,
      jni_zero::JavaRef<JLargeIconBridge_LargeIconCallback> j_callback);
  void GetLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
      JNIEnv* env,
      jni_zero::JavaRef<JBrowserContextHandle> j_browser_context,
      jni_zero::JavaRef<JGURL> j_page_url,
      bool should_trim_page_url_path,
      int32_t j_network_annotation_hash_code,
      jni_zero::JavaRef<JLargeIconBridge_GoogleFaviconServerCallback>
          j_callback);
  void TouchIconFromGoogleServer(
      JNIEnv* env,
      jni_zero::JavaRef<JBrowserContextHandle> j_browser_context,
      jni_zero::JavaRef<JGURL> j_page_url);

 private:
  virtual ~LargeIconBridge();

  void OnGoogleFaviconServerResponse(
      jni_zero::JavaRef<JLargeIconBridge_GoogleFaviconServerCallback>
          j_callback,
      favicon_base::GoogleFaviconServerRequestStatus status) const;

  // TODO(crbug.com/41485636): Remove this when LargeIconService no longer
  // relies
  //                          on CancelableTaskTracker.
  base::CancelableTaskTracker cancelable_task_tracker_;

  base::WeakPtrFactory<LargeIconBridge> weak_factory_{this};
};

}  // namespace favicon

#endif  // COMPONENTS_FAVICON_ANDROID_LARGE_ICON_BRIDGE_H_
