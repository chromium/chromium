// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/personal_context/personal_context_notice_tracker.h"

#include "base/check_deref.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/pref_service.h"

namespace autofill {

PersonalContextNoticeTracker::PersonalContextNoticeTracker(
    PrefService* pref_service)
    : pref_service_(CHECK_DEREF(pref_service)) {}

PersonalContextNoticeTracker::~PersonalContextNoticeTracker() = default;

void PersonalContextNoticeTracker::RecordAmbientAutofillNoticeImpression(
    AutofillClient::SuggestionUiSessionId session_id) {
  if (session_id == last_logged_ambient_autofill_session_id_) {
    return;
  }
  int count = pref_service_->GetInteger(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeImpressionCount);
  pref_service_->SetInteger(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeImpressionCount,
      count + 1);
  last_logged_ambient_autofill_session_id_ = session_id;
}

}  // namespace autofill
