// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_COMPOSITOR_FAKE_RESOURCE_MANAGER_H_
#define CHROME_BROWSER_ANDROID_COMPOSITOR_FAKE_RESOURCE_MANAGER_H_

#include <memory>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "cc/resources/ui_resource_manager.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/resources/resource_manager.h"

namespace gfx {
class Rect;
class Size;
}  // namespace gfx

namespace ui {
class NinePatchResource;
class Resource;
}  // namespace ui

namespace android {

// Test fake for ui::ResourceManager backed by an in-memory UIResourceManager.
// All created resources are owned by this FakeResourceManager.
class FakeResourceManager : public ui::ResourceManager {
 public:
  FakeResourceManager();
  FakeResourceManager(const FakeResourceManager&) = delete;
  FakeResourceManager& operator=(const FakeResourceManager&) = delete;
  ~FakeResourceManager() override;

  // Creates a resource owned by this FakeResourceManager without registering
  // it under a resource ID.
  ui::Resource* CreateResource(const gfx::Size& size);
  ui::NinePatchResource* CreateNinePatchResource(const gfx::Size& size,
                                                 const gfx::Rect& padding,
                                                 const gfx::Rect& aperture);

  // Registers a resource for `res_id`.
  void AddResource(int res_id, const gfx::Size& size);
  void AddNinePatchResource(int res_id,
                            const gfx::Size& size,
                            const gfx::Rect& padding,
                            const gfx::Rect& aperture);

  // Sets the fallback resource returned when `res_id` is not registered.
  ui::Resource* SetDefaultResource(const gfx::Size& size);

  void ResetTracking();
  int call_count() const { return call_count_; }
  const base::flat_set<int>& requested_res_ids() const {
    return requested_res_ids_;
  }
  bool WasRequested(int res_id) const;

  // ui::ResourceManager:
  jni_zero::ScopedJavaLocalRef<JResourceManager> GetJavaObject() override;
  ui::Resource* GetResource(ui::AndroidResourceType res_type,
                            int res_id) override;
  ui::Resource* GetStaticResourceWithTint(int res_id,
                                          SkColor tint_color) override;
  ui::Resource* GetStaticResourceWithTint(int res_id,
                                          SkColor tint_color,
                                          bool preserve_color_alpha) override;
  ui::Resource* GetAndRetainStaticResourceWithTint(int res_id,
                                                   SkColor tint_color) override;
  void ReleaseStaticResource(int res_id) override;
  void PreloadResource(ui::AndroidResourceType res_type, int res_id) override;
  void OnFrameUpdatesFinished() override;
  base::WeakPtr<ui::ResourceManager> GetWeakPtr() override;

 private:
  ui::Resource* RegisterOwnedResource(std::unique_ptr<ui::Resource> resource,
                                      const gfx::Size& size);
  ui::Resource* LookupResource(int res_id);

  // Declared before owned resources so it outlives their cc::ScopedUIResource.
  cc::UIResourceManager ui_resource_manager_;
  std::vector<std::unique_ptr<ui::Resource>> owned_resources_;
  raw_ptr<ui::Resource> default_resource_ = nullptr;
  base::flat_map<int, raw_ptr<ui::Resource>> resources_;
  int call_count_ = 0;
  base::flat_set<int> requested_res_ids_;
  base::WeakPtrFactory<FakeResourceManager> weak_factory_{this};
};

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_COMPOSITOR_FAKE_RESOURCE_MANAGER_H_
