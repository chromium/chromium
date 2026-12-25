// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_DBUS_COMMON_BLOCKING_METHOD_CALLER_H_
#define CHROMEOS_DBUS_COMMON_BLOCKING_METHOD_CALLER_H_

#include <memory>

#include "base/component_export.h"
#include "base/types/expected.h"

namespace dbus {

class Error;
class MethodCall;
class ObjectProxy;
class Response;

}  // namespace dbus

namespace chromeos {

// A utility class to call D-Bus methods in a synchronous (blocking) way.
// Note: Blocking the thread until it returns is not a good idea in most cases.
//       Avoid using this class as hard as you can.
class COMPONENT_EXPORT(CHROMEOS_DBUS_COMMON) BlockingMethodCaller {
 public:
  BlockingMethodCaller() = delete;

  // Calls `method_call` on `proxy` and blocks until it returns. Returns early
  // with a valid `dbus::Error` if `AbortPendingCallsForShutdown()` has been
  // called, with `DBUS_ERROR_NO_REPLY` if the reply callback is dropped
  // without running (e.g. during `ObjectProxy::Detach()`), or with an invalid
  // `dbus::Error()` on pre-send failures such as connection failure or a call
  // starting after bus shutdown (matching
  // `ObjectProxy::CallMethodWithDBusThreadCallback()`). An aborted request may
  // still be delivered to and executed by the remote daemon (including
  // state-mutating remote calls).
  // `proxy` and `method_call` must be non-null and are not retained past
  // return. Must be called on the bus origin thread, and `proxy`'s bus must
  // have a dedicated D-Bus thread (`dbus::Bus::HasDBusThread()`).
  static base::expected<std::unique_ptr<dbus::Response>, dbus::Error>
  CallMethodAndBlock(dbus::ObjectProxy* proxy, dbus::MethodCall* method_call);

  // Unblocks any in-flight `CallMethodAndBlock()` calls and causes subsequent
  // calls to fail immediately during process shutdown. Thread-safe and
  // idempotent.
  static void AbortPendingCallsForShutdown();

  // Returns true after `AbortPendingCallsForShutdown()` has been called.
  // Thread-safe.
  static bool IsAbortedForShutdown();

  // Resets process-wide shutdown state for tests.
  static void ResetShutdownForTesting();
};

}  // namespace chromeos

#endif  // CHROMEOS_DBUS_COMMON_BLOCKING_METHOD_CALLER_H_
