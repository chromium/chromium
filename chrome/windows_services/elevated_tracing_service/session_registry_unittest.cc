// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/session_registry.h"

#include <windows.h>

#include <atomic>
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/process.h"
#include "base/process/process_handle.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/test_timeouts.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "chrome/windows_services/elevated_tracing_service/with_child_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace elevated_tracing_service {

namespace {

// Opens a real SYNCHRONIZE handle to the current process suitable for
// WaitForMultipleObjects() (unlike `base::Process::Current()`, which wraps a
// pseudo-handle even after `.Duplicate()`).
base::Process OpenCurrentProcess() {
  base::Process process =
      base::Process::OpenWithAccess(base::GetCurrentProcId(), SYNCHRONIZE);
  CHECK(process.IsValid());
  return process;
}

// Runs `SessionRegistry::WaitForShutdown()` on a dedicated thread and joins it
// cleanly on destruction.
class ScopedShutdownWaiter {
 public:
  explicit ScopedShutdownWaiter(
      scoped_refptr<SessionRegistry> registry,
      base::TimeDelta activation_timeout = base::TimeDelta::Max())
      : registry_(std::move(registry)),
        activation_timeout_(activation_timeout),
        thread_("SessionRegistryWaiter") {
    CHECK(thread_.Start());
    thread_.task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(&ScopedShutdownWaiter::RunWait, base::Unretained(this)));
  }

  ScopedShutdownWaiter(const ScopedShutdownWaiter&) = delete;
  ScopedShutdownWaiter& operator=(const ScopedShutdownWaiter&) = delete;

  ~ScopedShutdownWaiter() {
    registry_->RequestShutdown();
    thread_.Stop();
  }

  void Wait() { completed_.Wait(); }
  bool TimedWait(base::TimeDelta wait_delta) {
    return completed_.TimedWait(wait_delta);
  }

 private:
  void RunWait() {
    registry_->WaitForShutdown(activation_timeout_);
    completed_.Signal();
  }

  scoped_refptr<SessionRegistry> registry_;
  const base::TimeDelta activation_timeout_;
  base::Thread thread_;
  base::WaitableEvent completed_;
};

}  // namespace

using SessionRegistryTest = WithChildTest;

// Tests that at most one session may be registered over the lifetime of the
// registry and that destroying it initiates shutdown.
TEST_F(SessionRegistryTest, OnlyOneSessionPerLifetime) {
  auto registry = base::MakeRefCounted<SessionRegistry>();
  ScopedShutdownWaiter waiter(registry);

  auto child_process = SpawnChildWithEventHandles(kExitWhenSignaled);
  ASSERT_TRUE(child_process.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };
  WaitForChildStart();

  ASSERT_OK_AND_ASSIGN(
      auto session, registry->RegisterActiveSession(child_process.Duplicate()));
  EXPECT_FALSE(registry->IsStopping());

  // A second registration while active fails with kSessionInProgress.
  EXPECT_THAT(
      registry->RegisterActiveSession(child_process.Duplicate()),
      base::test::ErrorIs(SessionRegistry::RegisterError::kSessionInProgress));

  // Destroying the session initiates shutdown and unblocks `WaitForShutdown()`.
  session.reset();
  waiter.Wait();
  EXPECT_TRUE(registry->IsStopping());

  // Subsequent registrations are rejected with kStopping for the remainder of
  // the lifetime.
  EXPECT_THAT(registry->RegisterActiveSession(std::move(child_process)),
              base::test::ErrorIs(SessionRegistry::RegisterError::kStopping));
}

