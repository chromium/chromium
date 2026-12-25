// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/dbus/common/blocking_method_caller.h"

#include <dbus/dbus-protocol.h>

#include <memory>
#include <string>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "dbus/error.h"
#include "dbus/message.h"
#include "dbus/object_proxy.h"

namespace chromeos {

namespace {

constexpr char kErrorAbortedForShutdown[] =
    "org.chromium.Error.AbortedForShutdown";

// Process-wide synchronization state shared across `BlockingMethodCaller`
// caller threads, the D-Bus thread (via `PendingCallState`), and shutdown
// callers. `lock` guards `shutting_down` as well as each `PendingCallState`'s
// `status` and `result`; `cv` is broadcast under `lock` whenever
// `shutting_down` flips or any call completes or is cancelled.
struct BlockingCallSyncState {
  base::Lock lock;
  base::ConditionVariable cv{&lock};
  bool shutting_down GUARDED_BY(lock) = false;
};

BlockingCallSyncState& GetSyncState() {
  static base::NoDestructor<BlockingCallSyncState> state;
  return *state;
}

// Ref-counted per-call state shared between `CallMethodAndBlock()` and the
// D-Bus-thread reply/drop callbacks, so aborting early on shutdown never leaves
// a dangling pointer to the caller's stack. `status` and `result` are guarded
// by `GetSyncState().lock`.
struct PendingCallState : public base::RefCountedThreadSafe<PendingCallState> {
  enum class Status { kPending, kCompleted, kCancelled };

  Status status = Status::kPending;
  base::expected<std::unique_ptr<dbus::Response>, dbus::Error> result =
      base::unexpected(dbus::Error());

  void Complete(base::expected<std::unique_ptr<dbus::Response>, dbus::Error>
                    call_result) {
    BlockingCallSyncState& sync = GetSyncState();
    {
      base::AutoLock auto_lock(sync.lock);
      if (status != Status::kPending) {
        return;
      }
      result = std::move(call_result);
      status = Status::kCompleted;
      sync.cv.Broadcast();
    }
  }

  void Cancel() {
    BlockingCallSyncState& sync = GetSyncState();
    base::AutoLock auto_lock(sync.lock);
    if (status != Status::kPending) {
      return;
    }
    status = Status::kCancelled;
    sync.cv.Broadcast();
  }

  struct WaitOutcome {
    base::expected<std::unique_ptr<dbus::Response>, dbus::Error> result;
    const char* status_suffix = "";
  };

  // Waits until this call completes, is cancelled, or shutdown starts, and
  // returns the resolved result together with a log suffix for slow calls.
  WaitOutcome WaitAndTakeResult() {
    BlockingCallSyncState& sync = GetSyncState();
    base::AutoLock auto_lock(sync.lock);
    while (status == Status::kPending && !sync.shutting_down) {
      sync.cv.Wait();
    }
    if (status == Status::kCompleted) {
      return {std::move(result), ""};
    }
    if (sync.shutting_down) {
      // Mark cancelled so any late reply discards its `Response` on the D-Bus
      // thread instead of storing it in `result`.
      status = Status::kCancelled;
      return {base::unexpected(dbus::Error(kErrorAbortedForShutdown,
                                           "Aborted for shutdown")),
              " (aborted for shutdown)"};
    }
    return {base::unexpected(dbus::Error(DBUS_ERROR_NO_REPLY,
                                         "Call cancelled before reply")),
            " (cancelled before reply)"};
  }

 private:
  friend class base::RefCountedThreadSafe<PendingCallState>;
  ~PendingCallState() = default;
};

}  // namespace

// static
base::expected<std::unique_ptr<dbus::Response>, dbus::Error>
BlockingMethodCaller::CallMethodAndBlock(dbus::ObjectProxy* proxy,
                                         dbus::MethodCall* method_call) {
  CHECK(proxy);
  CHECK(method_call);
  if (IsAbortedForShutdown()) {
    return base::unexpected(
        dbus::Error(kErrorAbortedForShutdown, "Aborted for shutdown"));
  }

  // Snapshot header fields before passing `method_call` to the D-Bus thread,
  // since libdbus `DBusMessage` is not thread-safe for concurrent reads.
  const std::string interface_name = method_call->GetInterface();
  const std::string member_name = method_call->GetMember();

  auto state = base::MakeRefCounted<PendingCallState>();
  // Wake the waiter even if the callback is dropped without running (e.g. if
  // `ObjectProxy::Detach()` cancels the pending call during shutdown).
  base::ScopedClosureRunner cancel_on_drop(
      base::BindOnce(&PendingCallState::Cancel, state));

  const base::ElapsedTimer elapsed;
  proxy->CallMethodWithDBusThreadCallback(
      method_call, dbus::ObjectProxy::TIMEOUT_USE_DEFAULT,
      base::BindOnce(
          [](scoped_refptr<PendingCallState> state,
             base::ScopedClosureRunner cancel_on_drop,
             base::expected<std::unique_ptr<dbus::Response>, dbus::Error>
                 result) {
            std::ignore = cancel_on_drop.Release();
            state->Complete(std::move(result));
          },
          state, std::move(cancel_on_drop)));

  // http://crbug.com/125360
  base::ScopedAllowBaseSyncPrimitivesOutsideBlockingScope allow_wait;
  PendingCallState::WaitOutcome outcome = state->WaitAndTakeResult();

  const base::TimeDelta duration = elapsed.Elapsed();
  LOG_IF(WARNING, duration >= base::Seconds(1))
      << "BlockingMethodCaller::CallMethodAndBlock() took "
      << duration.InMilliseconds() << " ms for " << interface_name << "."
      << member_name << outcome.status_suffix;
  return std::move(outcome.result);
}

// static
void BlockingMethodCaller::AbortPendingCallsForShutdown() {
  BlockingCallSyncState& sync = GetSyncState();
  base::AutoLock auto_lock(sync.lock);
  sync.shutting_down = true;
  sync.cv.Broadcast();
}

// static
bool BlockingMethodCaller::IsAbortedForShutdown() {
  BlockingCallSyncState& sync = GetSyncState();
  base::AutoLock auto_lock(sync.lock);
  return sync.shutting_down;
}

// static
void BlockingMethodCaller::ResetShutdownForTesting() {
  BlockingCallSyncState& sync = GetSyncState();
  base::AutoLock auto_lock(sync.lock);
  sync.shutting_down = false;
}

}  // namespace chromeos
