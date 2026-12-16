// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_STREAM_TRANSPORT_MODEL_TRANSPORT_SERVICE_FACTORY_H_
#define IOS_CHROME_BROWSER_STREAM_TRANSPORT_MODEL_TRANSPORT_SERVICE_FACTORY_H_

#import <memory>

#import "components/stream_transport/public/transport_service.h"
#import "ios/chrome/browser/shared/model/profile/typed_profile_keyed_service_factory_ios.h"

// Creates the per-profile `stream_transport::TransportService`, which owns the
// bi-directional channel to the server and the sessions multiplexed over it.
//
// Features that send or receive payloads over the transport depend on this
// factory and register their `TransportHandlerFactory` with
// `GetForProfile(profile)->GetChannel()->GetHandlerFactoryRegistry()`.
//
// `GetForProfile(profile)` returns `nullptr` when
// `IsIOSBrowserActuatorEnabled()` is false (`kIOSBrowserActuator` or
// `kBrowserActuator` disabled), or for Incognito profiles.
class TransportServiceFactory final : public TypedProfileKeyedServiceFactoryIOS<
                                          TransportServiceFactory,
                                          stream_transport::TransportService> {
 public:
  explicit TransportServiceFactory(PassKey key);

 private:
  // ProfileKeyedServiceFactoryIOS implementation.
  std::unique_ptr<KeyedService> BuildServiceInstanceFor(
      ProfileIOS& profile) const final;
};

#endif  // IOS_CHROME_BROWSER_STREAM_TRANSPORT_MODEL_TRANSPORT_SERVICE_FACTORY_H_
