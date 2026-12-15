// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_FAKE_FORM_FETCHER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_FAKE_FORM_FETCHER_H_

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/observer_list.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/interactions_stats.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"

namespace password_manager {

struct InteractionsStats;

// Test implementation of FormFetcher useful for simple fakes and as a base for
// mocks.
class FakeFormFetcher : public FormFetcher {
 public:
  FakeFormFetcher();

  FakeFormFetcher(const FakeFormFetcher&) = delete;
  FakeFormFetcher& operator=(const FakeFormFetcher&) = delete;

  ~FakeFormFetcher() override;

  // Registers consumers to be notified when results are set. Unlike the
  // production version, assumes that results have not arrived yet, i.e., one
  // has to first call AddConsumer, then setters and finally
  // NotifyFetchCompleted().
  void AddConsumer(Consumer* consumer) override;
  void RemoveConsumer(Consumer* consumer) override;

  // Only sets the internal state to WAITING, no call to PasswordStore.
  void Fetch() override;

  // Returns State::WAITING if Fetch() was called after any Set* calls, and
  // State::NOT_WAITING otherwise.
  State GetState() const override;

  const std::vector<InteractionsStats>& GetInteractionsStats() const override;
  base::span<const StoredCredential> GetInsecureCredentials() const override;
  base::span<const StoredCredential> GetNonFederatedMatches() const override;
  base::span<const StoredCredential> GetFederatedMatches() const override;
  bool IsBlocklisted() const override;
  bool IsMovingBlocked(const signin::GaiaIdHash& destination,
                       const std::u16string& username) const override;
  base::span<const StoredCredential> GetAllRelevantMatches() const override;
  base::span<const StoredCredential> GetBestMatches() const override;
  const StoredCredential* GetPreferredMatch() const override;
  std::optional<PasswordFormMetricsRecorder::MatchedFormType>
  GetPreferredOrPotentialMatchedFormType() const override;
  // Returns a new FakeFormFetcher.
  std::unique_ptr<FormFetcher> Clone() override;
  std::optional<PasswordStoreBackendError> GetProfileStoreBackendError()
      const override;
  std::optional<PasswordStoreBackendError> GetAccountStoreBackendError()
      const override;
  base::CallbackListSubscription RegisterDestructionCallback(
      base::OnceClosure callback) override;

  void set_stats(const std::vector<InteractionsStats>& stats) {
    state_ = State::NOT_WAITING;
    stats_ = stats;
  }

  void set_scheme(PasswordForm::Scheme scheme) { scheme_ = scheme; }

  void set_federated(const std::vector<PasswordForm>& federated) {
    state_ = State::NOT_WAITING;
    federated_ = FromPasswordForms(federated);
  }

  void set_insecure_credentials(const std::vector<PasswordForm>& credentials) {
    insecure_credentials_ = FromPasswordForms(credentials);
  }

  void set_preferred_or_potential_matched_form_type(
      PasswordFormMetricsRecorder::MatchedFormType
          preferred_or_potential_matched_form_type) {
    preferred_or_potential_matched_form_type_ =
        preferred_or_potential_matched_form_type;
  }

  // Set non-federated matches. All matches must have the same scheme
  // as |scheme_| as this is the standard case.
  void SetNonFederated(const std::vector<PasswordForm>& non_federated);

  void SetNonFederated(
      const std::vector<PasswordForm>& non_federated,
      const std::vector<PasswordForm>& non_federated_same_scheme);

  void SetBestMatches(const std::vector<PasswordForm>& best_matches);

  void SetBlocklisted(bool is_blocklisted);

  bool HasConsumers();
  bool HasConsumer(const Consumer* consumer) const;

  void NotifyFetchCompleted();

  void SetProfileStoreBackendError(
      std::optional<PasswordStoreBackendError> error);

  void SetAccountStoreBackendError(
      std::optional<PasswordStoreBackendError> error);

 private:
  base::ObserverList<Consumer> consumers_;
  State state_ = State::NOT_WAITING;
  PasswordForm::Scheme scheme_ = PasswordForm::Scheme::kHtml;
  std::vector<InteractionsStats> stats_;
  std::vector<StoredCredential> non_federated_;
  std::vector<StoredCredential> federated_;
  std::vector<StoredCredential> non_federated_same_scheme_;
  std::vector<StoredCredential> best_matches_;
  std::vector<StoredCredential> insecure_credentials_;
  bool is_blocklisted_ = false;
  std::optional<PasswordStoreBackendError> profile_store_backend_error_;
  std::optional<PasswordStoreBackendError> account_store_backend_error_;
  std::optional<PasswordFormMetricsRecorder::MatchedFormType>
      preferred_or_potential_matched_form_type_;

  base::OnceClosureList destruction_callbacks_;
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_FAKE_FORM_FETCHER_H_
