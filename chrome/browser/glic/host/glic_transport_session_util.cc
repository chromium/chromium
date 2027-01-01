// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_transport_session_util.h"

#include <string_view>

#include "base/feature_list.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "components/browser_actuator/public/features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/stream_transport/public/transport_session.h"

namespace glic {

bool WakeTransportSessionForGlic(Profile& profile,
                                 std::string_view session_id) {
  if (!CanWakeTransportSessionForGlic(profile)) {
    return false;
  }
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return false;
  }
  stream_transport::TransportService* transport_service =
      stream_transport::TransportServiceFactory::GetForProfile(&profile);
  if (!transport_service) {
    return false;
  }
  stream_transport::TransportSession* session = transport_service->WakeSession(
      session_id, stream_transport::InitIngressSource::kGlic);
  if (!session) {
    return false;
  }
  if (GetGlicProviderSpec(&profile).SupportsFeature(
          GlicFeature::kExperimentalTriggering) &&
      base::FeatureList::IsEnabled(
          browser_actuator::
              kEnableBrowserActuatorForGlicExperimentalTriggering)) {
    // Empty payload triggers immediate upstream `DeviceCapabilities` reporting.
    // `TransportSessionImpl::OnWakeMessage()` deduplicates repeat empty pings
    // on existing sessions.
    session->OnWakeMessage(
        stream_transport::PayloadType::kExperimentalTriggering,
        /*serialized_payload=*/"");
  }
  return true;
}

bool CanWakeTransportSessionForGlic(Profile& profile) {
  return profile.IsRegularProfile() &&
         GetGlicProviderSpec(&profile).SupportsFeature(
             GlicFeature::kWakeTransportSession);
}

}  // namespace glic
