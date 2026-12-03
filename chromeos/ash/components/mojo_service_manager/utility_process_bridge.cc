// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/mojo_service_manager/utility_process_bridge.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/fixed_flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "chromeos/ash/components/mojo_service_manager/connection.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/unique_receiver_set.h"
#include "third_party/cros_system_api/mojo/service_constants.h"

namespace ash::mojo_service_manager {

namespace mojom = chromeos::mojo_service_manager::mojom;

namespace {

constexpr std::string_view kVideoCaptureService =
    "video_capture.mojom.VideoCaptureService";

// The service manager sees calls forwarded by the bridge as calls from the
// browser process. So each utility process may only use the services listed
// below, as (utility service name, mojo service name) pairs. Calls for other
// services terminate the utility process. Update these lists when a utility
// process starts using a new service, e.g. in media/capture/video/chromeos/
// for video capture.
using UtilityAndServiceName = std::pair<std::string_view, std::string_view>;

// Services that a utility process may register.
constexpr auto kAllowedRegisterServices =
    base::MakeFixedFlatSet<UtilityAndServiceName>({
        {kVideoCaptureService,
         chromeos::mojo_services::kVideoCaptureDeviceInfoMonitor},
    });

// Services that a utility process may request. Like the service manager, the
// bridge uses the same list for Query and for service events.
constexpr auto kAllowedRequestServices =
    base::MakeFixedFlatSet<UtilityAndServiceName>({
        {kVideoCaptureService, chromeos::mojo_services::kCrosCameraService},
        {kVideoCaptureService, chromeos::mojo_services::kCrosDocumentScanner},
        {kVideoCaptureService,
         chromeos::mojo_services::kCrosSystemEventMonitor},
    });

// Forwards service events to an observer of a utility process, but drops the
// events of services that the utility process may not request.
class ServiceObserverFilter : public mojom::ServiceObserver {
 public:
  ServiceObserverFilter(std::string utility_service_name,
                        mojo::PendingRemote<mojom::ServiceObserver> observer)
      : utility_service_name_(std::move(utility_service_name)),
        observer_(std::move(observer)) {}
  ServiceObserverFilter(const ServiceObserverFilter&) = delete;
  ServiceObserverFilter& operator=(const ServiceObserverFilter&) = delete;
  ~ServiceObserverFilter() override = default;

  // Runs `handler` when the utility process closes its observer.
  void set_disconnect_handler(base::OnceClosure handler) {
    observer_.set_disconnect_handler(std::move(handler));
  }

  // mojom::ServiceObserver:
  void OnServiceEvent(mojom::ServiceEventPtr event) override {
    if (kAllowedRequestServices.contains(UtilityAndServiceName(
            utility_service_name_, event->service_name))) {
      observer_->OnServiceEvent(std::move(event));
    }
  }

 private:
  const std::string utility_service_name_;
  mojo::Remote<mojom::ServiceObserver> observer_;
};

class UtilityProcessBridge
    : chromeos::mojo_service_manager::mojom::ServiceManager {
 public:
  UtilityProcessBridge(const UtilityProcessBridge&) = delete;
  UtilityProcessBridge& operator=(const UtilityProcessBridge&) = delete;

  void Register(const std::string& service_name,
                mojo::PendingRemote<
                    chromeos::mojo_service_manager::mojom::ServiceProvider>
                    service_provider) override {
    // Copied because ReportBadMessage() destroys the context.
    const std::string utility_service_name = receivers_.current_context();
    if (!kAllowedRegisterServices.contains(
            UtilityAndServiceName(utility_service_name, service_name))) {
      receivers_.ReportBadMessage(
          base::StrCat({utility_service_name, " is not allowed to register ",
                        service_name}));
      return;
    }
    GetServiceManagerProxy()->Register(service_name,
                                       std::move(service_provider));
  }

  void Request(const std::string& service_name,
               std::optional<base::TimeDelta> timeout,
               mojo::ScopedMessagePipeHandle receiver) override {
    const std::string utility_service_name = receivers_.current_context();
    if (!kAllowedRequestServices.contains(
            UtilityAndServiceName(utility_service_name, service_name))) {
      receivers_.ReportBadMessage(base::StrCat(
          {utility_service_name, " is not allowed to request ", service_name}));
      return;
    }
    GetServiceManagerProxy()->Request(service_name, std::move(timeout),
                                      std::move(receiver));
  }

  using QueryCallback =
      chromeos::mojo_service_manager::mojom::ServiceManager::QueryCallback;

  void Query(const std::string& service_name, QueryCallback callback) override {
    const std::string utility_service_name = receivers_.current_context();
    if (!kAllowedRequestServices.contains(
            UtilityAndServiceName(utility_service_name, service_name))) {
      receivers_.ReportBadMessage(base::StrCat(
          {utility_service_name, " is not allowed to query ", service_name}));
      return;
    }
    GetServiceManagerProxy()->Query(service_name, std::move(callback));
  }

  // The service manager would send the observer the events of all services
  // that the browser process may request, so pass it a filter instead.
  void AddServiceObserver(
      mojo::PendingRemote<
          chromeos::mojo_service_manager::mojom::ServiceObserver> observer)
      override {
    auto filter = std::make_unique<ServiceObserverFilter>(
        receivers_.current_context(), std::move(observer));
    ServiceObserverFilter* filter_ptr = filter.get();
    mojo::PendingRemote<mojom::ServiceObserver> filter_remote;
    mojo::ReceiverId filter_id = observer_filters_.Add(
        std::move(filter), filter_remote.InitWithNewPipeAndPassReceiver());
    // Remove the filter when the utility process closes its observer.
    // Unretained is safe because the bridge owns the filter.
    filter_ptr->set_disconnect_handler(
        base::BindOnce(&UtilityProcessBridge::RemoveObserverFilter,
                       base::Unretained(this), filter_id));
    GetServiceManagerProxy()->AddServiceObserver(std::move(filter_remote));
  }

  void BindReceiver(const std::string& utility_service_name,
                    mojo::PendingReceiver<
                        chromeos::mojo_service_manager::mojom::ServiceManager>
                        pending_receiver) {
    CHECK(allowed_services_.contains(utility_service_name));
    receivers_.Add(this, std::move(pending_receiver), utility_service_name);
  }

  static UtilityProcessBridge* GetInstance() {
    static base::NoDestructor<UtilityProcessBridge> instance;
    return instance.get();
  }

 private:
  friend base::NoDestructor<UtilityProcessBridge>;

  UtilityProcessBridge() = default;
  ~UtilityProcessBridge() override = default;

  void RemoveObserverFilter(mojo::ReceiverId filter_id) {
    observer_filters_.Remove(filter_id);
  }

  static constexpr auto allowed_services_ =
      base::MakeFixedFlatSet<std::string_view>({
          kVideoCaptureService,
      });
  // Each receiver's context is the service name of its utility process.
  mojo::ReceiverSet<chromeos::mojo_service_manager::mojom::ServiceManager,
                    std::string>
      receivers_;
  // Filters between the service manager and the observers of utility
  // processes. A filter is removed when either side closes.
  mojo::UniqueReceiverSet<mojom::ServiceObserver> observer_filters_;
};

}  // namespace

void EstablishUtilityProcessBridge(
    const std::string& utility_service_name,
    mojo::PendingReceiver<mojom::ServiceManager> pending_receiver) {
  UtilityProcessBridge::GetInstance()->BindReceiver(
      utility_service_name, std::move(pending_receiver));
}

}  // namespace ash::mojo_service_manager
