// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_SIGNIN_SIGNALS_DISCLAIMER_METRICS_PROVIDER_H_
#define CHROME_BROWSER_ENTERPRISE_SIGNIN_SIGNALS_DISCLAIMER_METRICS_PROVIDER_H_

#include <vector>

#include "base/functional/callback.h"
#include "components/metrics/metrics_provider.h"

class Profile;

// Emits Enterprise.SignalsDisclaimer.ConsentStatus per active managed
// signed-in profile upon UMA log finalization.
class SignalsDisclaimerMetricsProvider : public metrics::MetricsProvider {
 public:
  using ProfileListCallback = base::RepeatingCallback<std::vector<Profile*>()>;

  explicit SignalsDisclaimerMetricsProvider(
      ProfileListCallback profile_list_callback);
  SignalsDisclaimerMetricsProvider(const SignalsDisclaimerMetricsProvider&) =
      delete;
  SignalsDisclaimerMetricsProvider& operator=(
      const SignalsDisclaimerMetricsProvider&) = delete;
  ~SignalsDisclaimerMetricsProvider() override;

  // metrics::MetricsProvider:
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;

 private:
  ProfileListCallback profile_list_callback_;
};

#endif  // CHROME_BROWSER_ENTERPRISE_SIGNIN_SIGNALS_DISCLAIMER_METRICS_PROVIDER_H_
