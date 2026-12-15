// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_PROXY_RESOLUTION_PAC_FILE_DECIDER_POLLER_H_
#define NET_PROXY_RESOLUTION_PAC_FILE_DECIDER_POLLER_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "net/proxy_resolution/configured_proxy_resolution_service.h"
#include "net/proxy_resolution/pac_file_decider.h"
#include "net/proxy_resolution/proxy_config_with_annotation.h"

namespace net {

class DhcpPacFileFetcher;
class NetLog;
class PacFileFetcher;

// This is the default policy for polling the PAC script.
//
// In response to a failure, the poll intervals are:
//    0: 8 seconds  (scheduled on timer)
//    1: 32 seconds
//    2: 2 minutes
//    3+: 4 hours
//
// In response to a success, the poll intervals are:
//    0+: 12 hours
//
// Only the 8 second poll is scheduled on a timer, the rest happen in response
// to network activity (and hence will take longer than the written time).
//
// Explanation for these values:
//
// TODO(eroman): These values are somewhat arbitrary, and need to be tuned
// using some histograms data. Trying to be conservative so as not to break
// existing setups when deployed. A simple exponential retry scheme would be
// more elegant, but places more load on server.
//
// The motivation for trying quickly after failures (8 seconds) is to recover
// from spurious network failures, which are common after the IP address has
// just changed (like DNS failing to resolve). The next 32 second boundary is
// to try and catch other VPN weirdness which anecdotally I have seen take
// 10+ seconds for some users.
//
// The motivation for re-trying after a success is to check for possible
// content changes to the script, or to the WPAD auto-discovery results. We are
// not very aggressive with these checks so as to minimize the risk of
// overloading existing PAC setups. Moreover it is unlikely that PAC scripts
// change very frequently in existing setups. More research is needed to
// motivate what safe values are here, and what other user agents do.
//
// Comparison to other browsers:
//
// In Firefox the PAC URL is re-tried on failures according to
// network.proxy.autoconfig_retry_interval_min and
// network.proxy.autoconfig_retry_interval_max. The defaults are 5 seconds and
// 5 minutes respectively. It doubles the interval at each attempt.
//
// TODO(eroman): Figure out what Internet Explorer does.
class DefaultPacPollPolicy
    : public ConfiguredProxyResolutionService::PacPollPolicy {
 public:
  DefaultPacPollPolicy();

  DefaultPacPollPolicy(const DefaultPacPollPolicy&) = delete;
  DefaultPacPollPolicy& operator=(const DefaultPacPollPolicy&) = delete;

  ~DefaultPacPollPolicy() override;

  // ConfiguredProxyResolutionService::PacPollPolicy:
  Mode GetNextDelay(int initial_error,
                    base::TimeDelta current_delay,
                    base::TimeDelta* next_delay) const override;
};

// Encapsulates the logic to schedule and run periodic background checks to see
// if the PAC script (or effective proxy configuration) has changed. If a change
// is detected, the caller is notified via `ChangeCallback`.
class PacFileDeciderPoller {
 public:
  using ChangeCallback =
      base::RepeatingCallback<void(int,
                                   const PacFileDataWithSource&,
                                   const ProxyConfigWithAnnotation&)>;

  // Builds a poller helper, and starts polling for updates. Whenever a change
  // is observed, `callback` will be invoked with the details.
  //
  //   `config` specifies the (unresolved) proxy configuration to poll.
  //   `proxy_resolver_expects_pac_bytes` the type of proxy resolver we expect
  //                                      to use the resulting script data with
  //                                      (so it can choose the right format).
  //   `pac_file_fetcher` this pointer must remain alive throughout our
  //                      lifetime. It is the dependency that will be used
  //                      for downloading PAC files.
  //   `dhcp_pac_file_fetcher` similar to `pac_file_fetcher`, but for
  //                           the DHCP dependency.
  //   `init_net_error` This is the initial network error (possibly success)
  //                    encountered by the first PAC fetch attempt. We use it
  //                    to schedule updates more aggressively if the initial
  //                    fetch resulted in an error.
  //   `init_script_data` the initial script data from the PAC fetch attempt.
  //                      This is the baseline used to determine when the
  //                      script's contents have changed.
  //   `net_log` the NetLog to log progress into.
  PacFileDeciderPoller(ChangeCallback callback,
                       const ProxyConfigWithAnnotation& config,
                       bool proxy_resolver_expects_pac_bytes,
                       PacFileFetcher* pac_file_fetcher,
                       DhcpPacFileFetcher* dhcp_pac_file_fetcher,
                       int init_net_error,
                       const PacFileDataWithSource& init_script_data,
                       NetLog* net_log);

  PacFileDeciderPoller(const PacFileDeciderPoller&) = delete;
  PacFileDeciderPoller& operator=(const PacFileDeciderPoller&) = delete;

  ~PacFileDeciderPoller();

  // Notifies the poller of network activity so it can trigger a deferred poll
  // if due.
  void OnLazyPoll();

  // Overrides the global poll policy for tests (`policy` must remain valid
  // while installed; pass `nullptr` to restore the default policy). Returns the
  // previously active policy.
  static const ConfiguredProxyResolutionService::PacPollPolicy*
  SetPolicyForTesting(
      const ConfiguredProxyResolutionService::PacPollPolicy* policy);

  void set_quick_check_enabled(bool enabled) { quick_check_enabled_ = enabled; }
  bool quick_check_enabled() const { return quick_check_enabled_; }

 private:
  using PacPollPolicy = ConfiguredProxyResolutionService::PacPollPolicy;

  // Returns the effective poll policy (the one injected by unit-tests, or the
  // default).
  const PacPollPolicy& GetPollPolicy() const;

  void StartPollTimer();
  void TryToStartNextPoll(bool triggered_by_activity);
  void DoPoll();
  void OnPacFileDeciderCompleted(int result);
  bool HasScriptDataChanged(int result,
                            const PacFileDataWithSource& script_data) const;
  void NotifyProxyResolutionServiceOfChange(
      int result,
      const PacFileDataWithSource& script_data,
      const ProxyConfigWithAnnotation& effective_config);

  ChangeCallback change_callback_;
  ProxyConfigWithAnnotation config_;
  bool proxy_resolver_expects_pac_bytes_;
  raw_ptr<PacFileFetcher> pac_file_fetcher_;
  raw_ptr<DhcpPacFileFetcher> dhcp_pac_file_fetcher_;

  int last_error_;
  PacFileDataWithSource last_script_data_;

  std::unique_ptr<PacFileDecider> decider_;
  base::TimeDelta next_poll_delay_;
  PacPollPolicy::Mode next_poll_mode_;

  base::TimeTicks last_poll_time_;

  const raw_ptr<NetLog> net_log_;

  // Polling policy injected by unit-tests. Otherwise this is nullptr and the
  // default policy will be used.
  static const PacPollPolicy* poll_policy_;

  const DefaultPacPollPolicy default_poll_policy_;

  bool quick_check_enabled_ = true;

  base::WeakPtrFactory<PacFileDeciderPoller> weak_factory_{this};
};

}  // namespace net

#endif  // NET_PROXY_RESOLUTION_PAC_FILE_DECIDER_POLLER_H_
