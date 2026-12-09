// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/device_trust/core/attestation/attestation_utils.h"

#include <string>

#include "base/base64.h"
#include "base/json/json_writer.h"
#include "base/values.h"

namespace enterprise_connectors {

std::string ProtobufChallengeToJsonChallenge(
    const std::string& challenge_response) {
  return base::WriteJson(
             base::DictValue().Set("challengeResponse",
                                   base::Base64Encode(challenge_response)))
      .value_or("");
}

}  // namespace enterprise_connectors
