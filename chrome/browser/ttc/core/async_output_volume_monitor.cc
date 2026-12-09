// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/async_output_volume_monitor.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"

namespace ttc {

class AsyncOutputVolumeMonitor::Holder {
 public:
  Holder(BackendFactory factory, StateCallback on_state)
      : backend_(std::move(factory).Run(std::move(on_state))) {}
  Holder(const Holder&) = delete;
  Holder& operator=(const Holder&) = delete;
  ~Holder() = default;

 private:
  std::unique_ptr<Backend> backend_;
};

AsyncOutputVolumeMonitor::AsyncOutputVolumeMonitor(
    StateChangedCallback callback,
    BackendFactory backend_factory)
    : callback_(std::move(callback)) {
  auto worker_runner = base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE});
  StateCallback on_state = base::BindPostTaskToCurrentDefault(
      base::BindRepeating(&AsyncOutputVolumeMonitor::OnStateUpdated,
                          weak_factory_.GetWeakPtr()));
  holder_.emplace(std::move(worker_runner), std::move(backend_factory),
                  std::move(on_state));
}

AsyncOutputVolumeMonitor::~AsyncOutputVolumeMonitor() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_factory_.InvalidateWeakPtrs();
}

std::optional<OutputVolumeState> AsyncOutputVolumeMonitor::GetState() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return last_state_;
}

void AsyncOutputVolumeMonitor::OnStateUpdated(
    std::optional<OutputVolumeState> state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!state) {
    last_state_ = std::nullopt;
    return;
  }
  if (state == last_state_) {
    return;
  }
  last_state_ = state;
  callback_.Run(*state);
}

}  // namespace ttc
