// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/network_name_cache.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/pass_key.h"
#include "net/base/network_interfaces.h"

namespace policy {

namespace {

std::string QueryNetworkName(NetworkNameCache::Provider provider) {
  base::ElapsedTimer timer;
  std::string network_name = std::move(provider).Run();
  base::UmaHistogramMediumTimes("Enterprise.NetworkNameCache.QueryDuration",
                                timer.Elapsed());
  base::UmaHistogramBoolean("Enterprise.NetworkNameCache.QueryResult",
                            !network_name.empty());
  return network_name;
}

}  // namespace

// static
std::unique_ptr<NetworkNameCache> NetworkNameCache::CreateForTesting(
    Provider provider) {
  return base::WrapUnique(new NetworkNameCache(std::move(provider)));
}

NetworkNameCache::NetworkNameCache(base::PassKey<BrowserPolicyConnector>)
    : NetworkNameCache(base::BindRepeating(&net::GetWifiSSID)) {}

NetworkNameCache::NetworkNameCache(Provider provider)
    : provider_(std::move(provider)),
      task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN})) {
  CHECK(provider_);
  net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
}

NetworkNameCache::~NetworkNameCache() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
}

std::string NetworkNameCache::GetNetworkName() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!requested_) {
    requested_ = true;
    Refresh();
  }
  base::UmaHistogramBoolean("Enterprise.NetworkNameCache.HasValueOnRead",
                            !network_name_.empty());
  return network_name_;
}

void NetworkNameCache::WaitForRefresh(base::TimeDelta timeout,
                                      base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!requested_) {
    requested_ = true;
    Refresh();
  }
  if (!refresh_in_progress_) {
    base::UmaHistogramEnumeration("Enterprise.NetworkNameCache.WaitOutcome",
                                  WaitOutcome::kAlreadyCompleted);
    std::move(callback).Run();
    return;
  }

  const base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeTicks deadline = refresh_started_at_ + timeout;
  if (timeout <= base::TimeDelta() || now >= deadline) {
    // Only expire this caller so earlier waiters with longer timeouts continue
    // waiting for their own deadline.
    base::UmaHistogramEnumeration("Enterprise.NetworkNameCache.WaitOutcome",
                                  WaitOutcome::kTimedOut);
    std::move(callback).Run();
    return;
  }

  waiters_.emplace_back(deadline, now, std::move(callback));
  UpdateTimeoutTimer(now);
}

void NetworkNameCache::SetProviderForTesting(Provider provider) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  provider_ =
      provider ? std::move(provider) : base::BindRepeating(&net::GetWifiSSID);
  network_name_.clear();
  if (requested_) {
    Refresh();
  }
}

void NetworkNameCache::OnNetworkChanged(
    net::NetworkChangeNotifier::ConnectionType type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `NetworkChangeObserver` is always notified with `CONNECTION_NONE` before
  // the new connection type, so the cached name is cleared right away and
  // repopulated once the query for the new network completes.
  network_name_.clear();
  if (!requested_ || type == net::NetworkChangeNotifier::CONNECTION_NONE) {
    tracker_.TryCancelAll();
    refresh_in_progress_ = false;
    StopTimeoutTimer();
    auto canceled_waiters = std::move(waiters_);
    waiters_.clear();
    RunWaiters(std::move(canceled_waiters), base::TimeTicks::Now(),
               WaitOutcome::kCanceled);
    return;
  }
  Refresh();
}

void NetworkNameCache::Refresh() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Supersede earlier queries: queued ones never run the provider, and the
  // reply of one that is already running (possibly hung) is dropped. Since
  // `task_runner_` is sequenced, the new query waits behind a running one
  // instead of blocking a second worker thread.
  tracker_.TryCancelAll();
  StopTimeoutTimer();
  auto stale_waiters = std::move(waiters_);
  waiters_.clear();
  refresh_in_progress_ = true;
  refresh_started_at_ = base::TimeTicks::Now();
  tracker_.PostTaskAndReplyWithResult(
      task_runner_.get(), FROM_HERE,
      base::BindOnce(&QueryNetworkName, provider_),
      // Unretained is safe: `tracker_` is owned by `this` and drops pending
      // replies when destroyed.
      base::BindOnce(&NetworkNameCache::OnRefreshed, base::Unretained(this)));
  RunWaiters(std::move(stale_waiters), refresh_started_at_,
             WaitOutcome::kCanceled);
}

void NetworkNameCache::OnRefreshed(std::string network_name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  network_name_ = std::move(network_name);
  refresh_in_progress_ = false;
  StopTimeoutTimer();
  auto completed_waiters = std::move(waiters_);
  waiters_.clear();
  RunWaiters(std::move(completed_waiters), base::TimeTicks::Now(),
             WaitOutcome::kCompleted);
}

void NetworkNameCache::OnRefreshTimeout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::TimeTicks now = base::TimeTicks::Now();
  std::vector<Waiter> expired_waiters;
  std::erase_if(waiters_, [&](Waiter& waiter) {
    if (waiter.deadline <= now) {
      expired_waiters.push_back(std::move(waiter));
      return true;
    }
    return false;
  });
  UpdateTimeoutTimer(now);
  RunWaiters(std::move(expired_waiters), now, WaitOutcome::kTimedOut);
}

void NetworkNameCache::UpdateTimeoutTimer(base::TimeTicks now) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (waiters_.empty()) {
    StopTimeoutTimer();
    return;
  }
  const auto min_it = std::ranges::min_element(waiters_, {}, &Waiter::deadline);
  if (!refresh_timeout_timer_.IsRunning() ||
      timer_deadline_ > min_it->deadline) {
    timer_deadline_ = min_it->deadline;
    refresh_timeout_timer_.Start(
        FROM_HERE, std::max(base::TimeDelta(), min_it->deadline - now),
        base::BindOnce(&NetworkNameCache::OnRefreshTimeout,
                       base::Unretained(this)));
  }
}

void NetworkNameCache::StopTimeoutTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  refresh_timeout_timer_.Stop();
  timer_deadline_ = base::TimeTicks();
}

void NetworkNameCache::RunWaiters(std::vector<Waiter> waiters,
                                  base::TimeTicks now,
                                  WaitOutcome outcome) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::WeakPtr<NetworkNameCache> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  for (Waiter& waiter : waiters) {
    if (!weak_this) {
      return;
    }
    base::UmaHistogramEnumeration("Enterprise.NetworkNameCache.WaitOutcome",
                                  outcome);
    base::UmaHistogramTimes("Enterprise.NetworkNameCache.WaitDuration",
                            now - waiter.wait_started_at);
    std::move(waiter.callback).Run();
  }
}

NetworkNameCache::Waiter::Waiter(base::TimeTicks deadline,
                                 base::TimeTicks wait_started_at,
                                 base::OnceClosure callback)
    : deadline(deadline),
      wait_started_at(wait_started_at),
      callback(std::move(callback)) {}

NetworkNameCache::Waiter::Waiter(Waiter&&) = default;

NetworkNameCache::Waiter& NetworkNameCache::Waiter::operator=(Waiter&&) =
    default;

NetworkNameCache::Waiter::~Waiter() = default;

}  // namespace policy
