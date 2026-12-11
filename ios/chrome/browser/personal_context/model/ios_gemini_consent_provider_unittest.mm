// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/personal_context/model/ios_gemini_consent_provider.h"

#import "base/scoped_observation.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

class MockGeminiConsentProviderObserver
    : public personal_context::GeminiConsentProvider::Observer {
 public:
  MOCK_METHOD(void, OnGeminiConsentChanged, (), (override));
};

using IOSGeminiConsentProviderTest = PlatformTest;

TEST_F(IOSGeminiConsentProviderTest, NullPrefServiceReturnsFalse) {
  IOSGeminiConsentProvider provider(nullptr);
  EXPECT_FALSE(provider.HasGeminiConsent());
}

TEST_F(IOSGeminiConsentProviderTest, ReflectsAndObservesGeminiConsentPref) {
  sync_preferences::TestingPrefServiceSyncable pref_service;
  gemini::RegisterProfilePrefs(pref_service.registry());

  IOSGeminiConsentProvider provider(&pref_service);
  EXPECT_FALSE(provider.HasGeminiConsent());

  testing::StrictMock<MockGeminiConsentProviderObserver> observer;
  base::ScopedObservation<personal_context::GeminiConsentProvider,
                          personal_context::GeminiConsentProvider::Observer>
      observation(&observer);
  observation.Observe(&provider);

  EXPECT_CALL(observer, OnGeminiConsentChanged);
  gemini::UpdateUserConsentPrefs(true, &pref_service);
  EXPECT_TRUE(provider.HasGeminiConsent());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer, OnGeminiConsentChanged);
  gemini::UpdateUserConsentPrefs(false, &pref_service);
  EXPECT_FALSE(provider.HasGeminiConsent());
}

}  // namespace
