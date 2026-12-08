// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SERVICE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SERVICE_H_

#import <optional>
#import <string>

#import "base/observer_list_types.h"
#import "components/keyed_service/core/keyed_service.h"

namespace actor {
class EnterprisePolicyChecker;
}  // namespace actor

namespace gemini {
struct IneligibilityReasons;
}  // namespace gemini

// Interface for GeminiService.
class GeminiService : public KeyedService {
 public:
  // Observer interface for GeminiService.
  class Observer : public base::CheckedObserver {
   public:
    // Called when the Gemini Enterprise eligibility check finishes or changes.
    virtual void OnGeminiEligibilityChanged() {}
  };

  ~GeminiService() override = default;

  // Adds/removes an observer.
  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;

  // Returns whether the current profile is eligible for Gemini.
  virtual bool IsProfileEligibleForGemini() = 0;

  // Provides more information than `IsProfileEligibleForGemini` for cases where
  // you need to know the ineligibility reasons of the profile. Profiles which
  // are deemed eligible for Gemini will result in std::nullopt.
  virtual std::optional<gemini::IneligibilityReasons>
  GeminiIneligibilityForProfile() = 0;

  // Returns whether the async workspace policy check is still in flight.
  // When true, GeminiIneligibilityForProfile() may return stale or
  // incomplete workspace data.
  virtual bool IsWorkspacePolicyCheckPending() = 0;

  // Triggers the workspace policy check if it was never started and no
  // check is currently in flight. Called when the eligibility result is
  // about to be needed (when the Page Action Menu opens).
  virtual void CheckGeminiEnterpriseEligibilityIfNeeded() = 0;

  // Returns whether the account capabilities permit using Gemini in Chrome.
  virtual bool HasGeminiInChromeCapability() = 0;

  // Returns whether the account capabilities permit standard model execution
  // features.
  virtual bool HasModelExecutionCapability() = 0;

  // Returns the daily-rotating Model Quality Logging Service (MQLS) client ID
  // used to join donated feedback reports with conversation logs, or
  // `std::nullopt` if `kGeminiModelQualityClientID`, account capabilities, or
  // enterprise policies do not allow it.
  virtual std::optional<std::string> GetModelQualityClientID() = 0;

  // Returns the enterprise policy checker for Gemini web actuation, or nullptr
  // after `Shutdown()`.
  virtual actor::EnterprisePolicyChecker* GetActuationPolicyChecker() = 0;
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SERVICE_H_
