// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_SERVICE_FACTORY_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_SERVICE_FACTORY_H_

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/profile/typed_profile_keyed_service_factory_ios.h"

// Factory associating a `PasteboardService` with each regular and
// off-the-record `ProfileIOS`.
class PasteboardServiceFactory final
    : public TypedProfileKeyedServiceFactoryIOS<PasteboardServiceFactory,
                                                PasteboardService> {
 public:
  explicit PasteboardServiceFactory(PassKey key);

 private:
  // ProfileKeyedServiceFactoryIOS:
  std::unique_ptr<KeyedService> BuildServiceInstanceFor(
      ProfileIOS& profile) const final;
};

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_SERVICE_FACTORY_H_
