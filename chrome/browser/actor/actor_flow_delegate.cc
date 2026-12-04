// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_flow_delegate.h"

#include "base/memory/weak_ptr.h"

namespace actor {

ActorFlowDelegate::ActorFlowDelegate() = default;

ActorFlowDelegate::~ActorFlowDelegate() = default;

ActorTaskUiOptions ActorFlowDelegate::GetUiOptions() const {
  return {};
}

DisabledUiActorFlowDelegate::DisabledUiActorFlowDelegate() = default;

DisabledUiActorFlowDelegate::~DisabledUiActorFlowDelegate() = default;

ActorTaskUiOptions DisabledUiActorFlowDelegate::GetUiOptions() const {
  return {.show_browser_ui = false};
}

base::WeakPtr<ActorFlowDelegate> DisabledUiActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace actor
