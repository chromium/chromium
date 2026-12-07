// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/device_trust/core/device_trust_service.h"

#include <string>
#include <string_view>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/task/bind_post_task.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "components/enterprise/device_trust/core/attestation/attestation_service.h"
#include "components/enterprise/device_trust/core/attestation/attestation_utils.h"
#include "components/enterprise/device_trust/core/attestation/signals_type.h"
#include "components/enterprise/device_trust/core/common_types.h"
#include "components/enterprise/device_trust/core/device_trust_connector_service.h"
#include "components/enterprise/device_trust/core/metrics_utils.h"
#include "components/enterprise/device_trust/core/signals/signals_service.h"

namespace enterprise_connectors {

namespace {

// Parses the `serialized_challenge` and returns its value.
std::string ParseJsonChallenge(const std::string& serialized_challenge) {
  auto dict =
      base::JSONReader::ReadDict(serialized_challenge, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::string();
  }

  // Check if json is malformed or it doesn't include the needed field.
  ASSIGN_OR_RETURN(std::string_view challenge, dict->FindStr("challenge"),
                   std::string());

  std::string serialized_signed_challenge;
  if (!base::Base64Decode(challenge, &serialized_signed_challenge)) {
    return std::string();
  }
  return serialized_signed_challenge;
}

DeviceTrustResponse CreateFailedResponse(DeviceTrustError error) {
  DeviceTrustResponse response;
  response.error = error;
  return response;
}

}  // namespace

using CollectSignalsCallback = SignalsService::CollectSignalsCallback;

DeviceTrustService::DeviceTrustService(
    std::unique_ptr<AttestationService> attestation_service,
    std::unique_ptr<SignalsService> signals_service,
    DeviceTrustConnectorService* connector)
    : attestation_service_(std::move(attestation_service)),
      signals_service_(std::move(signals_service)),
      connector_(connector) {
  DCHECK(attestation_service_);
  DCHECK(signals_service_);
  DCHECK(connector_);
}

DeviceTrustService::DeviceTrustService() = default;

DeviceTrustService::~DeviceTrustService() = default;

bool DeviceTrustService::IsEnabled() const {
  return connector_ && connector_->IsConnectorEnabled();
}

void DeviceTrustService::BuildChallengeResponse(
    const std::string& serialized_challenge,
    DTCPolicyLevelSet levels,
    DeviceTrustCallback callback) {
  OnChallengeParsed(levels,
                    base::BindPostTaskToCurrentDefault(std::move(callback)),
                    ParseJsonChallenge(serialized_challenge));
}

DTCPolicyLevelSet DeviceTrustService::Watches(const GURL& url) const {
  return connector_ ? connector_->Watches(url) : DTCPolicyLevelSet();
}

void DeviceTrustService::OnChallengeParsed(DTCPolicyLevelSet levels,
                                           DeviceTrustCallback callback,
                                           const std::string& challenge) {
  if (challenge.empty()) {
    // Failed to parse the challenge, fail early.
    std::move(callback).Run(
        CreateFailedResponse(DeviceTrustError::kFailedToParseChallenge));
    return;
  }

  GetSignals(base::BindOnce(&DeviceTrustService::OnSignalsCollected,
                            weak_factory_.GetWeakPtr(), challenge, levels,
                            std::move(callback)));
}

void DeviceTrustService::GetSignals(CollectSignalsCallback callback) {
  return signals_service_->CollectSignals(std::move(callback));
}

void DeviceTrustService::OnSignalsCollected(const std::string& challenge,
                                            DTCPolicyLevelSet levels,
                                            DeviceTrustCallback callback,
                                            base::DictValue signals) {
  LogAttestationFunnelStep(DTAttestationFunnelStep::kSignalsCollected);

  attestation_service_->BuildChallengeResponseForVAChallenge(
      challenge, std::move(signals), levels,
      base::BindOnce(&DeviceTrustService::OnAttestationResponseReceived,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void DeviceTrustService::OnAttestationResponseReceived(
    DeviceTrustCallback callback,
    const AttestationResponse& attestation_response) {
  LogAttestationResult(attestation_response.result_code);

  DeviceTrustResponse dt_response{};
  dt_response.challenge_response = attestation_response.challenge_response;
  dt_response.attestation_result = attestation_response.result_code;

  if (!IsSuccessAttestationResult(attestation_response.result_code)) {
    dt_response.error = DeviceTrustError::kFailedToCreateResponse;
  }

  std::move(callback).Run(dt_response);
}

}  // namespace enterprise_connectors
