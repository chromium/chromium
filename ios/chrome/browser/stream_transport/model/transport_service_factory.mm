// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/stream_transport/model/transport_service_factory.h"

#import <utility>

#import "base/feature_list.h"
#import "components/browser_actuator/public/features.h"
#import "components/stream_transport/public/transport_service_factory_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

TransportServiceFactory::TransportServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key),
                                         "BrowserActuatorTransportService") {
  DependsOn(IdentityManagerFactory::GetInstance());
}

std::unique_ptr<KeyedService> TransportServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  if (!IsIOSBrowserActuatorEnabled()) {
    return nullptr;
  }

  stream_transport::TransportServiceConfig config;
  config.watch_sessions_endpoint = browser_actuator::GetWatchSessionsEndPoint();
  config.send_session_message_endpoint =
      browser_actuator::GetSendSessionMessageEndpoint();
  config.record_sessions =
      base::FeatureList::IsEnabled(browser_actuator::kBrowserActuatorInternals);

  return stream_transport::CreateTransportService(
      profile.GetSharedURLLoaderFactory(),
      IdentityManagerFactory::GetForProfile(&profile), std::move(config));
}
