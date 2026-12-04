// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_flow_delegate.h"

#include "base/memory/weak_ptr.h"
#include "base/notimplemented.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

namespace actor {

BrowserActuatorActorFlowDelegate::BrowserActuatorActorFlowDelegate(
    ActorKeyedService& actor_service) {
  // TODO(crbug.com/585137698): Implement.
  NOTIMPLEMENTED();
}

BrowserActuatorActorFlowDelegate::~BrowserActuatorActorFlowDelegate() = default;

void BrowserActuatorActorFlowDelegate::OnTabAddedToTask(
    TaskId task_id,
    tabs::TabHandle tab_handle) {
  // TODO(crbug.com/585137698): Implement.
  NOTIMPLEMENTED();
}

base::WeakPtr<ActorFlowDelegate>
BrowserActuatorActorFlowDelegate::GetWeakPtr() {
  // TODO(crbug.com/585137698): Implement.
  NOTIMPLEMENTED();
  return nullptr;
}

}  // namespace actor
