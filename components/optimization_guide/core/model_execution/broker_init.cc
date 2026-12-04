// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/broker_init.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"

namespace optimization_guide {

namespace {

constexpr char kConsumerWaitLatencyHistogram[] =
    "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency";

}  // namespace

BrokerInit::BrokerInit() = default;
BrokerInit::~BrokerInit() = default;

void BrokerInit::QueueTask(TaskCallback task) {
  if (is_complete()) {
    std::move(task).Run(*capabilities_);
    return;
  }
  tasks_.push_back(std::move(task));
}

void BrokerInit::QueueConsumerTask(TaskCallback task) {
  if (!consumer_wait_timer_.has_value()) {
    consumer_wait_timer_.emplace();
    if (is_complete()) {
      base::UmaHistogramLongTimes100(kConsumerWaitLatencyHistogram,
                                     base::Seconds(0));
    }
  }
  QueueTask(std::move(task));
}

void BrokerInit::Complete(on_device_model::Capabilities capabilities) {
  if (is_complete()) {
    return;
  }
  if (consumer_wait_timer_.has_value()) {
    base::UmaHistogramLongTimes100(kConsumerWaitLatencyHistogram,
                                   consumer_wait_timer_->Elapsed());
  }
  capabilities_ = capabilities;
  for (auto& task : std::exchange(tasks_, {})) {
    std::move(task).Run(capabilities);
  }
}

}  // namespace optimization_guide
