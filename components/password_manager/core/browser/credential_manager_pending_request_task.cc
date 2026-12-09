// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/credential_manager_pending_request_task.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/user_metrics.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/credential_manager_utils.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/password_bubble_experiment.h"
#include "components/password_manager/core/browser/password_feature_manager.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/common/credential_manager_types.h"
#include "net/cert/cert_status_flags.h"
#include "url/origin.h"

namespace password_manager {
namespace {

using password_manager_util::GetLoginMatchType;
using password_manager_util::GetMatchType;

// Inserts `form` into `set` if no equally comparing element exists yet, or
// replaces an existing `old_form` if `pred(old_form, form)` evaluates to true.
// Returns whether `set` contains `form` following this operation.
template <typename Comp, typename Predicate>
bool InsertOrReplaceIf(base::flat_set<std::unique_ptr<PasswordForm>, Comp>& set,
                       std::unique_ptr<PasswordForm> form,
                       Predicate pred) {
  auto lower = set.lower_bound(form);
  if (lower == set.end() || set.key_comp()(form, *lower)) {
    set.insert(lower, std::move(form));
    return true;
  }

  if (pred(*lower, form)) {
    *lower = std::move(form);
    return true;
  }

  return false;
}

// Creates a base::flat_set of std::unique_ptr<PasswordForm> that uses
// |key_getter| to compute the key used when comparing forms.
template <typename KeyGetter>
auto MakeFlatSet(KeyGetter key_getter) {
  auto cmp = [key_getter](const auto& lhs, const auto& rhs) {
    return key_getter(lhs) < key_getter(rhs);
  };

  return base::flat_set<std::unique_ptr<PasswordForm>, decltype(cmp)>(cmp);
}

// Remove duplicates in |forms| before displaying them in the account chooser.
void FilterDuplicatesInFederatedCredentials(
    std::vector<std::unique_ptr<PasswordForm>>& forms) {
  auto federated_forms_with_unique_username =
      MakeFlatSet(/*key_getter=*/[](const auto& form) {
        return std::make_pair(form->username_value, form->federation_origin);
      });

  for (auto& form : forms) {
    CHECK(form->federation_origin.IsValid());
    // |forms| contains credentials from both the profile and account stores.
    // Therefore, it could potentially contains duplicate federated
    // credentials. In case of duplicates, favor the account store version.
    InsertOrReplaceIf(federated_forms_with_unique_username, std::move(form),
                      [](const auto& old_form, const auto& new_form) {
                        return new_form->IsUsingAccountStore();
                      });
  }

  forms = std::move(federated_forms_with_unique_username).extract();
}

void FilterIrrelevantForms(std::vector<std::unique_ptr<PasswordForm>>& forms,
                           bool include_passwords,
                           const std::set<url::Origin>& federations) {
  // Get rid of the irrelevant credentials.
  std::erase_if(forms, [include_passwords, &federations](
                           const std::unique_ptr<PasswordForm>& form) {
    // Remove empty usernames from the list.
    if (form->username_value.empty()) {
      return true;
    }

    if (!form->IsFederatedCredential()) {
      // Remove passwords if they shouldn't be included.
      return !include_passwords;
    }

    // Ensure that the form we're looking at matches federation filters
    // provided.
    return !federations.contains(url::Origin::CreateFromNormalizedTuple(
        form->federation_origin.scheme(), form->federation_origin.host(),
        form->federation_origin.port()));
  });
}

bool IsFormValidForAutoSignIn(const PasswordForm* form) {
  GetLoginMatchType match_type = GetMatchType(*form);
  // Only exactly matching form, or affiliated android app can be used for auto
  // sign in. PLS, non-Android affiliations and grouped credentials cannot be
  // used.
  if (match_type == GetLoginMatchType::kExact ||
      (match_type == GetLoginMatchType::kAffiliated &&
       affiliations::IsValidAndroidFacetURI(form->signon_realm))) {
    return true;
  }
  return false;
}

}  // namespace

CredentialManagerPendingRequestTask::CredentialManagerPendingRequestTask(
    CredentialManagerPendingRequestTaskDelegate* delegate,
    SendCredentialCallback callback,
    CredentialMediationRequirement mediation,
    bool include_passwords,
    const std::vector<url::Origin>& request_federations,
    PasswordFormDigest form_digest)
    : delegate_(delegate),
      send_callback_(std::move(callback)),
      mediation_(mediation),
      origin_(delegate_->GetOrigin()),
      include_passwords_(include_passwords),
      form_fetcher_(std::make_unique<FormFetcherImpl>(
          std::move(form_digest),
          delegate_->client(),
          /*should_migrate_http_passwords=*/true)) {
  CHECK(!net::IsCertStatusError(delegate_->client()->GetMainFrameCertStatus()));

  form_fetcher_->Fetch();
  form_fetcher_->AddConsumer(this);

  for (const url::Origin& federation : request_federations) {
    if (!federation.opaque()) {
      federations_.insert(federation);
    }
  }
}

CredentialManagerPendingRequestTask::~CredentialManagerPendingRequestTask() {
  form_fetcher_->RemoveConsumer(this);
}

void CredentialManagerPendingRequestTask::OnFetchCompleted() {
  std::vector<std::unique_ptr<PasswordForm>> all_matches;
  std::ranges::transform(
      form_fetcher_->GetFederatedMatches(), std::back_inserter(all_matches),
      [](const StoredCredential& form) {
        return std::make_unique<PasswordForm>(ToPasswordForm(form));
      });
  // GetFederatedMatches() comes with duplicates, filter them immediately.
  FilterDuplicatesInFederatedCredentials(all_matches);
  std::ranges::transform(
      form_fetcher_->GetBestMatches(), std::back_inserter(all_matches),
      [](const StoredCredential& form) {
        return std::make_unique<PasswordForm>(ToPasswordForm(form));
      });
  FilterIrrelevantForms(all_matches, include_passwords_, federations_);
  ProcessForms(std::move(all_matches));
}

// TODO (b/327343301): Refactor `results` to be a span.
void CredentialManagerPendingRequestTask::ProcessForms(
    std::vector<std::unique_ptr<PasswordForm>> results) {
  using metrics_util::LogCredentialManagerGetResult;
  if (delegate_->GetOrigin() != origin_ ||
      !delegate_->client()->IsFillingEnabled(origin_) ||
      delegate_->client()->HasActorTaskOnTab()) {
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNone, mediation_);
    delegate_->SendCredential(std::move(send_callback_), CredentialInfo());
    return;
  }

