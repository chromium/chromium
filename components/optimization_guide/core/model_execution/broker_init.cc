// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/broker_init.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"

namespace optimization_guide {

namespace {

constexpr char kConsumerWaitLatencyHistogram[] =
    "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency";

}  // namespace

BrokerInit::BrokerInit() = default;
BrokerInit::~BrokerInit() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void BrokerInit::QueueTask(TaskCallback task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_complete() && !flush_scheduled_) {
    std::move(task).Run(*capabilities_);
    return;
  }
  tasks_.push_back(std::move(task));
}

void BrokerInit::QueueConsumerTask(TaskCallback task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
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
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_complete()) {
    return;
  }
  if (consumer_wait_timer_.has_value()) {
    base::UmaHistogramLongTimes100(kConsumerWaitLatencyHistogram,
                                   consumer_wait_timer_->Elapsed());
  }
  capabilities_ = capabilities;
  if (!tasks_.empty()) {
    flush_scheduled_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&BrokerInit::FlushTasks,
                                  weak_ptr_factory_.GetWeakPtr()));
  }
}

void BrokerInit::FlushTasks() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const on_device_model::Capabilities capabilities = *capabilities_;
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  while (weak_this && !tasks_.empty()) {
    TaskCallback task = std::move(tasks_.front());
    tasks_.pop_front();
    std::move(task).Run(capabilities);
  }
  if (weak_this) {
    flush_scheduled_ = false;
    tasks_.shrink_to_fit();
  }
}

}  // namespace optimization_guide
