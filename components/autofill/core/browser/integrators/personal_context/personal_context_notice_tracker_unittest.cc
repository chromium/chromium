// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/personal_context/personal_context_notice_tracker.h"

#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

class PersonalContextNoticeTrackerTest : public testing::Test {
 public:
  PersonalContextNoticeTrackerTest() {
    personal_context::prefs::RegisterProfilePrefs(pref_service_.registry());
  }

 protected:
  TestingPrefServiceSimple pref_service_;
};

TEST_F(PersonalContextNoticeTrackerTest,
       RecordsAmbientAutofillNoticeImpression) {
  PersonalContextNoticeTracker tracker(&pref_service_);
  EXPECT_EQ(pref_service_.GetInteger(
                personal_context::prefs::
                    kPersonalContextAmbientAutofillNoticeImpressionCount),
            0);

  // First impression in session 0 should increment.
  tracker.RecordAmbientAutofillNoticeImpression(
      AutofillClient::SuggestionUiSessionId(0));
  EXPECT_EQ(pref_service_.GetInteger(
                personal_context::prefs::
                    kPersonalContextAmbientAutofillNoticeImpressionCount),
            1);

  // Second impression in the same session 0 should not increment.
  tracker.RecordAmbientAutofillNoticeImpression(
      AutofillClient::SuggestionUiSessionId(0));
  EXPECT_EQ(pref_service_.GetInteger(
                personal_context::prefs::
                    kPersonalContextAmbientAutofillNoticeImpressionCount),
            1);

  // Impression in a new session 1 should increment.
  tracker.RecordAmbientAutofillNoticeImpression(
      AutofillClient::SuggestionUiSessionId(1));
  EXPECT_EQ(pref_service_.GetInteger(
                personal_context::prefs::
                    kPersonalContextAmbientAutofillNoticeImpressionCount),
            2);
}

}  // namespace
}  // namespace autofill
