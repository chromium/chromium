// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_COMMON_ALIASES_H_
#define COMPONENTS_AUTOFILL_CORE_COMMON_ALIASES_H_

#include "base/types/strong_alias.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"

namespace autofill {

// TODO(crbug.com/40840597): Use strong aliases for other primitives in mojom
// files.

// Specifies whether a first suggestion gets auto selected.
using AutoselectFirstSuggestion =
    base::StrongAlias<struct AutoselectFirstSuggestionTag, bool>;

// Specifies whether the Autofill suggestion UI should close on focus loss.
using AutofillSuggestionsIgnoreFocusLoss =
    base::StrongAlias<struct AutofillSuggestionsIgnoreFocusLossTag, bool>;

using AutofillSuggestionTriggerSource =
    ::autofill::mojom::AutofillSuggestionTriggerSource;

using IsAsync = base::StrongAlias<struct IsAsyncTag, bool>;

// Specifies whether a filled form field value is sensitive (such as a password,
// payment instrument, or one-time code) and should be redacted from agentic
// surfaces.
using IsSensitiveValue = base::StrongAlias<struct IsSensitiveValueTag, bool>;

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_COMMON_ALIASES_H_
