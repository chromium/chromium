// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_SCREEN_AI_SCREEN_AI_SERVICE_HANDLER_BASE_H_
#define COMPONENTS_ACCESSIBILITY_SCREEN_AI_SCREEN_AI_SERVICE_HANDLER_BASE_H_

#include <stdint.h>

#include <optional>
#include <set>
#include <string_view>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process_handle.h"
#include "base/time/time.h"
#include "components/accessibility/screen_ai/resource_monitor.h"
#include "components/keyed_service/core/keyed_service.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/screen_ai/public/mojom/screen_ai_factory.mojom.h"

namespace base {
class Process;
}

namespace screen_ai {

class ComponentFiles;
class ScreenAILibraryProvider;

using ServiceStateCallback = base::OnceCallback<void(bool)>;

// Base class for ScreenAI service management. The service handlers are keyed
// services, one per profile.
class ScreenAIServiceHandlerBase
    : public KeyedService,
      public screen_ai::mojom::ScreenAIServiceShutdownHandler {
 public:
  ScreenAIServiceHandlerBase(const ScreenAIServiceHandlerBase&) = delete;
  ScreenAIServiceHandlerBase& operator=(const ScreenAIServiceHandlerBase&) =
      delete;
  ~ScreenAIServiceHandlerBase() override;

  // Static method to return suggested wait time before next reconnect attempt.
  static base::TimeDelta SuggestedWaitTimeBeforeReAttempt(
      uint32_t reattempt_number);

  // Schedules library download and initializes the service if needed, and
  // calls `callback` with initialization result when service is ready or
  // failed to initialize.
  void GetServiceStateAsync(ServiceStateCallback callback);

  // screen_ai::mojom::ScreenAIServiceShutdownHandler::
  void ShuttingDownOnIdle() override;

  // Returns true if the connection for the service is bound.
  bool IsConnectionBoundForTesting();

  // Returns true if sandboxed process is running.
  bool IsProcessRunningForTesting();

  // Returns the monitor of the service process, or null if the service is not
  // running or if its process could not be found.
  ResourceMonitor* GetResourceMonitorForTesting() {
    return resource_monitor_.get();
  }

 protected:
  // Only the service handlers can create this class, as it is allowed to load
  // the library before the sandbox is set up. `library_provider` must not be
  // null and must outlive this object.
  explicit ScreenAIServiceHandlerBase(
      ScreenAILibraryProvider* library_provider);

  std::string GetMetricFullName(std::string_view metric_name) const;

  // Initialzies the service if it's not already done.
  void InitializeServiceIfNeeded();

  mojo::Remote<mojom::ScreenAIServiceFactory>& screen_ai_service_factory() {
    return screen_ai_service_factory_;
  }

 private:
  friend class ScreenAIServiceShutdownHandlerTest;

  bool GetAndRecordSuspendedState();
  void ResetSuspend() { shutdown_handler_data_.suspended = false; }

  // Launches and initializes the service if it is not already running. When
  // `record_request` is true and the service is enabled, records the outcome in
  // `Accessibility.ScreenAI.Service.RequestResult` unless the connection is
  // already bound.
  void InitializeServiceIfNeededInternal(bool record_request);

  // Launches the service if it's not already launched.
  void LaunchIfNotRunning();

  // Called after service is launched.
  void OnServiceLaunched(const base::Process& process);

  // Creates resource monitor to track memory load of the service process,
  // which has the id `pid`.
  void CreateResourceMonitor(base::ProcessId pid);

  // True if service is already initialized, false if it is disabled, and
  // nullopt if not known.
  std::optional<bool> GetServiceState();

  // Calls back all pendnding service state requests.
  void CallPendingStatusRequests(bool successful);

  // Called when ScreenAI service factory is disconnected.
  void OnScreenAIServiceDisconnected();

  // Called by the library provider when it knows if the library is available.
  void OnLibraryAvailabilityChanged(bool available);

  // Called when the model files of the service are loaded. Asks the service
  // factory to initialize the service with them.
  void OnModelFilesLoaded(base::TimeTicks request_start_time,
                          mojo::GenericPendingReceiver service_receiver,
                          std::unique_ptr<ComponentFiles> component_files);

  // Callback from Screen AI service with library load result.
  void SetLibraryLoadState(base::TimeTicks request_start_time, bool successful);

  // Returns the service name.
  virtual std::string GetServiceName() const = 0;

  // Returns the name of the file in the component folder that lists the model
  // files of the service.
  virtual base::FilePath GetFilesListFileName() const = 0;

  virtual bool IsConnectionBound() const = 0;
  virtual bool IsServiceEnabled() const = 0;

  // Binds the connection to the service and returns its other end, which
  // `InitializeService()` gives to the service.
  virtual mojo::GenericPendingReceiver BindConnection() = 0;
  virtual void ResetConnection() = 0;

  // Asks the service factory to initialize the service with the library and
  // its model files, and to bind `service_receiver`. `callback` gets the
  // result.
  virtual void InitializeService(
      const base::FilePath& library_binary_path,
      base::flat_map<base::FilePath, base::File> model_files,
      mojo::GenericPendingReceiver service_receiver,
      base::OnceCallback<void(bool)> callback) = 0;

  // Gives access to the library. Not owned: the provider must outlive this
  // object. In production it is a singleton that is never destroyed.
  const raw_ptr<ScreenAILibraryProvider> library_provider_;

  // Pending requests to receive service state for each service type.
  std::vector<ServiceStateCallback> pending_state_requests_;

  std::unique_ptr<ResourceMonitor> resource_monitor_;
  struct ShutdownHandlerData {
    bool shutdown_message_received = false;
    bool suspended = false;
    int crash_count = 0;
  } shutdown_handler_data_;

  base::TimeTicks service_start_time_;

  mojo::Receiver<screen_ai::mojom::ScreenAIServiceShutdownHandler>
      screen_ai_service_shutdown_handler_;

  mojo::Remote<mojom::ScreenAIServiceFactory> screen_ai_service_factory_;

  // True from the time the library provider is asked for the library until it
  // answers.
  bool waiting_for_library_ = false;

  // Keeps the request to the library provider alive while it is pending.
  base::CallbackListSubscription library_subscription_;

  base::WeakPtrFactory<ScreenAIServiceHandlerBase> weak_ptr_factory_{this};
};

class ComponentFiles {
 public:
  explicit ComponentFiles(const base::FilePath& library_binary_path,
                          const base::FilePath& files_list_file_name);
  ComponentFiles(const ComponentFiles&) = delete;
  ComponentFiles& operator=(const ComponentFiles&) = delete;
  ~ComponentFiles();

  static std::unique_ptr<ComponentFiles> Load(
      const base::FilePath& library_binary_path,
      const base::FilePath& files_list_file_name);

  base::flat_map<base::FilePath, base::File> model_files_;
  base::FilePath library_binary_path_;
};

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_SCREEN_AI_SCREEN_AI_SERVICE_HANDLER_BASE_H_
