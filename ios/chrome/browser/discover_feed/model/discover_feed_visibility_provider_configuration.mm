// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_provider_configuration.h"

#import "base/memory/raw_ptr.h"

@implementation DiscoverFeedVisibilityProviderConfiguration {
  raw_ptr<DiscoverFeedService> _discoverFeedService;
  raw_ptr<PrefService> _prefService;
  raw_ptr<TemplateURLService> _templateURLService;
  raw_ptr<regional_capabilities::RegionalCapabilitiesService>
      _regionalCapabilitiesService;
}

- (DiscoverFeedService*)discoverFeedService {
  return _discoverFeedService.get();
}

- (void)setDiscoverFeedService:(DiscoverFeedService*)discoverFeedService {
  _discoverFeedService = discoverFeedService;
}

- (PrefService*)prefService {
  return _prefService.get();
}

- (void)setPrefService:(PrefService*)prefService {
  _prefService = prefService;
}

- (TemplateURLService*)templateURLService {
  return _templateURLService.get();
}

- (void)setTemplateURLService:(TemplateURLService*)templateURLService {
  _templateURLService = templateURLService;
}

- (regional_capabilities::RegionalCapabilitiesService*)
    regionalCapabilitiesService {
  return _regionalCapabilitiesService.get();
}

- (void)setRegionalCapabilitiesService:
    (regional_capabilities::RegionalCapabilitiesService*)
        regionalCapabilitiesService {
  _regionalCapabilitiesService = regionalCapabilitiesService;
}

@end
