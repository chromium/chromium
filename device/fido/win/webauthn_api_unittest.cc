// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/win/webauthn_api.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread.h"
#include "device/fido/public/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {

// Regression test for a race where a thread calling `IsAvailable()` while
// another thread was still binding webauthn.dll observed the API as bound but
// with an uninitialized version, and wrongly concluded it was unavailable.
TEST(WinWebAuthnApiTest, IsAvailableWaitsForConcurrentBind) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kWebAuthUseNativeWinApi);

  if (!WinWebAuthnApi::CreateForTesting(base::RepeatingClosure(),
                                        base::RepeatingClosure())
           ->IsAvailable()) {
    GTEST_SKIP() << "webauthn.dll is not available on this machine";
  }

  base::WaitableEvent in_bind_window;
  base::WaitableEvent release_bind;
  base::WaitableEvent before_bind_lock;
  base::WaitableEvent caller_done;
  bool available = false;
  auto api = WinWebAuthnApi::CreateForTesting(
      base::BindRepeating(&base::WaitableEvent::Signal,
                          base::Unretained(&before_bind_lock)),
      base::BindRepeating(
          [](base::WaitableEvent* in_bind_window,
             base::WaitableEvent* release_bind) {
            in_bind_window->Signal();
            release_bind->Wait();
          },
          &in_bind_window, &release_bind));

  base::Thread binder("binder");
  base::Thread caller("caller");
  ASSERT_TRUE(binder.Start());
  ASSERT_TRUE(caller.Start());
  base::ScopedClosureRunner stop_threads(base::BindOnce(
      [](base::WaitableEvent* release_bind, base::Thread* binder,
         base::Thread* caller) {
        release_bind->Signal();
        binder->Stop();
        caller->Stop();
      },
      &release_bind, &binder, &caller));

  // The first thread starts binding and stalls just before the API version is
  // read.
  binder.task_runner()->PostTask(
      FROM_HERE, base::BindOnce([](WinWebAuthnApi* api) { api->IsAvailable(); },
                                api.get()));
  ASSERT_TRUE(in_bind_window.TimedWait(TestTimeouts::action_timeout()));

  // Discard the first thread's signal before starting the second caller.
  before_bind_lock.Reset();

  // A second thread asks whether the API is available mid-bind.
  caller.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](WinWebAuthnApi* api, bool* available, base::WaitableEvent* done) {
            *available = api->IsAvailable();
            done->Signal();
          },
          api.get(), &available, &caller_done));

  ASSERT_TRUE(before_bind_lock.TimedWait(TestTimeouts::action_timeout()));
  EXPECT_FALSE(caller_done.IsSignaled());
  release_bind.Signal();
  ASSERT_TRUE(caller_done.TimedWait(TestTimeouts::action_timeout()));
  stop_threads.RunAndReset();

  EXPECT_TRUE(available);
}

}  // namespace device
