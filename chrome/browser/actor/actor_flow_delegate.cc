// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_flow_delegate.h"

#include "base/memory/weak_ptr.h"

namespace actor {

ActorFlowDelegate::ActorFlowDelegate() = default;

ActorFlowDelegate::~ActorFlowDelegate() = default;

bool ActorFlowDelegate::ShouldShowBrowserUi() const {
  return false;
}

BrowserUiActorFlowDelegate::BrowserUiActorFlowDelegate() = default;

BrowserUiActorFlowDelegate::~BrowserUiActorFlowDelegate() = default;

bool BrowserUiActorFlowDelegate::ShouldShowBrowserUi() const {
  return true;
}

base::WeakPtr<ActorFlowDelegate> BrowserUiActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace actor
