// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/ambient_autofill/public/ambient_autofill_verification_params.h"

#import <utility>

AmbientAutofillVerificationParams::AmbientAutofillVerificationParams(
    autofill::EntityInstance entity,
    GURL source_url,
    autofill::AutofillClient::AutofillAiVerificationDecisionCallback
        decision_callback)
    : entity(std::move(entity)),
      source_url(std::move(source_url)),
      decision_callback(std::move(decision_callback)) {}

AmbientAutofillVerificationParams::AmbientAutofillVerificationParams(
    AmbientAutofillVerificationParams&&) noexcept = default;

AmbientAutofillVerificationParams& AmbientAutofillVerificationParams::operator=(
    AmbientAutofillVerificationParams&&) noexcept = default;

AmbientAutofillVerificationParams::~AmbientAutofillVerificationParams() =
    default;
