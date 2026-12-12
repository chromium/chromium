// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_PERSONAL_CONTEXT_PERSONAL_CONTEXT_NOTICE_TRACKER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_PERSONAL_CONTEXT_PERSONAL_CONTEXT_NOTICE_TRACKER_H_

#include <optional>

#include "base/memory/raw_ref.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"

class PrefService;

namespace autofill {

// Tracks ephemeral UI state for Personal Context notices within a single tab's
// `AutofillClient` to avoid double-counting impressions within the same
// suggestion UI session.
class PersonalContextNoticeTracker {
 public:
  // `pref_service` must be non-null and outlive this
  // `PersonalContextNoticeTracker`.
  explicit PersonalContextNoticeTracker(PrefService* pref_service);
  PersonalContextNoticeTracker(const PersonalContextNoticeTracker&) = delete;
  PersonalContextNoticeTracker& operator=(const PersonalContextNoticeTracker&) =
      delete;
  ~PersonalContextNoticeTracker();

  // Records an impression for the Ambient Autofill notice if `session_id` has
  // not already been logged.
  void RecordAmbientAutofillNoticeImpression(
      AutofillClient::SuggestionUiSessionId session_id);

 private:
  const raw_ref<PrefService> pref_service_;
  std::optional<AutofillClient::SuggestionUiSessionId>
      last_logged_ambient_autofill_session_id_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_PERSONAL_CONTEXT_PERSONAL_CONTEXT_NOTICE_TRACKER_H_
