// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ONE_TIME_TOKENS_OTP_COORDINATOR_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ONE_TIME_TOKENS_OTP_COORDINATOR_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_delivery.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_security_gateway.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_source.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_suggestion_dropdown_dispatcher.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_target_field_identifier.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_types.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "url/origin.h"

namespace one_time_tokens {
class OneTimeToken;
}  // namespace one_time_tokens

namespace autofill {

class AutofillClient;
class BrowserAutofillManager;
class FormData;

// Tab-scoped coordinator owned by `AutofillClient`.
// Starts and stops `OtpSource` instances as OTP fields appear and disappear,
// maintains per-field `OtpDelivery` state machines, validates tokens via
// `OtpSecurityGateway`, and dispatches proactive UI triggers via
// `OtpSuggestionDropdownDispatcher`.
//
// While active in a tab, `OtpCoordinator`'s `OtpSecurityGateway` must be the
// sole caller of the single-flight
// `AutofillClient::GetOtpPhishGuardDelegate()`.
class OtpCoordinator : public OtpSource::Observer {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual BrowserAutofillManager& GetBrowserAutofillManager() const = 0;
    virtual void OnOtpAvailable(const OtpSuggestionData& data) = 0;
    virtual void TriggerSuggestions(FieldGlobalId field_id) = 0;
  };

  // Maximum delay between dispatching a proactive trigger to the renderer and
  // the resulting OTP popup being shown for the popup to be attributed to the
  // trigger. This is a heuristic: attributing via the suggestion trigger source
  // would be precise, but requires plumbing it through
  // `AutofillManager::Observer::OnSuggestionsShown()`.
  static constexpr base::TimeDelta kProactiveTriggerAttributionWindow =
      base::Seconds(5);

  // `client` must be non-null and outlive this coordinator.
  explicit OtpCoordinator(AutofillClient* client);
  OtpCoordinator(const OtpCoordinator&) = delete;
  OtpCoordinator& operator=(const OtpCoordinator&) = delete;
  ~OtpCoordinator() override;

  // Starts or renews listening for OTPs for `target`. Does nothing while the
  // client context is insecure.
  void StartListeningForOtp(const OtpTarget& target);

  // Updates active OTP deliveries for `form_id` to match `targets` (every
  // target must belong to `form_id`): starts or renews listening for each
  // eligible target in `targets` and drops removed fields when the client
  // context is secure, or drops all deliveries for `form_id` when `targets` is
  // empty or the context is insecure.
  void UpdateListeningForForm(FormGlobalId form_id,
                              base::span<const OtpTarget> targets);

  // Reconciles active OTP listening across eligible targets in the tab: drops
  // all active deliveries while the client context is insecure, or starts
  // listening for eligible targets without an active delivery when secure.
  void ReconcileListeningState();

  // Drops all active OTP deliveries if the client context is insecure. Returns
  // immediately in O(1) when no deliveries are active.
  void StopListeningIfContextInsecure();

  // Drops active OTP deliveries for `form_id` whose fields are not in `except`
  // and stops sources for any origin that has no remaining active targets.
  void StopListeningForForm(FormGlobalId form_id,
                            const base::flat_set<FieldGlobalId>& except = {});

  // Returns verified, unused OTPs available for `target`, and renews OTP
  // source subscriptions if `target` has an active delivery. Returns empty
  // without renewing subscriptions while the client context is insecure.
  std::vector<one_time_tokens::OneTimeToken>
  RenewSubscriptionsAndRetrieveAvailableTokens(const OtpTarget& target);

  // `observer` must be non-null and is retained until `UnregisterObserver()` is
  // called or `this` is destroyed.
  void RegisterObserver(Observer* observer);
  void UnregisterObserver(Observer* observer);

  // Drops active deliveries owned by or hosted in `frame` when `frame`
  // transitions away from active lifecycle state (e.g. into BFCache or pending
  // deletion).
  void OnFrameBecameInactive(LocalFrameToken frame);

  // Updates tracked focus state when focus moves to `(form_id, field_id)` in
  // `frame`, or to a non-form element when `field_id` is `std::nullopt`.
  void OnFocusChanged(LocalFrameToken frame,
                      std::optional<FormGlobalId> form_id,
                      std::optional<FieldGlobalId> field_id);

  // Updates tab visibility and retries deferred proactive triggers when the tab
  // becomes visible while the browser window is focused.
  void OnTabVisibilityChanged(bool is_visible);

  // Updates browser window focus and retries deferred proactive triggers when
  // the window becomes focused while the tab is visible.
  void OnWindowFocusChanged(bool is_focused);

  // Records that an OTP suggestion with `shown_value` was displayed on `field`
  // so proactive triggers do not re-open the dropdown for the same token on
  // that form.
  void OnOtpSuggestionsShown(FieldGlobalId field,
                             const std::string& shown_value);

  // Marks `filled_value` as consumed across sources and deliveries for
  // `target.origin`, and suppresses re-offering of matching or older tokens on
  // `target.origin` until expiration.
  void OnOtpFilled(const OtpTarget& target, const std::string& filled_value);

