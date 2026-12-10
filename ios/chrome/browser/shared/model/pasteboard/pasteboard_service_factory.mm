// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"

#import <memory>
#import <utility>

#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

PasteboardServiceFactory::PasteboardServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(
          std::move(key),
          "PasteboardService",
          ProfileSelection::kOwnInstanceInIncognito) {}

std::unique_ptr<KeyedService> PasteboardServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return std::make_unique<PasteboardService>(profile.IsOffTheRecord());
}
