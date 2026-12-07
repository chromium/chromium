// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_ENTERPRISE_PROXY_STARTUP_GATE_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_ENTERPRISE_PROXY_STARTUP_GATE_H_

#import "base/sequence_checker.h"
#import "base/time/time.h"
#import "base/timer/timer.h"

// One-shot startup gate for a profile with valid enterprise proxy Provisioning
// Domain entries. Starts closed at profile service creation and opens once a
// complete rule set has been applied to WebKit or `kDeadline` expires; once
// open, it never closes again.
class EnterpriseProxyStartupGate {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // Logged as EnterpriseSecureGatewayStartupGateOpenReason for the
  // Enterprise.SecureGateway.StartupGate.OpenReason histogram.
  // LINT.IfChange(OpenReason)
  enum class OpenReason {
    kRulesApplied = 0,
    kDeadline = 1,
    kMaxValue = kDeadline,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseSecureGatewayStartupGateOpenReason)

  // Whether all active Provisioning Domains already had cached routing rules
  // at startup. Selects the `EnterpriseSecureGatewayRuleCacheState` variant of
  // the timing histograms, defined in
  // tools/metrics/histograms/metadata/enterprise/histograms.xml.
  enum class RuleCacheState {
    // Every active Provisioning Domain had cached routing rules.
    kCachedRules,
    // At least one active Provisioning Domain had no cached routing rules,
    // including when only some of them had cached rules.
    kNoCachedRules,
  };

  // How long the gate waits before failing open, counted from construction.
  static constexpr base::TimeDelta kDeadline = base::Seconds(10);

  // Starts the gate closed and arms the `kDeadline` fail-open timer.
  // `rule_cache_state` does not affect gate behavior and only selects the
  // `.CachedRules` vs. `.NoCachedRules` histogram variants.
  explicit EnterpriseProxyStartupGate(RuleCacheState rule_cache_state);
  EnterpriseProxyStartupGate(const EnterpriseProxyStartupGate&) = delete;
  EnterpriseProxyStartupGate& operator=(const EnterpriseProxyStartupGate&) =
      delete;
  ~EnterpriseProxyStartupGate();

  // Returns whether the gate has opened.
  bool IsOpen() const;

  // Opens the gate if it is still closed, and records `TimeToRulesApplied`
  // once (including when rules arrive after a deadline open).
  void OnRulesApplied();

 private:
  void OnDeadlineExpired();

  // Opens the gate with `reason`, recording `elapsed` as the time from gate
  // creation to open. Idempotent.
  void Open(OpenReason reason, base::TimeDelta elapsed);

  SEQUENCE_CHECKER(sequence_checker_);

  // Selects the `.CachedRules` vs. `.NoCachedRules` histogram variants.
  const RuleCacheState rule_cache_state_;
  // Timestamp when the gate was created, used to compute elapsed durations.
  const base::TimeTicks creation_time_;
  // Set once when the gate opens (either on complete rules or deadline).
  bool opened_ = false;
  // Fail-open timer stopped once the gate opens or is destroyed.
  base::OneShotTimer deadline_timer_;
  // Guards one-shot `TimeToRulesApplied` recording independently of `opened_`,
  // which may be set earlier when `kDeadline` expires.
  bool rules_applied_ = false;
};

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_ENTERPRISE_PROXY_STARTUP_GATE_H_
