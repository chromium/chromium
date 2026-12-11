// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERSONAL_CONTEXT_CHROME_GEMINI_CONSENT_PROVIDER_H_
#define CHROME_BROWSER_PERSONAL_CONTEXT_CHROME_GEMINI_CONSENT_PROVIDER_H_

#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "components/personal_context/core/gemini_consent_provider.h"
#include "components/prefs/pref_change_registrar.h"

class PrefService;

namespace personal_context {

// Chrome implementation of `GeminiConsentProvider`, backed by
// `glic::prefs::kGlicCompletedFre`.
class ChromeGeminiConsentProvider : public GeminiConsentProvider {
 public:
  explicit ChromeGeminiConsentProvider(PrefService* pref_service);
  ChromeGeminiConsentProvider(const ChromeGeminiConsentProvider&) = delete;
  ChromeGeminiConsentProvider& operator=(const ChromeGeminiConsentProvider&) =
      delete;
  ~ChromeGeminiConsentProvider() override;

  // GeminiConsentProvider:
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  bool HasGeminiConsent() const override;

 private:
  void OnGlicCompletedFreChanged();

  const raw_ptr<PrefService> pref_service_;
  PrefChangeRegistrar pref_registrar_;
  base::ObserverList<Observer> observers_;
};

}  // namespace personal_context

#endif  // CHROME_BROWSER_PERSONAL_CONTEXT_CHROME_GEMINI_CONSENT_PROVIDER_H_
