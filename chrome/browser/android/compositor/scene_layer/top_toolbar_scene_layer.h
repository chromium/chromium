// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_TOP_TOOLBAR_SCENE_LAYER_H_
#define CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_TOP_TOOLBAR_SCENE_LAYER_H_

#include "chrome/browser/ui/android/layouts/scene_layer.h"
#include "chrome/browser/ui/android/toolbar/jni_headers/TopToolbarSceneLayer_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace cc::slim {
class Layer;
}

namespace android {

class ToolbarLayer;

class TopToolbarSceneLayer : public SceneLayer {
 public:
  TopToolbarSceneLayer(JNIEnv* env, jni_zero::JavaRef<JSceneLayer> jobj);

  TopToolbarSceneLayer(const TopToolbarSceneLayer&) = delete;
  TopToolbarSceneLayer& operator=(const TopToolbarSceneLayer&) = delete;

  ~TopToolbarSceneLayer() override;

  // Update the compositor version of the toolbar.
  void UpdateToolbarLayer(JNIEnv* env,
                          jni_zero::JavaRef<JResourceManager> jresource_manager,
                          int32_t toolbar_resource_id,
                          int32_t toolbar_background_color,
                          int32_t url_bar_resource_id,
                          int32_t url_bar_color,
                          float x_offset,
                          float y_offset,
                          float legacy_content_offset,
                          bool show_shadow,
                          bool visible,
                          bool anonymize,
                          bool draw_without_capture,
                          int32_t toolbar_left,
                          int32_t toolbar_top,
                          int32_t toolbar_right,
                          int32_t toolbar_bottom,
                          int32_t location_bar_left,
                          int32_t location_bar_top,
                          int32_t location_bar_right,
                          int32_t location_bar_bottom,
                          jni_zero::JavaRef<JOffsetTag> joffset_tag);

  // Update the progress bar.
  void UpdateProgressBar(int32_t progress_bar_x,
                         int32_t progress_bar_y,
                         int32_t progress_bar_width,
                         int32_t progress_bar_height,
                         int32_t progress_bar_color,
                         int32_t progress_bar_background_x,
                         int32_t progress_bar_background_y,
                         int32_t progress_bar_background_width,
                         int32_t progress_bar_background_height,
                         int32_t progress_bar_background_color,
                         int32_t progress_bar_static_background_x,
                         int32_t progress_bar_static_background_width,
                         int32_t progress_bar_static_background_color,
                         float corner_radius,
                         bool progress_bar_visual_update_available,
                         bool visible);

  void SetContentTree(SceneLayer* content_tree);

  SkColor GetBackgroundColor() override;

  bool ShouldShowBackground() override;

 private:
  bool should_show_background_;
  SkColor background_color_;
  scoped_refptr<cc::slim::Layer> content_container_;
  scoped_refptr<ToolbarLayer> toolbar_layer_;
};

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_TOP_TOOLBAR_SCENE_LAYER_H_
