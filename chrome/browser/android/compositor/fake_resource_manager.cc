// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/fake_resource_manager.h"

#include <utility>

#include "cc/resources/scoped_ui_resource.h"
#include "cc/resources/ui_resource_bitmap.h"
#include "ui/android/resources/nine_patch_resource.h"
#include "ui/android/resources/resource.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace android {

FakeResourceManager::FakeResourceManager() = default;

FakeResourceManager::~FakeResourceManager() = default;

ui::Resource* FakeResourceManager::CreateResource(const gfx::Size& size) {
  return RegisterOwnedResource(std::make_unique<ui::Resource>(), size);
}

ui::NinePatchResource* FakeResourceManager::CreateNinePatchResource(
    const gfx::Size& size,
    const gfx::Rect& padding,
    const gfx::Rect& aperture) {
  auto resource = std::make_unique<ui::NinePatchResource>(padding, aperture);
  ui::NinePatchResource* ptr = resource.get();
  RegisterOwnedResource(std::move(resource), size);
  return ptr;
}

void FakeResourceManager::AddResource(int res_id, const gfx::Size& size) {
  resources_[res_id] = CreateResource(size);
}

void FakeResourceManager::AddNinePatchResource(int res_id,
                                               const gfx::Size& size,
                                               const gfx::Rect& padding,
                                               const gfx::Rect& aperture) {
  resources_[res_id] = CreateNinePatchResource(size, padding, aperture);
}

ui::Resource* FakeResourceManager::SetDefaultResource(const gfx::Size& size) {
  default_resource_ = CreateResource(size);
  return default_resource_;
}

void FakeResourceManager::ResetTracking() {
  call_count_ = 0;
  requested_res_ids_.clear();
}

bool FakeResourceManager::WasRequested(int res_id) const {
  return requested_res_ids_.contains(res_id);
}

jni_zero::ScopedJavaLocalRef<JResourceManager>
FakeResourceManager::GetJavaObject() {
  return nullptr;
}

ui::Resource* FakeResourceManager::GetResource(ui::AndroidResourceType res_type,
                                               int res_id) {
  return LookupResource(res_id);
}

ui::Resource* FakeResourceManager::GetStaticResourceWithTint(
    int res_id,
    SkColor tint_color) {
  return GetStaticResourceWithTint(res_id, tint_color,
                                   /*preserve_color_alpha=*/false);
}

ui::Resource* FakeResourceManager::GetStaticResourceWithTint(
    int res_id,
    SkColor tint_color,
    bool preserve_color_alpha) {
  return LookupResource(res_id);
}

ui::Resource* FakeResourceManager::GetAndRetainStaticResourceWithTint(
    int res_id,
    SkColor tint_color) {
  return GetStaticResourceWithTint(res_id, tint_color);
}

void FakeResourceManager::ReleaseStaticResource(int res_id) {}

void FakeResourceManager::PreloadResource(ui::AndroidResourceType res_type,
                                          int res_id) {}

void FakeResourceManager::OnFrameUpdatesFinished() {}

base::WeakPtr<ui::ResourceManager> FakeResourceManager::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

ui::Resource* FakeResourceManager::RegisterOwnedResource(
    std::unique_ptr<ui::Resource> resource,
    const gfx::Size& size) {
  cc::UIResourceBitmap bitmap(gfx::Size(1, 1), /*is_opaque=*/false);
  resource->SetUIResource(
      cc::ScopedUIResource::Create(&ui_resource_manager_, bitmap), size);
  ui::Resource* ptr = resource.get();
  owned_resources_.push_back(std::move(resource));
  return ptr;
}

ui::Resource* FakeResourceManager::LookupResource(int res_id) {
  ++call_count_;
  requested_res_ids_.insert(res_id);
  auto it = resources_.find(res_id);
  return it != resources_.end() ? it->second.get() : default_resource_.get();
}

}  // namespace android
