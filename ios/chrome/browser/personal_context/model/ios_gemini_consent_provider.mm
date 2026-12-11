// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/personal_context/model/ios_gemini_consent_provider.h"

#import "base/functional/bind.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"

IOSGeminiConsentProvider::IOSGeminiConsentProvider(PrefService* pref_service)
    : pref_service_(pref_service) {
  if (pref_service_) {
    pref_registrar_.Init(pref_service_);
    pref_registrar_.Add(
        prefs::kIOSBwgConsent,
        base::BindRepeating(
            &IOSGeminiConsentProvider::OnGeminiConsentPrefChanged,
            base::Unretained(this)));
  }
}

IOSGeminiConsentProvider::~IOSGeminiConsentProvider() = default;

void IOSGeminiConsentProvider::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void IOSGeminiConsentProvider::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool IOSGeminiConsentProvider::HasGeminiConsent() const {
  return pref_service_ && gemini::DidUserConsentToGemini(pref_service_);
}

void IOSGeminiConsentProvider::OnGeminiConsentPrefChanged() {
  observers_.Notify(&personal_context::GeminiConsentProvider::Observer::
                        OnGeminiConsentChanged);
}
