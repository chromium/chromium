// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/session_abort_controller.h"

#include <atomic>

#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/threading/thread.h"
#include "testing/gtest/include/gtest/gtest.h"

TEST(SessionAbortControllerTest, DoesNotAbortIdleSession) {
  int abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));

  // No command runs. The Quit command can start immediately, and it needs the
  // open transport to close the browser gracefully.
  EXPECT_FALSE(controller->AbortRunningCommand());
  EXPECT_EQ(0, abort_count);
}

TEST(SessionAbortControllerTest, AbortsRunningCommandOnce) {
  int abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));

  {
    ScopedSessionCommand command(controller);
    EXPECT_TRUE(controller->AbortRunningCommand());
    EXPECT_EQ(1, abort_count);
    EXPECT_FALSE(controller->AbortRunningCommand());
    EXPECT_EQ(1, abort_count);
  }
}

TEST(SessionAbortControllerTest, DoesNotAbortAfterCommandFinished) {
  int abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));

  {
    ScopedSessionCommand command(controller);
  }
  EXPECT_FALSE(controller->AbortRunningCommand());
  EXPECT_EQ(0, abort_count);
}

// The teardown starts while the first session command starts the browser. The
// transport does not exist at that time. The controller aborts the transport
// when the command provides it.
TEST(SessionAbortControllerTest, AbortBeforeTransportExists) {
  int abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  ScopedSessionCommand command(controller);
  EXPECT_TRUE(controller->AbortRunningCommand());
  EXPECT_EQ(0, abort_count);

  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));
  EXPECT_EQ(1, abort_count);

  EXPECT_FALSE(controller->AbortRunningCommand());
  EXPECT_EQ(1, abort_count);
}

TEST(SessionAbortControllerTest, IdleSessionWithoutTransport) {
  int abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  // No command runs, so the controller does not record a request.
  EXPECT_FALSE(controller->AbortRunningCommand());

  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));
  EXPECT_EQ(0, abort_count);
}

TEST(SessionAbortControllerTest, NestedCommands) {
  int abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));

  ScopedSessionCommand outer(controller);
  {
    ScopedSessionCommand inner(controller);
  }
  // The outer command still runs.
  EXPECT_TRUE(controller->AbortRunningCommand());
  EXPECT_EQ(1, abort_count);
}

// The session thread starts and finishes commands while a different thread
// requests the abort. Run this test under TSan too.
TEST(SessionAbortControllerTest, ConcurrentCommandsAndAbort) {
  std::atomic<int> abort_count = 0;
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  controller->SetAbortTransportCallback(
      base::BindLambdaForTesting([&abort_count]() { ++abort_count; }));

  base::Thread session_thread("FakeSessionThread");
  ASSERT_TRUE(session_thread.Start());
  session_thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([controller]() {
        for (int i = 0; i < 10000; ++i) {
          ScopedSessionCommand command(controller);
        }
      }));

  int accepted_requests = 0;
  for (int i = 0; i < 10000; ++i) {
    if (controller->AbortRunningCommand()) {
      ++accepted_requests;
    }
  }
  session_thread.Stop();

  // The controller accepts one request at most, and it runs the callback one
  // time for an accepted request.
  EXPECT_LE(accepted_requests, 1);
  EXPECT_EQ(accepted_requests, abort_count.load());
}

TEST(SessionAbortControllerTest, RunsCallbackWithoutLock) {
  scoped_refptr<SessionAbortController> controller =
      base::MakeRefCounted<SessionAbortController>();
  bool nested_result = true;
  controller->SetAbortTransportCallback(base::BindLambdaForTesting([&]() {
    // This call takes the lock of the controller. Thus the test does not
    // complete if the controller runs the callback while it holds the lock.
    nested_result = controller->AbortRunningCommand();
  }));

  ScopedSessionCommand command(controller);
  EXPECT_TRUE(controller->AbortRunningCommand());
  EXPECT_FALSE(nested_result);
}

TEST(SessionAbortControllerTest, ScopedCommandAcceptsNullController) {
  ScopedSessionCommand command(nullptr);
}