// Tests that termination of the active client process initiates shutdown even
// while the ScopedSession is still alive.
TEST_F(SessionRegistryTest, ClientTerminates) {
  auto registry = base::MakeRefCounted<SessionRegistry>();
  ScopedShutdownWaiter waiter(registry);

  auto child_process = SpawnChildWithEventHandles(kExitWhenSignaled);
  ASSERT_TRUE(child_process.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };
  WaitForChildStart();

  ASSERT_OK_AND_ASSIGN(
      auto session, registry->RegisterActiveSession(child_process.Duplicate()));

  // Terminate the child while `session` is still held.
  std::move(child_stopper).Invoke();
  ASSERT_EQ(::WaitForSingleObject(child_process.Handle(), INFINITE),
            WAIT_OBJECT_0);

  waiter.Wait();
  EXPECT_TRUE(registry->IsStopping());

  // Subsequent registrations are rejected with kStopping.
  EXPECT_THAT(registry->RegisterActiveSession(OpenCurrentProcess()),
              base::test::ErrorIs(SessionRegistry::RegisterError::kStopping));

  // Destroying the ScopedSession after shutdown is a safe no-op.
  session.reset();
}

// Tests that RequestShutdown() before any session is registered unblocks
// WaitForShutdown() and rejects later registrations.
TEST_F(SessionRegistryTest, RequestShutdownBeforeSession) {
  auto registry = base::MakeRefCounted<SessionRegistry>();
  ScopedShutdownWaiter waiter(registry);

  registry->RequestShutdown();
  waiter.Wait();
  EXPECT_TRUE(registry->IsStopping());

  EXPECT_THAT(registry->RegisterActiveSession(OpenCurrentProcess()),
              base::test::ErrorIs(SessionRegistry::RegisterError::kStopping));
}

// Tests that RequestShutdown() while a session is active unblocks
// WaitForShutdown() immediately without waiting for the client to exit.
TEST_F(SessionRegistryTest, RequestShutdownWhileSessionActive) {
  auto registry = base::MakeRefCounted<SessionRegistry>();
  ScopedShutdownWaiter waiter(registry);

  auto child_process = SpawnChildWithEventHandles(kExitWhenSignaled);
  ASSERT_TRUE(child_process.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };
  WaitForChildStart();

  ASSERT_OK_AND_ASSIGN(
      auto session, registry->RegisterActiveSession(child_process.Duplicate()));

  registry->RequestShutdown();
  waiter.Wait();
  EXPECT_EQ(::WaitForSingleObject(child_process.Handle(), 0),
            static_cast<DWORD>(WAIT_TIMEOUT));
}

// Tests that WaitForShutdown() returns immediately when a session is registered
// and destroyed before WaitForShutdown() starts.
TEST_F(SessionRegistryTest, SessionDestroyedBeforeWaitForShutdown) {
  auto registry = base::MakeRefCounted<SessionRegistry>();

  ASSERT_OK_AND_ASSIGN(auto session,
                       registry->RegisterActiveSession(OpenCurrentProcess()));
  session.reset();
  EXPECT_TRUE(registry->IsStopping());

  // Both `shutdown_event_` and `session_registered_event_` are signaled;
  // `WaitForShutdown()` must return immediately without waiting on the current
  // process.
  registry->WaitForShutdown(base::TimeDelta::Max());
}

// Tests that WaitForShutdown() returns promptly when registered with an
// already-exited client process handle.
TEST_F(SessionRegistryTest, AlreadyExitedClientProcess) {
  auto registry = base::MakeRefCounted<SessionRegistry>();

  auto child_process = SpawnChildWithEventHandles(kExitWhenSignaled);
  ASSERT_TRUE(child_process.IsValid());
  WaitForChildStart();
  SignalChildTermination();
  ASSERT_EQ(::WaitForSingleObject(child_process.Handle(), INFINITE),
            WAIT_OBJECT_0);

  ASSERT_OK_AND_ASSIGN(
      auto session, registry->RegisterActiveSession(std::move(child_process)));

  registry->WaitForShutdown(base::TimeDelta::Max());
  EXPECT_TRUE(registry->IsStopping());
}

// Tests that WaitForShutdown() times out and transitions to kStopping if no
// session is registered before the activation timeout elapses.
TEST_F(SessionRegistryTest, ActivationTimeoutExpires) {
  auto registry = base::MakeRefCounted<SessionRegistry>();

  registry->WaitForShutdown(base::Milliseconds(10));
  EXPECT_TRUE(registry->IsStopping());

  EXPECT_THAT(registry->RegisterActiveSession(OpenCurrentProcess()),
              base::test::ErrorIs(SessionRegistry::RegisterError::kStopping));
}

