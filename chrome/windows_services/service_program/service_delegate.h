// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_WINDOWS_SERVICES_SERVICE_PROGRAM_SERVICE_DELEGATE_H_
#define CHROME_WINDOWS_SERVICES_SERVICE_PROGRAM_SERVICE_DELEGATE_H_

#include <stdint.h>
#include <wrl/client.h>

#include "base/containers/heap_array.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/types/expected.h"
#include "base/win/windows_types.h"
#include "chrome/windows_services/service_program/factory_and_clsid.h"

namespace base {

class CommandLine;

}  // namespace base

// A delegate interface for a Windows Service hosting a COM server.
class ServiceDelegate {
 public:
  virtual ~ServiceDelegate() = default;

  // This method is only called if `ServiceProgramMain` is used.
  // Returns the event category to use when logging to the Windows Event Log.
  virtual uint16_t GetLogEventCategory();

  // This method is only called if `ServiceProgramMain` is used.
  // Returns the event message to use when logging to the Windows Event Log.
  virtual uint32_t GetLogEventMessageId();

  // Performs any service-specific processing prior to registering the service's
  // COM classes. Called on the program's main thread. Implementations should:
  // * return `false` to rely on the `Service` to register/unregister COM
  //   classes (including calling `CreateClassFactories` and calling `PostRun`),
  //   and run a `RunLoop` on behalf of the `ServiceDelegate`.
  // * return `true` to have the `Service` delegate running the COM server to
  //   this instance's `Run` method, which may either manage COM class
  //   registration itself or invoke the `register_class_objects` callback
  //   passed to `Run`.
  virtual bool PreRun();

  // Only invoked by the `Service` if `PreRun` returns `true`. This method is
  // called by the `Service` to run the COM server. The service is stopped when
  // this method returns.
  // `on_service_stopping` may be called as early as possible when the delegate
  // begins a self-motivated shutdown sequence that performs work before
  // returning from `Run` (delegates that return immediately can skip it to
  // avoid delaying `SERVICE_STOPPED`). The delegate must either run or destroy
  // `on_service_stopping` before returning from `Run`.
  // `register_class_objects` may be invoked synchronously from `Run` (at most
  // once) to register the class factories returned by `CreateClassFactories()`.
  // Its `on_module_released` callback will be invoked on an arbitrary RPC
  // thread when the last reference to the process's WRL module is released
  // (after class objects have been unregistered), and may race with shutdown
  // (including running after `Run`, `PostRun`, or delegate destruction); it
  // must therefore not bind unretained pointers to `this` or `Run` locals.
  // When running as a Windows service with a non-null `on_module_released`,
  // the RPC thread waits for `SERVICE_STOPPED` to be reported before returning
  // to the COM client; a non-null `on_module_released` must therefore cause
  // `Run` to return.
  // Any class objects registered via `register_class_objects` are also
  // automatically unregistered when `Run` returns.
  virtual HRESULT Run(
      const base::CommandLine& command_line,
      base::OnceClosure on_service_stopping,
      base::FunctionRef<HRESULT(base::OnceClosure)> register_class_objects);

  // Returns the service's class factories and corresponding CLSIDs. Called on
  // the service's main thread when `PreRun` returns `false`, or when `Run`
  // invokes `register_class_objects`.
  virtual base::expected<base::HeapArray<FactoryAndClsid>, HRESULT>
  CreateClassFactories();

  // Allows the delegate to handle a `SERVICE_CONTROL_STOP` message. This method
  // is called from the service control dispatcher thread.
  virtual void OnServiceControlStop() {}

  // Called on the program's main thread, and can be used to perform any
  // service-specific processing after the service is done running, including
  // done with deregistering the service's COM classes.
  virtual void PostRun() {}

 protected:
  ServiceDelegate() = default;
};

#endif  // CHROME_WINDOWS_SERVICES_SERVICE_PROGRAM_SERVICE_DELEGATE_H_
