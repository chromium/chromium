// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/fake_model_broker.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace dictation {

FakeModelBroker::FakeModelBroker() = default;
FakeModelBroker::~FakeModelBroker() = default;

mojo::PendingRemote<optimization_guide::mojom::ModelBroker>
FakeModelBroker::BindAndPassRemote() {
  receiver_.reset();
  subscriber_.reset();
  solution_receiver_.reset();
  disconnected_ = false;
  auto remote = receiver_.BindNewPipeAndPassRemote();
  receiver_.set_disconnect_handler(
      base::BindOnce(&FakeModelBroker::OnDisconnect, base::Unretained(this)));
  return remote;
}

void FakeModelBroker::Subscribe(
    optimization_guide::mojom::ModelSubscriptionOptionsPtr options,
    mojo::PendingRemote<optimization_guide::mojom::ModelSubscriber>
        subscriber) {
  subscribed_use_case_ = options->use_case;
  subscriber_.reset();
  subscriber_.Bind(std::move(subscriber));
}

void FakeModelBroker::GetConfig(
    optimization_guide::mojom::OnDeviceFeature feature,
    GetConfigCallback callback) {}

void FakeModelBroker::CheckAvailability(
    const std::string& use_case,
    const on_device_model::Capabilities& capabilities,
    CheckAvailabilityCallback callback) {}

void FakeModelBroker::AddModelDownloadProgressObserver(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {}

void FakeModelBroker::RequestAssetsFor(
    const std::string& use_case,
    optimization_guide::mojom::AssetRequestPriority priority) {
  asset_requests_.push_back(AssetRequest{use_case, priority});
}

bool FakeModelBroker::WaitForSubscriber() {
  return base::test::RunUntil([this]() { return subscriber_.is_bound(); });
}

bool FakeModelBroker::WaitForDisconnect() {
  return base::test::RunUntil([this]() { return disconnected_; });
}

void FakeModelBroker::FlushForTesting() {
  if (receiver_.is_bound()) {
    receiver_.FlushForTesting();
  }
}

void FakeModelBroker::SendAvailable() {
  ASSERT_TRUE(WaitForSubscriber());
  auto config = optimization_guide::mojom::ModelSolutionConfig::New();
  config->feature_config = mojo_base::ProtoWrapper(
      optimization_guide::proto::OnDeviceModelExecutionFeatureConfig{});
  config->model_versions = mojo_base::ProtoWrapper(
      optimization_guide::proto::OnDeviceModelVersions{});
  mojo::PendingRemote<optimization_guide::mojom::ModelSolution> solution_remote;
  solution_receiver_ = solution_remote.InitWithNewPipeAndPassReceiver();
  subscriber_->Available(std::move(config), std::move(solution_remote));
  subscriber_.FlushForTesting();
}

void FakeModelBroker::SendUnavailable(
    optimization_guide::mojom::ModelUnavailableReason reason) {
  ASSERT_TRUE(WaitForSubscriber());
  subscriber_->Unavailable(optimization_guide::mojom::ModelUnavailableInfo::New(
      reason, std::nullopt));
  subscriber_.FlushForTesting();
}

void FakeModelBroker::DisconnectSolution() {
  solution_receiver_.reset();
}

void FakeModelBroker::OnDisconnect() {
  disconnected_ = true;
  receiver_.reset();
}

}  // namespace dictation
