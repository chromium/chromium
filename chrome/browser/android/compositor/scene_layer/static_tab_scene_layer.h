// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_STATIC_TAB_SCENE_LAYER_H_
#define CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_STATIC_TAB_SCENE_LAYER_H_

#include <jni.h>

#include "base/android/jni_weak_ref.h"
#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/ui/android/layouts/scene_layer.h"

namespace viz {
class OffsetTag;
}  // namespace viz

namespace android {

class ContentLayer;
class TabContentManager;

// A SceneLayer to render a static tab.
class StaticTabSceneLayer : public SceneLayer {
 public:
  // `can_use_thumbnail` controls whether cached static thumbnails may be used
  // when a live layer is expected (`can_use_live_layer == true` in
  // `UpdateTabLayer`). When `can_use_live_layer` is false (e.g., native or sad
  // pages), cached static thumbnails are still used as fallback.
  StaticTabSceneLayer(JNIEnv* env,
                      const base::android::JavaRef<jobject>& jobj,
                      bool can_use_thumbnail);

  StaticTabSceneLayer(const StaticTabSceneLayer&) = delete;
  StaticTabSceneLayer& operator=(const StaticTabSceneLayer&) = delete;

  ~StaticTabSceneLayer() override;

  bool ShouldShowBackground() override;
  SkColor GetBackgroundColor() override;

  // Update StaticTabSceneLayer with the new parameters.
  void UpdateTabLayer(int32_t id,
                      bool can_use_live_layer,
                      int32_t default_background_color,
                      float x,
                      float y,
                      const viz::OffsetTag& offset_tag);

  void SetTabContentManager(TabContentManager* tab_content_manager);

 private:
  scoped_refptr<android::ContentLayer> content_layer_;

  raw_ptr<TabContentManager> tab_content_manager_;
  const bool can_use_thumbnail_;
  int32_t tab_id_ = -1;
  SkColor background_color_ = SK_ColorTRANSPARENT;
};

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_STATIC_TAB_SCENE_LAYER_H_
