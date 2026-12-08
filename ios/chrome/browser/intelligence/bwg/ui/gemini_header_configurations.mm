// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"

@implementation GeminiHeaderConfigurations {
  IntelligenceHeaderConfiguration* _minimizedConfiguration;
  IntelligenceHeaderConfiguration* _mediumConfiguration;
  IntelligenceHeaderConfiguration* _largeConfiguration;
}

- (instancetype)
    initWithMinimizedConfiguration:
        (IntelligenceHeaderConfiguration*)minimizedConfiguration
               mediumConfiguration:
                   (IntelligenceHeaderConfiguration*)mediumConfiguration
                largeConfiguration:
                    (IntelligenceHeaderConfiguration*)largeConfiguration {
  CHECK(minimizedConfiguration);
  CHECK(mediumConfiguration);
  CHECK(largeConfiguration);
  self = [super init];
  if (self) {
    _minimizedConfiguration = minimizedConfiguration;
    _mediumConfiguration = mediumConfiguration;
    _largeConfiguration = largeConfiguration;
  }
  return self;
}

- (IntelligenceHeaderConfiguration*)configurationForDetent:
    (AssistantContainerDetent)detent {
  switch (detent) {
    case AssistantContainerDetent::kMinimized:
      return _minimizedConfiguration;
    case AssistantContainerDetent::kMedium:
      return _mediumConfiguration;
    case AssistantContainerDetent::kLarge:
      return _largeConfiguration;
  }
  NOTREACHED();
}

@end
