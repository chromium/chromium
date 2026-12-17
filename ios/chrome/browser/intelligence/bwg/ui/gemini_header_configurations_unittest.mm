// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"

#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_configuration.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Creates a minimal header configuration with `title` and `density`.
IntelligenceHeaderConfiguration* CreateConfiguration(
    NSString* title,
    IntelligenceHeaderDensity density) {
  return [[IntelligenceHeaderConfiguration alloc]
      initWithLeadingIcon:nil
                    title:title
                 subtitle:nil
                 activity:IntelligenceHeaderActivity::kIdle
                  density:density
              primaryItem:nil
           secondaryItems:nil];
}

using GeminiHeaderConfigurationsTest = PlatformTest;

// Tests that `configurationForDetent:` returns the matching configuration for
// each detent.
TEST_F(GeminiHeaderConfigurationsTest, TestConfigurationForDetent) {
  IntelligenceHeaderConfiguration* minimized =
      CreateConfiguration(@"Minimized", IntelligenceHeaderDensity::kCondensed);
  IntelligenceHeaderConfiguration* medium =
      CreateConfiguration(@"Medium", IntelligenceHeaderDensity::kRegular);
  IntelligenceHeaderConfiguration* large =
      CreateConfiguration(@"Large", IntelligenceHeaderDensity::kRegular);

  GeminiHeaderConfigurations* configurations =
      [[GeminiHeaderConfigurations alloc]
          initWithMinimizedConfiguration:minimized
                     mediumConfiguration:medium
                      largeConfiguration:large];

  EXPECT_EQ([configurations
                configurationForDetent:AssistantContainerDetent::kMinimized],
            minimized);
  EXPECT_EQ(
      [configurations configurationForDetent:AssistantContainerDetent::kMedium],
      medium);
  EXPECT_EQ(
      [configurations configurationForDetent:AssistantContainerDetent::kLarge],
      large);
}

// Tests that `nil` configurations are preserved and returned as `nil`.
TEST_F(GeminiHeaderConfigurationsTest, TestNilConfigurationForDetent) {
  IntelligenceHeaderConfiguration* medium =
      CreateConfiguration(@"Medium", IntelligenceHeaderDensity::kRegular);

  GeminiHeaderConfigurations* configurations =
      [[GeminiHeaderConfigurations alloc] initWithMinimizedConfiguration:nil
                                                     mediumConfiguration:medium
                                                      largeConfiguration:nil];

  EXPECT_EQ([configurations
                configurationForDetent:AssistantContainerDetent::kMinimized],
            nil);
  EXPECT_EQ(
      [configurations configurationForDetent:AssistantContainerDetent::kMedium],
      medium);
  EXPECT_EQ(
      [configurations configurationForDetent:AssistantContainerDetent::kLarge],
      nil);
}

}  // namespace
