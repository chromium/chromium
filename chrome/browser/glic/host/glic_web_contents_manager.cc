// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_contents_manager.h"

#include <utility>

namespace glic {

GlicWebContentsManager::GlicWebContentsManager() = default;

GlicWebContentsManager::~GlicWebContentsManager() {
  will_destroy_callbacks_.Notify();
}

bool GlicWebContentsManager::IsShowingNativeLoading() const {
  return false;
}

base::CallbackListSubscription
GlicWebContentsManager::RegisterNativeLoadingChangedCallback(
    NativeLoadingChangedCallback callback) {
  return {};
}

void GlicWebContentsManager::OnProviderSwitchNoticeCleared() {}

std::optional<GuestState> GlicWebContentsManager::GetGuestState() const {
  return std::nullopt;
}

base::CallbackListSubscription GlicWebContentsManager::AddWillDestroyCallback(
    base::OnceClosure callback) {
  return will_destroy_callbacks_.Add(std::move(callback));
}

}  // namespace glic
