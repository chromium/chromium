// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_task_delegate.h"

#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/tabs/public/tab_interface.h"

namespace actor {

mojom::ActionResultCode ActorTaskDelegate::CanAddTabToTask(
    TaskId task_id,
    const tabs::TabInterface::Handle& tab_handle) {
  return mojom::ActionResultCode::kOk;
}

}  // namespace actor
