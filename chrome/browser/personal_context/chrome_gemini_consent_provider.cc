// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/personal_context/chrome_gemini_consent_provider.h"

#include "base/functional/bind.h"
#include "components/glic/glic_pref_names.h"
#include "components/prefs/pref_service.h"

namespace personal_context {

ChromeGeminiConsentProvider::ChromeGeminiConsentProvider(
    PrefService* pref_service)
    : pref_service_(pref_service) {
  if (pref_service_) {
    pref_registrar_.Init(pref_service_);
    pref_registrar_.Add(
        ::glic::prefs::kGlicCompletedFre,
        base::BindRepeating(
            &ChromeGeminiConsentProvider::OnGlicCompletedFreChanged,
            base::Unretained(this)));
  }
}

ChromeGeminiConsentProvider::~ChromeGeminiConsentProvider() = default;

void ChromeGeminiConsentProvider::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ChromeGeminiConsentProvider::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool ChromeGeminiConsentProvider::HasGeminiConsent() const {
  return pref_service_ &&
         static_cast<::glic::prefs::FreStatus>(
             pref_service_->GetInteger(::glic::prefs::kGlicCompletedFre)) ==
             ::glic::prefs::FreStatus::kCompleted;
}

void ChromeGeminiConsentProvider::OnGlicCompletedFreChanged() {
  observers_.Notify(&GeminiConsentProvider::Observer::OnGeminiConsentChanged);
}

}  // namespace personal_context
