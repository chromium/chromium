// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_surface_registry.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "components/actor/core/actor_features.h"

namespace actor {

ActorSurfaceRegistry::ActorSurfaceRegistry(std::unique_ptr<Delegate> delegate)
    : delegate_(std::move(delegate)) {
  CHECK(delegate_);
}

ActorSurfaceRegistry::~ActorSurfaceRegistry() = default;

void ActorSurfaceRegistry::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ActorSurfaceRegistry::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

ActorSurface* ActorSurfaceRegistry::Get(
    ActorSurfaceHandle actor_surface_handle) const {
  return GetImpl(actor_surface_handle);
}

ActorSurface* ActorSurfaceRegistry::GetForTab(tabs::TabHandle tab) const {
  auto it = tab_to_surface_.find(tab);
  return it == tab_to_surface_.end() ? nullptr : Get(it->second);
}

ActorSurface* ActorSurfaceRegistry::GetForHeadless(
    const content::WebContents* contents) const {
  CHECK(contents);
  for (const auto& [actor_surface_handle, surface] : owned_surfaces_) {
    if (surface->IsTab()) {
      continue;
    }
    if (surface->GetWebContents() == contents) {
      return surface.get();
    }
  }
  return nullptr;
}

void ActorSurfaceRegistry::OnTabCreated(tabs::TabInterface& tab) {
  if (!delegate_->IsTabInProfile(tab)) {
    return;
  }
  const tabs::TabHandle tab_handle = tab.GetHandle();
  if (GetForTab(tab_handle)) {
    return;
  }
  if (content::WebContents* contents = tab.GetContents()) {
    if (ActorSurface* headless = GetForHeadless(contents)) {
      const ActorSurfaceHandle actor_surface_handle = headless->GetHandle();
      GetImpl(actor_surface_handle)->SetTab(tab_handle);
      CHECK(!tab_to_surface_.contains(tab_handle));
      tab_to_surface_[tab_handle] = actor_surface_handle;
      return;
    }
  }
  // The only place a surface handle may reuse a tab's raw value; removed with
  // kUseTabHandleAsSurfaceHandle. Nothing may rely on the two being equal.
  ActorSurfaceHandle actor_surface_handle =
      base::FeatureList::IsEnabled(kUseTabHandleAsSurfaceHandle)
          ? ActorSurfaceHandle(tab_handle.raw_value())
          : ActorSurfaceHandle::NextHandle();
  CHECK(!owned_surfaces_.contains(actor_surface_handle));
  CHECK(!tab_to_surface_.contains(tab_handle));
  owned_surfaces_.emplace(
      actor_surface_handle,
      std::make_unique<ActorSurfaceImpl>(actor_surface_handle, tab_handle));
  tab_to_surface_[tab_handle] = actor_surface_handle;
}

void ActorSurfaceRegistry::OnTabWillBeDestroyed(tabs::TabHandle tab) {
  auto it = tab_to_surface_.find(tab);
  if (it == tab_to_surface_.end()) {
    return;
  }
  const ActorSurfaceHandle actor_surface_handle = it->second;
  tab_to_surface_.erase(it);
  owned_surfaces_.erase(actor_surface_handle);
  observers_.Notify(&Observer::OnActorSurfaceDestroyed, actor_surface_handle);
}

ActorSurface* ActorSurfaceRegistry::CreateHeadlessActorSurface(
    base::PassKey<ActorKeyedService>) {
  return CreateHeadlessActorSurfaceInternal();
}

ActorSurface* ActorSurfaceRegistry::CreateHeadlessActorSurfaceForTesting() {
  return CreateHeadlessActorSurfaceInternal();
}

ActorSurface* ActorSurfaceRegistry::CreateHeadlessActorSurfaceInternal() {
  content::WebContents* contents = delegate_->CreateHeadlessWebContents();
  ActorSurfaceHandle actor_surface_handle = ActorSurfaceHandle::NextHandle();
  CHECK(!owned_surfaces_.contains(actor_surface_handle));
  owned_surfaces_.emplace(
      actor_surface_handle,
      std::make_unique<ActorSurfaceImpl>(base::PassKey<ActorSurfaceRegistry>(),
                                         actor_surface_handle, contents));
  return Get(actor_surface_handle);
}

void ActorSurfaceRegistry::OnSurfaceWillBeDemoted(
    ActorSurfaceHandle actor_surface_handle) {
  ActorSurfaceImpl* surface = GetImpl(actor_surface_handle);
  CHECK(surface);
  CHECK(surface->IsTab());
  CHECK(!GetForHeadless(surface->GetWebContents()));

  // The WebContents outlives the tab wrapper and becomes the headless backing.
  tab_to_surface_.erase(*surface->GetTabHandle());
  surface->SetHeadless();
}

void ActorSurfaceRegistry::DestroyHeadlessActorSurface(
    ActorSurfaceHandle actor_surface_handle,
    base::PassKey<ActorKeyedService>) {
  DestroyHeadlessActorSurfaceInternal(actor_surface_handle);
}

void ActorSurfaceRegistry::DestroyHeadlessActorSurfaceForTesting(
    ActorSurfaceHandle actor_surface_handle) {
  DestroyHeadlessActorSurfaceInternal(actor_surface_handle);
}

void ActorSurfaceRegistry::DestroyHeadlessActorSurfaceInternal(
    ActorSurfaceHandle actor_surface_handle) {
  ActorSurfaceImpl* surface = GetImpl(actor_surface_handle);
  if (!surface) {
    return;
  }
  CHECK(!surface->IsTab());
  content::WebContents* contents = surface->GetWebContents();
  // Destroy the surface before its WebContents, so it never outlives it.
  owned_surfaces_.erase(actor_surface_handle);
  delegate_->DestroyHeadlessWebContents(contents);
  observers_.Notify(&Observer::OnActorSurfaceDestroyed, actor_surface_handle);
}

base::WeakPtr<ActorSurfaceRegistry> ActorSurfaceRegistry::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

ActorSurfaceImpl* ActorSurfaceRegistry::GetImpl(
    ActorSurfaceHandle actor_surface_handle) const {
  auto it = owned_surfaces_.find(actor_surface_handle);
  return it == owned_surfaces_.end() ? nullptr : it->second.get();
}

}  // namespace actor