  // We only perform zero-click sign-in when it is not forbidden via the
  // mediation requirement and the result is completely unambiguous.
  // If there is one and only one entry originated for this website, and
  // zero-click is enabled for that entry, return it.
  //
  // Moreover, we only return such a credential if the user has opted-in via the
  // first-run experience.
  bool is_reauth_before_filling_required = false;
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator =
        delegate_->client()->GetDeviceAuthenticator();
    is_reauth_before_filling_required =
        delegate_->client()->IsReauthBeforeFillingRequiredLegacy(
            authenticator.get());
  } else {
    std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
        delegate_->client()->GetDeviceAuthAvailabilityChecker();
    is_reauth_before_filling_required =
        delegate_->client()->IsReauthBeforeFillingRequired(checker.get());
  }

  if (is_reauth_before_filling_required &&
      mediation_ == CredentialMediationRequirement::kSilent) {
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNone, mediation_);
    delegate_->SendCredential(std::move(send_callback_), CredentialInfo());
    return;
  }

  const bool can_use_autosignin =
      !is_reauth_before_filling_required &&
      mediation_ != CredentialMediationRequirement::kRequired &&
      results.size() == 1u && delegate_->IsZeroClickAllowed() &&
      IsFormValidForAutoSignIn(results[0].get());
  if (can_use_autosignin && !results[0]->skip_zero_click &&
      !password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          delegate_->client()->GetPrefs())) {
    auto info = PasswordFormToCredentialInfo(*results[0]);
    base::RecordAction(base::UserMetricsAction("CredentialManager_Autosignin"));
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kAutoSignIn, mediation_);
    if (info.type == CredentialType::CREDENTIAL_TYPE_FEDERATED) {
      metrics_util::LogCredentialManagerFederatedCredentialGet(
          metrics_util::CredentialManagerFederatedCredentialGet::
              kReturnedViaAutoSignIn);
    }
    // `SendCredential()` deletes `this`, and showing the auto sign-in
    // notification may synchronously destroy the client's owner (e.g. the tab).
    // Notify last, using only local state, and do not touch anything
    // afterwards.
    PasswordManagerClient* client = delegate_->client();
    const url::Origin origin = origin_;
    delegate_->SendCredential(std::move(send_callback_), info);
    client->NotifyUserAutoSignin(std::move(results), origin);
    return;
  }

  if (mediation_ == CredentialMediationRequirement::kSilent) {
    metrics_util::CredentialManagerGetResult get_result;
    if (results.empty()) {
      get_result = metrics_util::CredentialManagerGetResult::kNoneEmptyStore;
    } else if (results.size() > 1) {
      get_result =
          metrics_util::CredentialManagerGetResult::kNoneManyCredentials;
    } else if (results[0]->skip_zero_click) {
      get_result = metrics_util::CredentialManagerGetResult::kNoneSignedOut;
    } else {
      get_result = metrics_util::CredentialManagerGetResult::kNoneFirstRun;
    }

    if (!results.empty()) {
      std::vector<StoredCredential> non_federated_matches;
      std::vector<StoredCredential> federated_matches;
      for (const auto& result : results) {
        if (result->IsFederatedCredential()) {
          federated_matches.emplace_back(FromPasswordForm(*result.get()));
        } else {
          non_federated_matches.emplace_back(FromPasswordForm(*result.get()));
        }
      }
      delegate_->client()->PasswordWasAutofilled(
          non_federated_matches, origin_, federated_matches,
          /*was_autofilled_on_pageload=*/false);
    }
    if (can_use_autosignin) {
      // The user had credentials, but either chose not to share them with the
      // site, or was prevented from doing so by lack of zero-click (or the
      // first-run experience). So, notify the client that we could potentially
      // have used zero-click.
      delegate_->client()->NotifyUserCouldBeAutoSignedIn(std::move(results[0]));
    }
    LogCredentialManagerGetResult(get_result, mediation_);
    delegate_->SendCredential(std::move(send_callback_), CredentialInfo());
    return;
  }

  if (results.empty()) {
    LogCredentialManagerGetResult(
        metrics_util::CredentialManagerGetResult::kNoneEmptyStore, mediation_);
    delegate_->SendCredential(std::move(send_callback_), CredentialInfo());
    return;
  }

  const bool has_federated_credential = std::ranges::any_of(
      results, [](const std::unique_ptr<PasswordForm>& form) {
        return form->IsFederatedCredential();
      });
  if (delegate_->client()->PromptUserToChooseCredentials(
          std::move(results), origin_,
          base::BindOnce(&CredentialManagerPendingRequestTask::SendPasswordForm,
                         weak_ptr_factory_.GetWeakPtr()))) {
    if (has_federated_credential) {
      metrics_util::LogCredentialManagerFederatedCredentialGet(
          metrics_util::CredentialManagerFederatedCredentialGet::
              kAccountChooserShown);
    }
    return;
  }
  // Since `PromptUserToChooseCredentials()` does not invoke the callback when
  // returning false, `send_callback_` has not been run in this branch yet.
  LogCredentialManagerGetResult(metrics_util::CredentialManagerGetResult::kNone,
                                mediation_);
  delegate_->SendCredential(std::move(send_callback_), CredentialInfo());
}

void CredentialManagerPendingRequestTask::SendPasswordForm(
    const PasswordForm* form) {
  // `delegate_->SendPasswordForm()` invokes CredentialManagerImpl::SendCredential(),
  // which resets `pending_request_` and deletes `this`. Do not access any member
  // after this call.
  delegate_->SendPasswordForm(std::move(send_callback_), mediation_, form);
}

}  // namespace password_manager
