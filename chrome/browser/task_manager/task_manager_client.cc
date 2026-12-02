// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/task_manager_client.h"

#include "base/check.h"
#include "base/check_op.h"
#include "chrome/browser/task_manager/sampling/task_manager_impl.h"

namespace task_manager {

namespace {
TaskManagerClient* g_client = nullptr;
}  // namespace

// static
TaskManagerClient& TaskManagerClient::Get() {
  CHECK(g_client) << "No TaskManagerClient exists";
  return *g_client;
}

TaskManagerClient::TaskManagerClient() {
  CHECK(!g_client) << "Only one TaskManagerClient may exist at a time";
  // The task manager takes its providers from the client when it is created,
  // so a client created after that would only partly take effect.
  CHECK(!TaskManagerImpl::IsCreated());
  g_client = this;
}

TaskManagerClient::~TaskManagerClient() {
  CHECK_EQ(g_client, this);
  g_client = nullptr;
}

}  // namespace task_manager
