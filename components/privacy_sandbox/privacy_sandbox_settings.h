// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PRIVACY_SANDBOX_PRIVACY_SANDBOX_SETTINGS_H_
#define COMPONENTS_PRIVACY_SANDBOX_PRIVACY_SANDBOX_SETTINGS_H_

#include "base/time/time.h"
#include "components/keyed_service/core/keyed_service.h"

namespace privacy_sandbox {

// The possible operations performable by parties related to the Interest
// Group API.
enum class InterestGroupApiOperation {
  kJoin,
  kLeave,
  kUpdate,
  kSell,
  kBuy,
  kRead
};

// TODO(b/494263379): Remove this class.
class PrivacySandboxSettings : public KeyedService {};

}  // namespace privacy_sandbox

#endif  // COMPONENTS_PRIVACY_SANDBOX_PRIVACY_SANDBOX_SETTINGS_H_
