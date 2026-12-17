// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_FAKE_MODEL_BROKER_H_
#define CHROME_BROWSER_DICTATION_FAKE_MODEL_BROKER_H_

#include <string>
#include <vector>

#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/public/cpp/capabilities.h"

namespace dictation {

// Test double for `optimization_guide::mojom::ModelBroker` that captures
// subscriptions and asset requests and pushes availability updates to the
// bound `ModelSubscriber`.
class FakeModelBroker : public optimization_guide::mojom::ModelBroker {
 public:
  struct AssetRequest {
    std::string use_case;
    optimization_guide::mojom::AssetRequestPriority priority;
  };

  FakeModelBroker();
  FakeModelBroker(const FakeModelBroker&) = delete;
  FakeModelBroker& operator=(const FakeModelBroker&) = delete;
  ~FakeModelBroker() override;

  mojo::PendingRemote<optimization_guide::mojom::ModelBroker>
  BindAndPassRemote();

  // optimization_guide::mojom::ModelBroker:
  void Subscribe(optimization_guide::mojom::ModelSubscriptionOptionsPtr options,
                 mojo::PendingRemote<optimization_guide::mojom::ModelSubscriber>
                     subscriber) override;
  void GetConfig(optimization_guide::mojom::OnDeviceFeature feature,
                 GetConfigCallback callback) override;
  void CheckAvailability(const std::string& use_case,
                         const on_device_model::Capabilities& capabilities,
                         CheckAvailabilityCallback callback) override;
  void AddModelDownloadProgressObserver(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer)
      override;
  void RequestAssetsFor(
      const std::string& use_case,
      optimization_guide::mojom::AssetRequestPriority priority) override;

  bool WaitForSubscriber();
  bool WaitForDisconnect();
  void FlushForTesting();

  void SendAvailable();
  void SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason reason);
  void DisconnectSolution();

  const std::string& subscribed_use_case() const {
    return subscribed_use_case_;
  }
  const std::vector<AssetRequest>& asset_requests() const {
    return asset_requests_;
  }
  void ClearAssetRequests() { asset_requests_.clear(); }

 private:
  void OnDisconnect();

  mojo::Receiver<optimization_guide::mojom::ModelBroker> receiver_{this};
  mojo::Remote<optimization_guide::mojom::ModelSubscriber> subscriber_;
  mojo::PendingReceiver<optimization_guide::mojom::ModelSolution>
      solution_receiver_;
  std::string subscribed_use_case_;
  bool disconnected_ = false;
  std::vector<AssetRequest> asset_requests_;
};

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_FAKE_MODEL_BROKER_H_
