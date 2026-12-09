// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_ASYNC_OUTPUT_VOLUME_MONITOR_H_
#define CHROME_BROWSER_TTC_CORE_ASYNC_OUTPUT_VOLUME_MONITOR_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"

namespace ttc {

// Runs a blocking platform volume backend on a MayBlock() worker sequence and
// posts deduplicated state updates back to the creating sequence.
class AsyncOutputVolumeMonitor : public OutputVolumeMonitor {
 public:
  using StateCallback =
      base::RepeatingCallback<void(std::optional<OutputVolumeState>)>;

  // Constructed and destroyed exclusively on the monitor's worker sequence.
  // Implementations may invoke the `StateCallback` passed to `BackendFactory`
  // from any thread.
  class Backend {
   public:
    virtual ~Backend() = default;
  };

  using BackendFactory =
      base::OnceCallback<std::unique_ptr<Backend>(StateCallback)>;

  AsyncOutputVolumeMonitor(StateChangedCallback callback,
                           BackendFactory backend_factory);
  AsyncOutputVolumeMonitor(const AsyncOutputVolumeMonitor&) = delete;
  AsyncOutputVolumeMonitor& operator=(const AsyncOutputVolumeMonitor&) = delete;
  ~AsyncOutputVolumeMonitor() override;

  // OutputVolumeMonitor:
  std::optional<OutputVolumeState> GetState() const override;

 private:
  class Holder;

  void OnStateUpdated(std::optional<OutputVolumeState> state);

  SEQUENCE_CHECKER(sequence_checker_);
  const StateChangedCallback callback_;
  std::optional<OutputVolumeState> last_state_;
  base::SequenceBound<Holder> holder_;
  base::WeakPtrFactory<AsyncOutputVolumeMonitor> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_ASYNC_OUTPUT_VOLUME_MONITOR_H_