// Tests that a zero activation timeout immediately transitions to kStopping
// when no session has been registered.
TEST_F(SessionRegistryTest, ZeroActivationTimeoutWithoutSession) {
  auto registry = base::MakeRefCounted<SessionRegistry>();

  registry->WaitForShutdown(base::TimeDelta());
  EXPECT_TRUE(registry->IsStopping());

  EXPECT_THAT(registry->RegisterActiveSession(OpenCurrentProcess()),
              base::test::ErrorIs(SessionRegistry::RegisterError::kStopping));
}

// Tests that once a session has been registered, the activation timeout does
// not terminate the wait while the session and client process remain alive.
TEST_F(SessionRegistryTest, ActivationTimeoutIgnoredOnceSessionRegistered) {
  auto registry = base::MakeRefCounted<SessionRegistry>();

  auto child_process = SpawnChildWithEventHandles(kExitWhenSignaled);
  ASSERT_TRUE(child_process.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };
  WaitForChildStart();

  ASSERT_OK_AND_ASSIGN(
      auto session, registry->RegisterActiveSession(child_process.Duplicate()));

  ScopedShutdownWaiter waiter(registry, base::TimeDelta());
  EXPECT_FALSE(waiter.TimedWait(TestTimeouts::tiny_timeout()));
  EXPECT_FALSE(registry->IsStopping());

  session.reset();
  waiter.Wait();
  EXPECT_TRUE(registry->IsStopping());
}

// Tests that racing a zero activation timeout against RegisterActiveSession()
// resolves atomically: either registration fails with kStopping, or
// WaitForShutdown() honors the active session until it is destroyed.
TEST_F(SessionRegistryTest, ActivationTimeoutRacesWithRegistration) {
  base::Thread waiter_thread("SessionRegistryWaiter");
  ASSERT_TRUE(waiter_thread.Start());

  for (int i = 0; i < 100; ++i) {
    auto registry = base::MakeRefCounted<SessionRegistry>();
    base::Process client_process = OpenCurrentProcess();
    base::WaitableEvent waiter_ready;
    std::atomic<bool> start_race{false};
    base::WaitableEvent wait_completed;
    waiter_thread.task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](scoped_refptr<SessionRegistry> registry,
               base::WaitableEvent* waiter_ready, std::atomic<bool>* start_race,
               base::WaitableEvent* wait_completed) {
              waiter_ready->Signal();
              while (!start_race->load(std::memory_order_acquire)) {
                base::PlatformThread::YieldCurrentThread();
              }
              registry->WaitForShutdown(base::TimeDelta());
              wait_completed->Signal();
            },
            registry, base::Unretained(&waiter_ready),
            base::Unretained(&start_race), base::Unretained(&wait_completed)));

    waiter_ready.Wait();
    start_race.store(true, std::memory_order_release);
    auto session_or_error =
        registry->RegisterActiveSession(std::move(client_process));
    if (session_or_error.has_value()) {
      // Give the waiter thread a chance to finish its startup check if it
      // raced with registration; it must honor the active session rather than
      // shutting down.
      base::PlatformThread::YieldCurrentThread();
      EXPECT_FALSE(wait_completed.IsSignaled());
      EXPECT_FALSE(registry->IsStopping());
      session_or_error->reset();
    } else {
      EXPECT_EQ(session_or_error.error(),
                SessionRegistry::RegisterError::kStopping);
    }
    wait_completed.Wait();
    EXPECT_TRUE(registry->IsStopping());
  }
}

// Tests that ScopedSession retains a reference to SessionRegistry so it can be
// destroyed safely even after the caller drops its reference.
TEST_F(SessionRegistryTest, ScopedSessionOutlivesRegistryReference) {
  auto registry = base::MakeRefCounted<SessionRegistry>();

  auto child_process = SpawnChildWithEventHandles(kExitWhenSignaled);
  ASSERT_TRUE(child_process.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };
  WaitForChildStart();

  ASSERT_OK_AND_ASSIGN(
      auto session, registry->RegisterActiveSession(child_process.Duplicate()));

  registry.reset();
  session.reset();
}

}  // namespace elevated_tracing_service