  // Consumes any non-empty OTP field value on `form` across sources and
  // deliveries for the field's origin. Keeps listening for `form`'s OTP fields
  // because a submission does not imply that the OTP flow ended (e.g. a
  // single-page app may reject the code and keep the form for a resent OTP);
  // their deliveries are dropped once the form is removed, re-classified, or
  // its frame becomes inactive.
  void OnOtpFormSubmitted(const FormData& form);

  // OtpSource::Observer:
  void OnSourceCandidateAvailable(
      std::optional<OtpTarget> source_target,
      base::expected<OtpCandidate, one_time_tokens::OneTimeTokenRetrievalError>
          candidate_or_error) override;

 private:
  friend class OtpCoordinatorTestApi;

  using SiteFrame = std::pair<url::Origin, LocalFrameToken>;

  struct UsedToken {
    OtpTokenIdentity identity;
    base::TimeTicks recorded_at;
  };

  struct DispatchedProactiveTrigger {
    OtpTokenIdentity identity;
    base::TimeTicks dispatched_at;
  };

  static SiteFrame GetSiteFrame(const OtpTarget& target);
  static bool IsUsedTokenExpired(const UsedToken& used, base::TimeTicks now);

  // Preconditions: the caller verified `client_->IsContextSecure()` and that
  // `target` is contained in `eligible_targets`.
  void StartListeningForEligibleTarget(
      const OtpTarget& target,
      base::span<const OtpTarget> eligible_targets);
  void OnDeliveryValidated(uint64_t generation,
                           OtpTarget target,
                           OtpCandidate candidate,
                           OtpDeliveryPolicy::Decision decision);
  void TryProactiveTrigger(const OtpTarget& target,
                           const OtpCandidate& candidate);
  // Records the proactive trigger outcome for `identity` on `field`: shown if
  // `suppression_reason` is `std::nullopt`, suppressed otherwise. Records
  // nothing if an outcome was already recorded for `identity` on `field`.
  void MaybeLogProactiveTriggerOutcome(
      FieldGlobalId field,
      const OtpTokenIdentity& identity,
      std::optional<OtpProactiveTriggerSuppressionReason> suppression_reason);
  // Returns the identity proactively triggered on `field` if the trigger was
  // dispatched recently enough for an OTP popup on `field` to be attributed to
  // it, or nullptr otherwise.
  const OtpTokenIdentity* FindAttributableProactiveTrigger(
      FieldGlobalId field) const;
  void RetryDeferredProactiveTriggers();
  void RecordFormSuggestionsShown(FormGlobalId form_id,
                                  const OtpTokenIdentity& identity);
  void DropDeliveries(base::FunctionRef<bool(const OtpDelivery&)> pred);
  void StopSourcesIfNoRemainingTargets(const url::Origin& origin);
  bool IsCandidateSuppressedByUsedTokens(const OtpTarget& target,
                                         const OtpCandidate& candidate) const;
  std::optional<OtpCandidate> GetAvailableCandidate(FieldGlobalId field) const;
  bool HasActiveDeliveryForSiteFrame(const SiteFrame& site_frame) const;
  Observer* FindObserverForFrame(LocalFrameToken frame);
  bool IsTargetActiveAndEligible(const OtpTarget& target) const;

  const raw_ref<AutofillClient> client_;
  OtpTargetFieldIdentifier target_field_identifier_;
  base::flat_map<FieldGlobalId, OtpDelivery> deliveries_;
  base::flat_map<url::Origin, base::TimeTicks>
      field_detection_times_per_origin_;
  base::flat_map<url::Origin, std::vector<UsedToken>> used_tokens_per_origin_;
  base::flat_set<SiteFrame> phishing_blocked_site_frames_;
  base::flat_map<SiteFrame, OtpTokenIdentity> in_flight_validations_;
  std::vector<std::unique_ptr<OtpSource>> sources_;
  OtpSecurityGateway security_gateway_;
  OtpSuggestionDropdownDispatcher suggestion_dropdown_dispatcher_;
  // Proactive triggers dispatched to the renderer per field, until an OTP popup
  // is shown on the field or the field's delivery is dropped.
  base::flat_map<FieldGlobalId, DispatchedProactiveTrigger>
      proactively_triggered_by_field_;
  // Candidate identities for which a proactive trigger outcome (either shown or
  // suppressed) was logged to UMA, per field. Several identities per field are
  // needed because candidates are not always logged in arrival order, e.g. for
  // the SMS and Gmail copies of one code. Entries survive `DropDeliveries()`
  // (e.g. form re-parses) so an outcome is not logged twice, and are erased
  // when the frame hosting the field becomes inactive.
  base::flat_map<FieldGlobalId, std::vector<OtpTokenIdentity>>
      logged_proactive_outcomes_by_field_;
  base::ObserverList<Observer> observers_;

  bool is_tab_visible_ = true;
  bool is_window_focused_ = true;
  // Incremented whenever all active OTP deliveries are cleared so in-flight
  // `OnDeliveryValidated` callbacks from a previous listening session are
  // ignored.
  uint64_t listening_generation_ = 0;

  base::WeakPtrFactory<OtpCoordinator> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ONE_TIME_TOKENS_OTP_COORDINATOR_H_
