// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_RESOURCES_RESOURCE_MANAGER_H_
#define UI_ANDROID_RESOURCES_RESOURCE_MANAGER_H_

#include "base/android/jni_android.h"
#include "base/memory/weak_ptr.h"
#include "cc/resources/scoped_ui_resource.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/resources/resource.h"
#include "ui/android/ui_android_export.h"
#include "ui/android/ui_android_jni_headers/ResourceManager_shared_jni.h"

namespace ui {

// A Java counterpart will be generated for this enum.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.ui.resources
enum AndroidResourceType {
  ANDROID_RESOURCE_TYPE_STATIC = 0,
  ANDROID_RESOURCE_TYPE_DYNAMIC,
  ANDROID_RESOURCE_TYPE_DYNAMIC_BITMAP,
  ANDROID_RESOURCE_TYPE_SYSTEM,

  ANDROID_RESOURCE_TYPE_COUNT,
  ANDROID_RESOURCE_TYPE_FIRST = ANDROID_RESOURCE_TYPE_STATIC,
  ANDROID_RESOURCE_TYPE_LAST = ANDROID_RESOURCE_TYPE_SYSTEM,
};

// The ResourceManager serves as a cache for resources obtained through Android
// APIs and consumed by the compositor.
class UI_ANDROID_EXPORT ResourceManager {
 public:
  static ResourceManager* FromJavaObject(
      JNIEnv* env,
      const base::android::JavaRef<jobject>& jobj);

  // Obtain a handle to the Java ResourceManager counterpart.
  virtual base::android::ScopedJavaLocalRef<jobject> GetJavaObject() = 0;

  // Return a handle to the resource specified by |res_type| and |res_id|.
  // If the resource has not been loaded, loading will be performed
  // synchronously, blocking until the load completes.
  // If load fails, a null handle will be returned and it is up to the caller
  // to react appropriately.
  virtual Resource* GetResource(AndroidResourceType res_type, int res_id) = 0;

  // Return a handle to a static resource specified by |res_id| that has a tint
  // of |tint_color| applied to it. Does not retain the alpha of the tint color.
  virtual Resource* GetStaticResourceWithTint(int res_id,
                                              SkColor tint_color) = 0;

  // Return a handle to a static resource specified by |res_id| that has a tint
  // of |tint_color| applied to it.
  virtual Resource* GetStaticResourceWithTint(int res_id,
                                              SkColor tint_color,
                                              bool preserve_color_alpha) = 0;

  // Return a handle to the resource specified by |res_id| that has a tint of
  // |tint_color| applied to it, and tell the resource manager to keep the
  // tinted resource in the cache until ReleaseStaticResource is called with the
  // same |res_id|. This can be used for resources used by layers that aren't
  // processed every frame (because they don't usually change) and are likely to
  // have the same tint in future frames. Once you call this function again for
  // the same resource but with a different tint color, the previous tint might
  // get removed from the cache.
  virtual Resource* GetAndRetainStaticResourceWithTint(int res_id,
                                                       SkColor tint_color) = 0;

  // Stop keeping a static resource in the cache.
  virtual void ReleaseStaticResource(int res_id) = 0;

  // Trigger asynchronous loading of the resource specified by |res_type| and
  // |res_id|, if it has not yet been loaded.
  virtual void PreloadResource(AndroidResourceType res_type, int res_id) = 0;

  // Convenience wrapper method.
  cc::UIResourceId GetUIResourceId(AndroidResourceType res_type, int res_id) {
    Resource* resource = GetResource(res_type, res_id);
    return resource && resource->ui_resource() ? resource->ui_resource()->id()
                                               : 0;
  }

  // A notification that all updates have finished for the current frame.
  virtual void OnFrameUpdatesFinished() = 0;

  virtual base::WeakPtr<ResourceManager> GetWeakPtr() = 0;

 protected:
  virtual ~ResourceManager() = default;
};

}  // namespace ui

namespace jni_zero {

template <>
struct FromJniTrait<ui::ResourceManager*, JResourceManager> {
  static ui::ResourceManager* Convert(JNIEnv* env,
                                      JavaRef<JResourceManager> j_obj) {
    return ui::ResourceManager::FromJavaObject(env, j_obj);
  }
};

template <>
struct ToJniTrait<JResourceManager, ui::ResourceManager*> {
  static ScopedJavaLocalRef<JResourceManager> Convert(
      ui::ResourceManager* obj) {
    return obj ? obj->GetJavaObject() : nullptr;
  }
};

}  // namespace jni_zero

#endif  // UI_ANDROID_RESOURCES_RESOURCE_MANAGER_H_
