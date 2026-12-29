// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_surface_impl.h"

#include "base/check.h"

namespace actor {

ActorSurfaceImpl::ActorSurfaceImpl(ActorSurfaceHandle actor_surface_handle,
                                   tabs::TabHandle tab)
    : actor_surface_handle_(actor_surface_handle), tab_(tab) {
  CHECK(tab.Get());
  ActorSurfaceHandle::Register(actor_surface_handle_, this);
}

ActorSurfaceImpl::ActorSurfaceImpl(base::PassKey<ActorSurfaceRegistry>,
                                   ActorSurfaceHandle actor_surface_handle,
                                   content::WebContents* headless_contents)
    : actor_surface_handle_(actor_surface_handle),
      headless_contents_(headless_contents) {
  CHECK(headless_contents_);
  ActorSurfaceHandle::Register(actor_surface_handle_, this);
}

ActorSurfaceImpl::~ActorSurfaceImpl() {
  ActorSurfaceHandle::Unregister(actor_surface_handle_);
  // Destroy user data while this object is still intact.
  ClearAllUserData();
}

ActorSurfaceHandle ActorSurfaceImpl::GetHandle() const {
  return actor_surface_handle_;
}

bool ActorSurfaceImpl::IsTab() const {
  return tab_.has_value();
}

content::WebContents* ActorSurfaceImpl::GetWebContents() const {
  if (!IsTab()) {
    return headless_contents_;
  }
  // Resolved through the tab rather than cached: a tab's WebContents can be
  // swapped, e.g. when the tab is discarded.
  tabs::TabInterface* tab = tab_->Get();
  CHECK(tab);
  return tab->GetContents();
}

std::optional<tabs::TabHandle> ActorSurfaceImpl::GetTabHandle() const {
  return tab_;
}

void ActorSurfaceImpl::SetTab(tabs::TabHandle tab) {
  tab_ = tab;
  headless_contents_ = nullptr;
}

void ActorSurfaceImpl::SetHeadless() {
  headless_contents_ = GetWebContents();
  tab_.reset();
}

}  // namespace actor
