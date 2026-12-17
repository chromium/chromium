// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TRACING_WINDOWS_SYSTEM_TRACING_CLIENT_WIN_H_
#define CHROME_BROWSER_TRACING_WINDOWS_SYSTEM_TRACING_CLIENT_WIN_H_

#include <optional>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/process_handle.h"
#include "base/types/expected.h"
#include "base/win/windows_types.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom-forward.h"

// Refcounted browser-side client to the Windows elevated tracing service. See
// //chrome/windows_services/elevated_tracing_service for the service itself.
//
// Multiple browser subsystems share a single elevated COM session via
// `GetInstance()`. Mojo calls on `GetService()` are pipelined immediately
// without waiting for COM activation. When the last reference drops, the Mojo
// remote and COM session are torn down. On launch failure or disconnect, the
// failed generation is no longer returned by `GetInstance()` while keeping
// `GetService()` safely callable in a disconnected state.
//
// All methods, `GetInstance()`, and releasing the returned `scoped_refptr` must
// run on the same sequence (`BrowserThread::UI` in production).
class WindowsSystemTracingClient
    : public base::RefCounted<WindowsSystemTracingClient> {
 public:
  REQUIRE_ADOPTION_FOR_REFCOUNTED_TYPE();

  using LaunchResult = base::expected<base::ProcessId, HRESULT>;
  using LaunchCallback = base::OnceCallback<void(LaunchResult)>;

  // Returns the currently live or connecting client generation, or creates and
  // launches a new generation if none is active.
  static scoped_refptr<WindowsSystemTracingClient> GetInstance();

  WindowsSystemTracingClient(const WindowsSystemTracingClient&) = delete;
  WindowsSystemTracingClient& operator=(const WindowsSystemTracingClient&) =
      delete;

  // Returns the bound `ElevatedTracingService` interface. Calls made before
  // launch completes are pipelined; calls made after disconnect are dropped.
  virtual elevated_tracing_service::mojom::ElevatedTracingService&
  GetService() = 0;

  // Returns the launch outcome (the service's PID on success, or the
  // COM/invitation `HRESULT` on failure), or `std::nullopt` if launch is still
  // in flight.
  virtual std::optional<LaunchResult> GetLaunchResult() const = 0;

  // Runs `callback` asynchronously on the calling sequence once launch
  // completes with either the service's PID or the failure `HRESULT`.
  // Destroying the returned subscription cancels `callback`.
  [[nodiscard]] virtual base::CallbackListSubscription WaitForLaunch(
      LaunchCallback callback) = 0;

 protected:
  friend class base::RefCounted<WindowsSystemTracingClient>;

  WindowsSystemTracingClient() = default;
  virtual ~WindowsSystemTracingClient() = default;
};

#endif  // CHROME_BROWSER_TRACING_WINDOWS_SYSTEM_TRACING_CLIENT_WIN_H_
