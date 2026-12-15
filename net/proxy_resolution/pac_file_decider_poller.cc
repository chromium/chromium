// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/pac_file_decider_poller.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "net/base/net_errors.h"
#include "net/proxy_resolution/configured_proxy_resolution_service.h"
#include "net/proxy_resolution/pac_file_data.h"
#include "net/proxy_resolution/pac_file_decider.h"
#include "net/proxy_resolution/proxy_config_with_annotation.h"

namespace net {

DefaultPacPollPolicy::DefaultPacPollPolicy() = default;

DefaultPacPollPolicy::~DefaultPacPollPolicy() = default;

ConfiguredProxyResolutionService::PacPollPolicy::Mode
DefaultPacPollPolicy::GetNextDelay(int initial_error,
                                   base::TimeDelta current_delay,
                                   base::TimeDelta* next_delay) const {
  if (initial_error != OK) {
    // Re-try policy for failures.
    constexpr int kDelay1Seconds = 8;
    constexpr int kDelay2Seconds = 32;
    constexpr int kDelay3Seconds = 2 * 60;       // 2 minutes
    constexpr int kDelay4Seconds = 4 * 60 * 60;  // 4 Hours

    // Initial poll.
    if (current_delay.is_negative()) {
      *next_delay = base::Seconds(kDelay1Seconds);
      return MODE_USE_TIMER;
    }
    switch (current_delay.InSeconds()) {
      case kDelay1Seconds:
        *next_delay = base::Seconds(kDelay2Seconds);
        return MODE_START_AFTER_ACTIVITY;
      case kDelay2Seconds:
        *next_delay = base::Seconds(kDelay3Seconds);
        return MODE_START_AFTER_ACTIVITY;
      default:
        *next_delay = base::Seconds(kDelay4Seconds);
        return MODE_START_AFTER_ACTIVITY;
    }
  }

  // Re-try policy for successes.
  *next_delay = base::Hours(12);
  return MODE_START_AFTER_ACTIVITY;
}

// static
const PacFileDeciderPoller::PacPollPolicy* PacFileDeciderPoller::poll_policy_ =
    nullptr;

PacFileDeciderPoller::PacFileDeciderPoller(
    ChangeCallback callback,
    const ProxyConfigWithAnnotation& config,
    bool proxy_resolver_expects_pac_bytes,
    PacFileFetcher* pac_file_fetcher,
    DhcpPacFileFetcher* dhcp_pac_file_fetcher,
    int init_net_error,
    const PacFileDataWithSource& init_script_data,
    NetLog* net_log)
    : change_callback_(std::move(callback)),
      config_(config),
      proxy_resolver_expects_pac_bytes_(proxy_resolver_expects_pac_bytes),
      pac_file_fetcher_(pac_file_fetcher),
      dhcp_pac_file_fetcher_(dhcp_pac_file_fetcher),
      last_error_(init_net_error),
      last_script_data_(init_script_data),
      last_poll_time_(base::TimeTicks::Now()),
      net_log_(net_log) {
  // Set the initial poll delay.
  next_poll_mode_ = GetPollPolicy().GetNextDelay(last_error_, base::Seconds(-1),
                                                 &next_poll_delay_);
  TryToStartNextPoll(false);
}

PacFileDeciderPoller::~PacFileDeciderPoller() = default;

void PacFileDeciderPoller::OnLazyPoll() {
  TryToStartNextPoll(true);
}

// static
const ConfiguredProxyResolutionService::PacPollPolicy*
PacFileDeciderPoller::SetPolicyForTesting(
    const ConfiguredProxyResolutionService::PacPollPolicy* policy) {
  CHECK_IS_TEST();
  const PacPollPolicy* prev = poll_policy_;
  poll_policy_ = policy;
  return prev;
}

const ConfiguredProxyResolutionService::PacPollPolicy&
PacFileDeciderPoller::GetPollPolicy() const {
  if (poll_policy_) {
    return *poll_policy_;
  }
  return default_poll_policy_;
}

void PacFileDeciderPoller::StartPollTimer() {
  DCHECK(!decider_.get());

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&PacFileDeciderPoller::DoPoll, weak_factory_.GetWeakPtr()),
      next_poll_delay_);
}

void PacFileDeciderPoller::TryToStartNextPoll(bool triggered_by_activity) {
  switch (next_poll_mode_) {
    case PacPollPolicy::MODE_USE_TIMER:
      if (!triggered_by_activity) {
        StartPollTimer();
      }
      break;

    case PacPollPolicy::MODE_START_AFTER_ACTIVITY:
      if (triggered_by_activity && !decider_.get()) {
        base::TimeDelta elapsed_time = base::TimeTicks::Now() - last_poll_time_;
        if (elapsed_time >= next_poll_delay_) {
          DoPoll();
        }
      }
      break;
  }
}

void PacFileDeciderPoller::DoPoll() {
  last_poll_time_ = base::TimeTicks::Now();

  // Start the PAC file decider to see if anything has changed.
  decider_ = std::make_unique<PacFileDecider>(pac_file_fetcher_,
                                              dhcp_pac_file_fetcher_, net_log_);
  decider_->set_quick_check_enabled(quick_check_enabled_);
  int result = decider_->Start(
      config_, base::TimeDelta(), proxy_resolver_expects_pac_bytes_,
      base::BindOnce(&PacFileDeciderPoller::OnPacFileDeciderCompleted,
                     base::Unretained(this)));

  if (result != ERR_IO_PENDING) {
    OnPacFileDeciderCompleted(result);
  }
}

void PacFileDeciderPoller::OnPacFileDeciderCompleted(int result) {
  if (HasScriptDataChanged(result, decider_->script_data())) {
    // Something has changed, we must notify the
    // ConfiguredProxyResolutionService so it can re-initialize its
    // ProxyResolver. Note that we post a notification task rather than
    // calling it directly -- this is done to avoid an ugly destruction
    // sequence, since `this` might be destroyed as a result of the
    // notification.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &PacFileDeciderPoller::NotifyProxyResolutionServiceOfChange,
            weak_factory_.GetWeakPtr(), result, decider_->script_data(),
            decider_->effective_config()));
    return;
  }

  decider_.reset();

  // Decide when the next poll should take place, and possibly start the
  // next timer.
  next_poll_mode_ = GetPollPolicy().GetNextDelay(last_error_, next_poll_delay_,
                                                 &next_poll_delay_);
  TryToStartNextPoll(false);
}

bool PacFileDeciderPoller::HasScriptDataChanged(
    int result,
    const PacFileDataWithSource& script_data) const {
  if (result != last_error_) {
    // Something changed -- it was failing before and now it succeeded, or
    // conversely it succeeded before and now it failed. Or it failed in
    // both cases, however the specific failure error codes differ.
    return true;
  }

  if (result != OK) {
    // If it failed last time and failed again with the same error code this
    // time, then nothing has actually changed.
    return false;
  }

  // Otherwise if it succeeded both this time and last time, we need to look
  // closer and see if we ended up downloading different content for the PAC
  // script.
  return !script_data.data->Equals(last_script_data_.data.get()) ||
         (script_data.from_auto_detect != last_script_data_.from_auto_detect);
}

void PacFileDeciderPoller::NotifyProxyResolutionServiceOfChange(
    int result,
    const PacFileDataWithSource& script_data,
    const ProxyConfigWithAnnotation& effective_config) {
  // Note that `this` may be deleted after calling into the
  // ConfiguredProxyResolutionService.
  change_callback_.Run(result, script_data, effective_config);
}

}  // namespace net
