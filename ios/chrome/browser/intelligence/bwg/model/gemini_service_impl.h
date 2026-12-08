// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SERVICE_IMPL_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SERVICE_IMPL_H_

#import <memory>
#import <optional>
#import <string>

#import "base/memory/raw_ptr.h"
#import "base/observer_list.h"
#import "base/scoped_observation.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"

class AuthenticationService;
struct CoreAccountInfo;
class GeminiActuationPolicyChecker;
namespace gemini {
struct IneligibilityReasons;
enum class FirstRunState;
}  // namespace gemini
namespace policy {
class ManagementService;
}  // namespace policy
namespace signin {
class IdentityManager;
}  // namespace signin
class OptimizationGuideService;
class PrefService;

// Implementation of GeminiService.
class GeminiServiceImpl : public GeminiService,
                          public signin::IdentityManager::Observer {
 public:
  GeminiServiceImpl(AuthenticationService* auth_service,
                    signin::IdentityManager* identity_manager,
                    PrefService* pref_service,
                    OptimizationGuideService* optimization_guide,
                    policy::ManagementService* profile_management_service,
                    policy::ManagementService* platform_management_service,
                    PrefService* local_state);
  ~GeminiServiceImpl() override;
  void Shutdown() override;

  // GeminiService:
  void AddObserver(GeminiService::Observer* observer) override;
  void RemoveObserver(GeminiService::Observer* observer) override;
  bool IsProfileEligibleForGemini() override;
  std::optional<gemini::IneligibilityReasons> GeminiIneligibilityForProfile()
      override;
  bool IsWorkspacePolicyCheckPending() override;
  void CheckGeminiEnterpriseEligibilityIfNeeded() override;
  bool HasGeminiInChromeCapability() override;
  bool HasModelExecutionCapability() override;
  std::optional<std::string> GetModelQualityClientID() override;
  actor::EnterprisePolicyChecker* GetActuationPolicyChecker() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event) override;
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& account_info) override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  friend class GeminiServiceImplTest;

  // AuthenticationService used to check the user's account status.
  raw_ptr<AuthenticationService> auth_service_;

  // Identity manager used to check account capabilities.
  raw_ptr<signin::IdentityManager> identity_manager_;

  // The PrefService associated with the Profile.
  raw_ptr<PrefService> pref_service_;

  // The optimization guide service for model execution and page metadata.
  raw_ptr<OptimizationGuideService> optimization_guide_;

  // The profile's browser management service, used to determine whether the
  // profile is enterprise-managed.
  raw_ptr<policy::ManagementService> profile_management_service_;

  // The platform management service, used to determine whether the device is
  // enterprise-managed.
  raw_ptr<policy::ManagementService> platform_management_service_;

  // The application-wide local state, which stores the MQLS client ID.
  raw_ptr<PrefService> local_state_;

  // Enterprise policy checker for Gemini web actuation. Reset in `Shutdown()`.
  std::unique_ptr<GeminiActuationPolicyChecker> actuation_policy_checker_;

  // Whether the user is ineligible by the Gemini Enterprise policy (not Chrome
  // Enterprise).
  std::optional<bool> is_disabled_by_gemini_policy_;

  // The last First Run state for Gemini to have been logged this session.
  std::optional<gemini::FirstRunState> last_logged_first_run_state_;

  // Checks if the account is eligible for Gemini Enterprise and populates
  // `is_disabled_by_gemini_policy_`.
  void CheckGeminiEnterpriseEligibility();

  // Clears the Gemini consent profile pref.
  void ClearConsentPref();

  // Logs the current First Run state whenever deemed necessary.
  void LogFirstRunState();

  // Invoked when the eligibility check is done.
  void OnGeminiEligibilityResult(bool eligible);

  // Returns the extended AccountInfo for the primary account.
  AccountInfo PrimaryAccountInfo() const;

  // Returns whether the profile, device, or primary account is
  // enterprise-managed.
  bool IsEnterpriseManaged() const;

  // List of observers.
  base::ObserverList<GeminiService::Observer> observers_;

  // Sets whether the user is disabled by Gemini policy and notifies observers.
  void SetIsDisabledByGeminiPolicy(std::optional<bool> disabled);

  // Invoked when policy prefs change.
  void OnPolicyPrefChanged();

  // Registrar for pref changes.
  PrefChangeRegistrar pref_change_registrar_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  // Weak pointer factory for Gemini eligibility checks.
  base::WeakPtrFactory<GeminiServiceImpl> eligibility_weak_ptr_factory_{this};

  // Generic weak pointer factory.
  base::WeakPtrFactory<GeminiServiceImpl> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SERVICE_IMPL_H_
