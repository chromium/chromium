// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"

#include <utility>

#include "base/functional/callback.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"

namespace contextual_tasks {

MockContextualTasksUiServiceDelegate::MockContextualTasksUiServiceDelegate() {
  // Default to synchronous `::Navigate()` so tests using `NiceMock` preserve
  // `OpenUrl()` navigation behavior unless overridden.
  ON_CALL(*this, Navigate)
      .WillByDefault([](NavigateParams* params,
                        NavigateCompleteCallback callback) {
        ::Navigate(params);
        content::WebContents* contents = params->navigated_or_inserted_contents;
        std::move(callback).Run(contents);
      });
}

MockContextualTasksUiServiceDelegate::~MockContextualTasksUiServiceDelegate() =
    default;

}  // namespace contextual_tasks
