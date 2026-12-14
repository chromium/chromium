// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_flow_delegate.h"

#include "base/memory/weak_ptr.h"

namespace glic {

GlicActorFlowDelegate::GlicActorFlowDelegate() = default;

GlicActorFlowDelegate::~GlicActorFlowDelegate() = default;

actor::ActorTaskUiOptions GlicActorFlowDelegate::GetUiOptions() const {
  return {.show_browser_ui = true, .show_in_task_activity_ui = true};
}

base::WeakPtr<actor::ActorFlowDelegate> GlicActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace glic
