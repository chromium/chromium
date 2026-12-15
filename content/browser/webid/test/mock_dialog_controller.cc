// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/test/mock_dialog_controller.h"

namespace content::webid {

MockDialogController::MockDialogController() = default;

MockDialogController::~MockDialogController() {
  DestructorCalled();
}

}  // namespace content::webid
