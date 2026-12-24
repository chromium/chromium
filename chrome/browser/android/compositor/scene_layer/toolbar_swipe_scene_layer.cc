// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/scene_layer/toolbar_swipe_scene_layer.h"

#include "chrome/browser/android/compositor/layer/content_layer.h"
#include "chrome/browser/android/compositor/tab_content_manager.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/ToolbarSwipeSceneLayer_jni.h"

using jni_zero::JavaRef;

namespace android {

ToolbarSwipeSceneLayer::ToolbarSwipeSceneLayer(JNIEnv* env,
                                               JavaRef<JSceneLayer> jobj)
    : SceneLayer(env, jobj),
      left_content_layer_(nullptr),
      right_content_layer_(nullptr),
      tab_content_manager_(nullptr) {}

ToolbarSwipeSceneLayer::~ToolbarSwipeSceneLayer() = default;

void ToolbarSwipeSceneLayer::UpdateLayer(int32_t id,
                                         bool left_tab,
                                         bool can_use_live_layer,
                                         int32_t default_background_color,
                                         float x,
                                         float y) {
  background_color_ = default_background_color;
  ContentLayer* content_layer =
      left_tab ? left_content_layer_.get() : right_content_layer_.get();
  if (!content_layer)
    return;

  // Update layer visibility based on whether there is a valid tab ID.
  content_layer->layer()->SetHideLayerAndSubtree(id < 0);

  if (id < 0)
    return;

  content_layer->SetProperties(
      id, /*can_use_thumbnail=*/true,
      can_use_live_layer ? tab_content_manager_->GetLiveLayer(id) : nullptr);
  content_layer->layer()->SetPosition(gfx::PointF(x, y));
}

void ToolbarSwipeSceneLayer::SetTabContentManager(
    TabContentManager* tab_content_manager) {
  tab_content_manager_ = tab_content_manager;

  left_content_layer_ = ContentLayer::Create(tab_content_manager_);
  layer()->AddChild(left_content_layer_->layer());

  right_content_layer_ = ContentLayer::Create(tab_content_manager_);
  layer()->AddChild(right_content_layer_->layer());
}

bool ToolbarSwipeSceneLayer::ShouldShowBackground() {
  return true;
}

SkColor ToolbarSwipeSceneLayer::GetBackgroundColor() {
  return background_color_;
}

static jni_zero::JniRawPtr<ToolbarSwipeSceneLayer>
JNI_ToolbarSwipeSceneLayer_Init(JNIEnv* env,
                                JavaRef<JToolbarSwipeSceneLayer> jobj) {
  // This will automatically bind to the Java object and pass ownership there.
  // `ToolbarSwipeSceneLayer` extends `SceneLayer`; JNI mirrors are flat.
  return jni_zero::MakeRaw(
      new ToolbarSwipeSceneLayer(env, jobj.As<JSceneLayer>()));
}

}  // namespace android

DEFINE_JNI(ToolbarSwipeSceneLayer)
