// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_BOOKMARK_BAR_SCENE_LAYER_H_
#define CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_BOOKMARK_BAR_SCENE_LAYER_H_

#include "base/android/jni_weak_ref.h"
#include "cc/slim/solid_color_layer.h"
#include "cc/slim/ui_resource_layer.h"
#include "chrome/browser/ui/android/layouts/scene_layer.h"

namespace ui {
class ResourceManager;
}

namespace viz {
class OffsetTag;
}  // namespace viz

namespace android {

class BookmarkBarSceneLayer : public SceneLayer {
 public:
  BookmarkBarSceneLayer(JNIEnv* env,
                        const base::android::JavaRef<jobject>& jobj);

  BookmarkBarSceneLayer(const BookmarkBarSceneLayer&) = delete;
  BookmarkBarSceneLayer& operator=(const BookmarkBarSceneLayer&) = delete;
  ~BookmarkBarSceneLayer() override;

  void SetContentTree(SceneLayer* content_tree);

  void UpdateBookmarkBarLayer(ui::ResourceManager* resource_manager,
                              int32_t view_resource_id,
                              int32_t scene_layer_background_color,
                              int32_t scene_layer_offset_height,
                              int32_t scene_layer_width,
                              int32_t scene_layer_height,
                              int32_t snapshot_offset_width,
                              int32_t snapshot_offset_height,
                              int32_t hairline_height,
                              int32_t hairline_background_color,
                              const viz::OffsetTag& offset_tag);

  void ShowBookmarkBar();
  void HideBookmarkBar();

  // SceneLayer implementation.
  bool ShouldShowBackground() override;
  SkColor GetBackgroundColor() override;

 private:
  // The background color that will be provided by the Java-side code so this
  // Layer can be painted with the correct color for the Android-side theme.
  SkColor background_color_;

  // Top level container for the rest of the view. The snapshot will be
  // contained within this container, offset left/top to match the padding of
  // the Android widgets.
  scoped_refptr<cc::slim::SolidColorLayer> container_;

  // The snapshot of the Android widgets. This is a Bitmap / raw pixel data of
  // the Android widgets, tightly bound to the minimum possible size of a
  // snapshot to capture all relevant content.
  scoped_refptr<cc::slim::UIResourceLayer> snapshot_;

  // The solid color hairline at the bottom of the view.
  scoped_refptr<cc::slim::SolidColorLayer> hairline_;
};

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_COMPOSITOR_SCENE_LAYER_BOOKMARK_BAR_SCENE_LAYER_H_
