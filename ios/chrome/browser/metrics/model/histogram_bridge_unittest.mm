// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/histogram_bridge.h"

#import <Foundation/Foundation.h>

#import <limits>

#import "base/test/metrics/histogram_tester.h"
#import "testing/platform_test.h"

using HistogramBridgeTest = PlatformTest;

// Tests that `+reportMemoryLargeMB:withMegabytes:` records normal values and
// saturates extreme or non-finite doubles cleanly without undefined behavior.
TEST_F(HistogramBridgeTest, ReportMemoryLargeMBSaturatesExtremeValues) {
  {
    base::HistogramTester tester;
    [HistogramBridge reportMemoryLargeMB:@"Test.HistogramBridge.MemoryNormal"
                           withMegabytes:350.0];
    tester.ExpectUniqueSample("Test.HistogramBridge.MemoryNormal", 350, 1);
  }

  {
    base::HistogramTester tester;
    [HistogramBridge reportMemoryLargeMB:@"Test.HistogramBridge.MemoryHuge"
                           withMegabytes:1e20];
    tester.ExpectUniqueSample("Test.HistogramBridge.MemoryHuge", 64000, 1);
  }

  {
    base::HistogramTester tester;
    [HistogramBridge
        reportMemoryLargeMB:@"Test.HistogramBridge.MemoryPosInf"
              withMegabytes:std::numeric_limits<double>::infinity()];
    tester.ExpectUniqueSample("Test.HistogramBridge.MemoryPosInf", 64000, 1);
  }

  {
    base::HistogramTester tester;
    [HistogramBridge
        reportMemoryLargeMB:@"Test.HistogramBridge.MemoryNegInf"
              withMegabytes:-std::numeric_limits<double>::infinity()];
    tester.ExpectUniqueSample("Test.HistogramBridge.MemoryNegInf", 0, 1);
  }

  {
    base::HistogramTester tester;
    [HistogramBridge reportMemoryLargeMB:@"Test.HistogramBridge.MemoryNegHuge"
                           withMegabytes:-1e20];
    tester.ExpectUniqueSample("Test.HistogramBridge.MemoryNegHuge", 0, 1);
  }

  {
    base::HistogramTester tester;
    [HistogramBridge
        reportMemoryLargeMB:@"Test.HistogramBridge.MemoryNaN"
              withMegabytes:std::numeric_limits<double>::quiet_NaN()];
    tester.ExpectUniqueSample("Test.HistogramBridge.MemoryNaN", 0, 1);
  }
}
