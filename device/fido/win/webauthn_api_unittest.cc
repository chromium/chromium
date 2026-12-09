// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/win/webauthn_api.h"

#include <memory>
#include <string_view>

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

class WinWebAuthnApiBindingFailureTest : public testing::TestWithParam<bool> {};

TEST_P(WinWebAuthnApiBindingFailureTest, IsAvailableAfterPartialBindFailure) {
  const bool cache_binding_failures = GetParam();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureStates(
      {{kWebAuthUseNativeWinApi, true},
       {kWebAuthnWinApiCacheBindingFailures, cache_binding_failures}});

  if (!WinWebAuthnApi::CreateForTesting({}, {})->IsAvailable()) {
    GTEST_SKIP() << "webauthn.dll is not available on this machine";
  }

  bool fail_lookup = true;
  int failed_lookups = 0;
  auto api = WinWebAuthnApi::CreateForTesting(
      {}, {},
      base::BindRepeating(
          [](bool* fail_lookup, int* failed_lookups, HMODULE library,
             const char* name) -> FARPROC {
            if (*fail_lookup &&
                std::string_view(name) == "WebAuthNFreeAssertion") {
              ++*failed_lookups;
              return nullptr;
            }
            return GetProcAddress(library, name);
          },
          &fail_lookup, &failed_lookups));

  EXPECT_FALSE(api->IsAvailable());
  EXPECT_FALSE(api->IsAvailable());
  EXPECT_FALSE(api->IsAvailable());
  EXPECT_EQ(failed_lookups, cache_binding_failures ? 1 : 3);

  fail_lookup = false;
  EXPECT_EQ(api->IsAvailable(), !cache_binding_failures);
}

INSTANTIATE_TEST_SUITE_P(All,
                         WinWebAuthnApiBindingFailureTest,
                         testing::Bool());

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
