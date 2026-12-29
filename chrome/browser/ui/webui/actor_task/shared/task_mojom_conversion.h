// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SHARED_TASK_MOJOM_CONVERSION_H_
#define CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SHARED_TASK_MOJOM_CONVERSION_H_

#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom-forward.h"

namespace actor {
struct UserResponse;
}  // namespace actor

namespace actor_task {

// Converts `task` into the struct that actor task WebUI pages receive.
mojom::TaskPtr ToMojom(const actor::ActorTaskUiModel::TaskView& task);

// Converts a WebUI `UserResponse` into the browser model representation.
actor::UserResponse FromMojom(const mojom::UserResponse& response);

}  // namespace actor_task

#endif  // CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SHARED_TASK_MOJOM_CONVERSION_H_
