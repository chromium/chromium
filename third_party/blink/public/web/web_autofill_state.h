// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_AUTOFILL_STATE_H_
#define THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_AUTOFILL_STATE_H_

#include "base/types/strong_alias.h"

namespace blink {

enum class WebAutofillState { kNotFilled = 0, kPreviewed, kAutofilled };

// Indicates whether a value filled into a form control is sensitive (such as a
// password, payment instrument, or one-time code) and should be redacted from
// agentic observation surfaces. See //docs/security/sensitive-field-values.md.
using IsSensitiveAutofillValue =
    base::StrongAlias<class IsSensitiveAutofillValueTag, bool>;

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_AUTOFILL_STATE_H_
