// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/service_client.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom-shared.h"

namespace on_device_model {

ServiceClient::ServiceClient(ServiceClient::LaunchFn launch_fn)
    : launch_fn_(launch_fn), weak_ptr_factory_(this) {}
ServiceClient::~ServiceClient() = default;

base::CallbackListSubscription ServiceClient::AddOnDisconnectCallback(
    OnDisconnectFn on_disconnect_fn) {
  return on_disconnect_callbacks_.Add(std::move(on_disconnect_fn));
}

ServiceClient::Remote& ServiceClient::Get() {
  if (!remote_) {
    last_disconnect_reason_ = ServiceDisconnectReason::kUnspecified;
    launch_fn_.Run(remote_.BindNewPipeAndPassReceiver());
    remote_.set_disconnect_with_reason_handler(
        base::BindOnce(&ServiceClient::OnDisconnect, base::Unretained(this)));
    remote_.reset_on_idle_timeout(base::TimeDelta());
  }
  return remote_;
}

void ServiceClient::OnDisconnect(uint32_t custom_reason,
                                 const std::string& description) {
  remote_.reset();
  LOG(ERROR) << "Unexpected on_device_model service disconnect; reason: "
             << custom_reason << ", description: " << description;
  switch (custom_reason) {
    case static_cast<uint32_t>(ServiceDisconnectReason::kGpuBlocked):
      last_disconnect_reason_ = ServiceDisconnectReason::kGpuBlocked;
      break;
    case static_cast<uint32_t>(ServiceDisconnectReason::kFailedToLoadLibrary):
      last_disconnect_reason_ = ServiceDisconnectReason::kFailedToLoadLibrary;
      break;
    case static_cast<uint32_t>(ServiceDisconnectReason::kGpuBlockedCpuAdapter):
      last_disconnect_reason_ = ServiceDisconnectReason::kGpuBlockedCpuAdapter;
      break;
    case static_cast<uint32_t>(ServiceDisconnectReason::kGpuConfigError):
      last_disconnect_reason_ = ServiceDisconnectReason::kGpuConfigError;
      break;
    default:
      last_disconnect_reason_ = ServiceDisconnectReason::kUnspecified;
      break;
  }
  const ServiceDisconnectReason reason = last_disconnect_reason_;
  on_disconnect_callbacks_.Notify(reason);
}

void ServiceClient::AddPendingUsage() {
  if (pending_uses_ == 0) {
    // Start the service if necessary, and set a longer timeout to keep it
    // alive while waiting for the usage.
    Get().reset_on_idle_timeout(base::Minutes(1));
  }
  pending_uses_++;
}

void ServiceClient::RemovePendingUsage() {
  pending_uses_--;
  if (pending_uses_ == 0 && remote_) {
    remote_.reset_on_idle_timeout(base::TimeDelta());
  }
}

}  // namespace on_device_model
