// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/mock_gpm_pin_service.h"

#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"

namespace webauthn {

MockGpmPinService::MockGpmPinService()
    : GpmPinService(/*identity_manager=*/nullptr,
                    /*trusted_vault_gpm_pin_client=*/nullptr) {}

MockGpmPinService::~MockGpmPinService() = default;

}  // namespace webauthn
