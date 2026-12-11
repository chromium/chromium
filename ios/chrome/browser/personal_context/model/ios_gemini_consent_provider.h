// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PERSONAL_CONTEXT_MODEL_IOS_GEMINI_CONSENT_PROVIDER_H_
#define IOS_CHROME_BROWSER_PERSONAL_CONTEXT_MODEL_IOS_GEMINI_CONSENT_PROVIDER_H_

#import "base/memory/raw_ptr.h"
#import "base/observer_list.h"
#import "components/personal_context/core/gemini_consent_provider.h"
#import "components/prefs/pref_change_registrar.h"

class PrefService;

// iOS implementation of `GeminiConsentProvider`, backed by
// `prefs::kIOSBwgConsent` via `gemini::DidUserConsentToGemini`.
class IOSGeminiConsentProvider
    : public personal_context::GeminiConsentProvider {
 public:
  explicit IOSGeminiConsentProvider(PrefService* pref_service);
  IOSGeminiConsentProvider(const IOSGeminiConsentProvider&) = delete;
  IOSGeminiConsentProvider& operator=(const IOSGeminiConsentProvider&) = delete;
  ~IOSGeminiConsentProvider() override;

  // personal_context::GeminiConsentProvider:
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  bool HasGeminiConsent() const override;

 private:
  void OnGeminiConsentPrefChanged();

  const raw_ptr<PrefService> pref_service_;
  PrefChangeRegistrar pref_registrar_;
  base::ObserverList<Observer> observers_;
};

#endif  // IOS_CHROME_BROWSER_PERSONAL_CONTEXT_MODEL_IOS_GEMINI_CONSENT_PROVIDER_H_
