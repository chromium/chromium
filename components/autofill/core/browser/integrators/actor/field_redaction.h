// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ACTOR_FIELD_REDACTION_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ACTOR_FIELD_REDACTION_H_

#include "components/autofill/core/browser/field_types.h"

namespace autofill {

// Categorizes `FieldType`s for agentic redaction across both browser-side
// Annotated Page Content annotations (`AutofillAnnotationsProviderImpl`) and
// renderer-side filled-value sensitivity tracking (`sensitive_value_filled_`).
enum class AgentRedactionCategory {
  kNone,
  kPaymentCard,
  kIban,
  kOneTimeCode,
  kPassword,
  kIdentityDocument,
};

// Returns the agentic redaction category for `type`.
AgentRedactionCategory GetAgentRedactionCategory(FieldType type);

// Returns whether browser-filled values for `type` should be marked sensitive
// so Blink redacts them across agentic observation surfaces.
// See //docs/security/sensitive-field-values.md.
bool ShouldRedactFilledValueForAgents(FieldType type);

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ACTOR_FIELD_REDACTION_H_
