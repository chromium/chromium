// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/personal_context/chrome_gemini_consent_provider.h"

#include <utility>

#include "base/scoped_observation.h"
#include "components/glic/glic_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace personal_context {
namespace {

class MockGeminiConsentProviderObserver
    : public GeminiConsentProvider::Observer {
 public:
  MOCK_METHOD(void, OnGeminiConsentChanged, (), (override));
};

TEST(ChromeGeminiConsentProviderTest, NullPrefServiceReturnsFalse) {
  ChromeGeminiConsentProvider provider(nullptr);
  EXPECT_FALSE(provider.HasGeminiConsent());
}

TEST(ChromeGeminiConsentProviderTest, ReflectsAndObservesGlicCompletedFrePref) {
  TestingPrefServiceSimple pref_service;
  pref_service.registry()->RegisterIntegerPref(
      ::glic::prefs::kGlicCompletedFre,
      std::to_underlying(::glic::prefs::FreStatus::kNotStarted));

  ChromeGeminiConsentProvider provider(&pref_service);
  EXPECT_FALSE(provider.HasGeminiConsent());

  testing::StrictMock<MockGeminiConsentProviderObserver> observer;
  base::ScopedObservation<GeminiConsentProvider,
                          GeminiConsentProvider::Observer>
      observation(&observer);
  observation.Observe(&provider);

  EXPECT_CALL(observer, OnGeminiConsentChanged);
  pref_service.SetInteger(
      ::glic::prefs::kGlicCompletedFre,
      std::to_underlying(::glic::prefs::FreStatus::kIncomplete));
  EXPECT_FALSE(provider.HasGeminiConsent());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer, OnGeminiConsentChanged);
  pref_service.SetInteger(
      ::glic::prefs::kGlicCompletedFre,
      std::to_underlying(::glic::prefs::FreStatus::kCompleted));
  EXPECT_TRUE(provider.HasGeminiConsent());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer, OnGeminiConsentChanged);
  pref_service.SetInteger(
      ::glic::prefs::kGlicCompletedFre,
      std::to_underlying(::glic::prefs::FreStatus::kNotStarted));
  EXPECT_FALSE(provider.HasGeminiConsent());
}

}  // namespace
}  // namespace personal_context
