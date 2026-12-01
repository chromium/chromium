// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEND_TAB_TO_SELF_OUTGOING_TAB_FORM_FIELD_EXTRACTOR_H_
#define COMPONENTS_SEND_TAB_TO_SELF_OUTGOING_TAB_FORM_FIELD_EXTRACTOR_H_

#include <iosfwd>

#include "components/send_tab_to_self/page_context.h"

class GURL;

namespace autofill {
class AutofillClient;
}  // namespace autofill

namespace send_tab_to_self {

// Extracts user-interacted form field values across all active non-embedded
// frames managed by `client` into a `FormFieldInfo` when `shared_url` matches
// the primary main frame's last committed URL. Returns an empty `FormFieldInfo`
// otherwise.
PageContext::FormFieldInfo ExtractOutgoingTabFormFields(
    autofill::AutofillClient& client,
    const GURL& shared_url);

// Similar to `ExtractOutgoingTabFormFields`, but allows injecting an ostream
// for detailed insights into the extraction process.
PageContext::FormFieldInfo ExtractOutgoingTabFormFieldsForTesting(
    autofill::AutofillClient& client,
    const GURL& shared_url,
    std::ostream& os);

}  // namespace send_tab_to_self

#endif  // COMPONENTS_SEND_TAB_TO_SELF_OUTGOING_TAB_FORM_FIELD_EXTRACTOR_H_
