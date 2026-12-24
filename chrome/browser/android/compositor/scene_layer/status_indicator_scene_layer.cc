// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/scene_layer/status_indicator_scene_layer.h"

#include "cc/slim/layer.h"
#include "cc/slim/ui_resource_layer.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/resources/resource_manager.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/StatusIndicatorSceneLayer_jni.h"

using jni_zero::JavaRef;

namespace android {

StatusIndicatorSceneLayer::StatusIndicatorSceneLayer(JNIEnv* env,
                                                     JavaRef<JSceneLayer> jobj)
    : SceneLayer(env, jobj),
      view_container_(cc::slim::Layer::Create()),
      view_layer_(cc::slim::UIResourceLayer::Create()) {
  layer()->SetIsDrawable(true);

  view_container_->SetIsDrawable(true);
  view_container_->SetMasksToBounds(true);

  view_layer_->SetIsDrawable(true);
  view_container_->AddChild(view_layer_);
}

StatusIndicatorSceneLayer::~StatusIndicatorSceneLayer() = default;

void StatusIndicatorSceneLayer::UpdateStatusIndicatorLayer(
    ui::ResourceManager* resource_manager,
    int32_t view_resource_id,
    int32_t top_offset,
    int32_t visible_height) {
  ui::Resource* resource = resource_manager->GetResource(
      ui::ANDROID_RESOURCE_TYPE_DYNAMIC, view_resource_id);

  // If the resource isn't available, don't bother doing anything else.
  if (!resource)
    return;

  view_layer_->SetUIResourceId(resource->ui_resource()->id());

  view_container_->SetBounds(resource->size());
  view_container_->SetPosition(gfx::PointF(0, top_offset));

  // The view's layer should be the same size as the texture.
  view_layer_->SetBounds(resource->size());
  // Position the layer within view_container_ so only visible_height is shown.
  view_layer_->SetPosition(
      gfx::PointF(0, visible_height - resource->size().height()));
}

void StatusIndicatorSceneLayer::SetContentTree(SceneLayer* content_tree) {
  if (!content_tree || !content_tree->layer())
    return;

  if (!content_tree->layer()->parent() ||
      (content_tree->layer()->parent()->id() != layer_->id())) {
    layer_->AddChild(content_tree->layer());
    layer_->AddChild(view_container_);
  }

  // Propagate the background color up from the content layer.
  should_show_background_ = content_tree->ShouldShowBackground();
  background_color_ = content_tree->GetBackgroundColor();
}

SkColor StatusIndicatorSceneLayer::GetBackgroundColor() {
  return background_color_;
}

bool StatusIndicatorSceneLayer::ShouldShowBackground() {
  return should_show_background_;
}

static jni_zero::JniRawPtr<StatusIndicatorSceneLayer>
JNI_StatusIndicatorSceneLayer_Init(JNIEnv* env,
                                   JavaRef<JStatusIndicatorSceneLayer> jobj) {
  // This will automatically bind to the Java object and pass ownership there.
  // `StatusIndicatorSceneLayer` extends `SceneLayer`; JNI mirrors are flat.
  return jni_zero::MakeRaw(
      new StatusIndicatorSceneLayer(env, jobj.As<JSceneLayer>()));
}

}  // namespace android

DEFINE_JNI(StatusIndicatorSceneLayer)
