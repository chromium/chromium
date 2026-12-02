// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/test/null_task_manager_client.h"

#include "chrome/browser/task_manager/providers/task_provider.h"

namespace task_manager {

NullTaskManagerClient::NullTaskManagerClient() = default;
NullTaskManagerClient::~NullTaskManagerClient() = default;

std::vector<std::unique_ptr<TaskProvider>>
NullTaskManagerClient::CreateTaskProviders() {
  return {};
}

#if BUILDFLAG(IS_WIN)
base::FilePath NullTaskManagerClient::GetBrowserProcessExecutableName() const {
  return base::FilePath();
}
#endif

}  // namespace task_manager
