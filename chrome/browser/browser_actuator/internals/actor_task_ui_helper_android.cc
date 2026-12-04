// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/actor_task_ui_helper.h"

namespace browser_actuator {

bool IsActorTaskUiSupported(Profile* profile) {
  return false;
}

void ShowActorTaskUi(content::WebContents* host_contents) {}

void HideActorTaskUi(content::WebContents* host_contents) {}

}  // namespace browser_actuator
