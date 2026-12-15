// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/browser_context_impl.h"

#include "base/test/gtest_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

// `BrowserContext::ShutdownStoragePartitions()` must be called after
// `BrowserContext::NotifyWillBeDestroyed()`.
TEST(BrowserContextImplDeathTest,
     ShutdownStoragePartitionsBeforeNotifyWillBeDestroyedIsRejected) {
  BrowserTaskEnvironment task_environment;
  TestBrowserContext local_browser_context;
  EXPECT_CHECK_DEATH_WITH(local_browser_context.ShutdownStoragePartitions(),
                          "will_be_destroyed_soon_");
}

}  // namespace
}  // namespace content
