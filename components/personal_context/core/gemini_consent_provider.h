// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERSONAL_CONTEXT_CORE_GEMINI_CONSENT_PROVIDER_H_
#define COMPONENTS_PERSONAL_CONTEXT_CORE_GEMINI_CONSENT_PROVIDER_H_

#include "base/observer_list_types.h"

namespace personal_context {

// Provides platform-specific Gemini consent / first-run completion state and
// notifies registered observers when consent state changes.
class GeminiConsentProvider {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called whenever the value returned by `HasGeminiConsent()` may have
    // changed.
    virtual void OnGeminiConsentChanged() = 0;
  };

  virtual ~GeminiConsentProvider() = default;

  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;

  // Returns whether the user has completed the Gemini first-run experience /
  // granted Gemini consent on this platform.
  virtual bool HasGeminiConsent() const = 0;
};

}  // namespace personal_context

#endif  // COMPONENTS_PERSONAL_CONTEXT_CORE_GEMINI_CONSENT_PROVIDER_H_
