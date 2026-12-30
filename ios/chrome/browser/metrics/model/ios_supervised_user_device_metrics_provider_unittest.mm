// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/ios_supervised_user_device_metrics_provider.h"

#import "base/test/metrics/histogram_tester.h"
#import "components/supervised_user/core/common/supervised_user_constants.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

class IOSSupervisedUserDeviceMetricsProviderTest : public PlatformTest {
 protected:
  IOSSupervisedUserDeviceMetricsProvider* metrics_provider() {
    return &metrics_provider_;
  }

 private:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  IOSSupervisedUserDeviceMetricsProvider metrics_provider_;
};

// Verifies that device supervision emits at current-session log close on iOS.
TEST_F(IOSSupervisedUserDeviceMetricsProviderTest,
       EmitsDeviceSupervisionAtLogClose) {
  base::HistogramTester histogram_tester;
  metrics_provider()->ProvideCurrentSessionData(/*uma_proto=*/nullptr);
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByDeviceHistogramName, false, 1);
}

}  // namespace
