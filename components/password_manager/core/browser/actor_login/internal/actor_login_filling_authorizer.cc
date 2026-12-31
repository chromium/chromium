// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_filling_authorizer.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/types/expected.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/affiliations/core/browser/domain_matching/domain_relation_checker.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/password_manager/core/browser/actor_login/actor_login_frame_util.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_credential_utils.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_string.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"

namespace actor_login {

ActorLoginFillingAuthorizer::ActorLoginFillingAuthorizer(
    const url::Origin& main_frame_origin,
    base::WeakPtr<password_manager::PasswordManagerDriver> target_frame,
    const Credential& credential,
    password_manager::PasswordManagerClient* client,
    IsTaskInFocus is_task_in_focus,
    PasswordOrErrorReply callback)
    : main_frame_origin_(main_frame_origin),
      target_frame_(std::move(target_frame)),
      credential_(credential),
      client_(CHECK_DEREF(client)),
      is_task_in_focus_(std::move(is_task_in_focus)),
      callback_(std::move(callback)),
      reauthenticator_(client) {
  CHECK(callback_);
}

ActorLoginFillingAuthorizer::~ActorLoginFillingAuthorizer() = default;

void ActorLoginFillingAuthorizer::Authorize() {
  if (!IsValidFrameAndOriginToFill(target_frame_.get(), main_frame_origin_)) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
    return;
  }

  target_frame_origin_ = target_frame_->GetLastCommittedOrigin();
  if (!IsFillingAllowed(main_frame_origin_) ||
      !IsFillingAllowed(target_frame_origin_)) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
    return;
  }

  if (credential_.type != CredentialType::kPassword) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kInvalidCredential));
    return;
  }

  const base::RepeatingClosure barrier = base::BarrierClosure(
      2, base::BindOnce(&ActorLoginFillingAuthorizer::OnReadyToUseCredential,
                        weak_ptr_factory_.GetWeakPtr()));
  on_fetch_completed_ = barrier;
  form_fetcher_ = CreateFormFetcherForOrigin(target_frame_origin_, &*client_);
  form_fetcher_->Fetch();
  form_fetcher_->AddConsumer(this);
  CheckMainFrameOrigin(barrier);
}

bool ActorLoginFillingAuthorizer::IsFillingAllowed(
    const url::Origin& origin) const {
  return client_->IsFillingEnabled(origin) &&
         network::IsOriginPotentiallyTrustworthy(origin);
}

void ActorLoginFillingAuthorizer::OnFetchCompleted() {
  form_fetcher_->RemoveConsumer(this);
  std::move(on_fetch_completed_).Run();
}

void ActorLoginFillingAuthorizer::CheckMainFrameOrigin(
    base::OnceClosure on_allowed) {
  if (main_frame_origin_.IsSameOriginWith(credential_.request_origin)) {
    std::move(on_allowed).Run();
    return;
  }

  affiliations::AffiliationService* affiliation_service =
      client_->GetAffiliationService();
  if (!affiliation_service) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kInvalidCredential));
    return;
  }

  domain_relation_checker_ =
      std::make_unique<affiliations::DomainRelationChecker>(
          *affiliation_service);
  domain_relation_checker_->Check(
      credential_.request_origin, main_frame_origin_,
      base::BindOnce(&ActorLoginFillingAuthorizer::OnDomainRelationChecked,
                     weak_ptr_factory_.GetWeakPtr(), std::move(on_allowed)));
}

void ActorLoginFillingAuthorizer::OnDomainRelationChecked(
    base::OnceClosure on_allowed,
    std::optional<affiliations::MatchType> match) {
  // The origins differ here, so an exact match isn't possible. The result can
  // combine several match types.
  const bool is_affiliated =
      match.has_value() && (*match & affiliations::MatchType::kAffiliated) ==
                               affiliations::MatchType::kAffiliated;
  if (!is_affiliated) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kInvalidCredential));
    return;
  }
  std::move(on_allowed).Run();
}

void ActorLoginFillingAuthorizer::OnReadyToUseCredential() {
  // Don't use the best matches: they only have one credential per username, so
  // they lack this one if the username is also saved for a better match.
  const password_manager::StoredCredential* stored_credential =
      FindMatchingStoredCredential(form_fetcher_->GetAllRelevantMatches(),
                                   credential_);
  if (!stored_credential) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kInvalidCredential));
    return;
  }

  if (!reauthenticator_.IsReauthRequired()) {
    ReturnPassword(stored_credential->password_value);
    return;
  }

  if (!is_task_in_focus_.Run()) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kDeviceReauthRequired));
    return;
  }

  reauthenticator_.Authenticate(
      main_frame_origin_,
      base::BindOnce(&ActorLoginFillingAuthorizer::OnDeviceReauthCompleted,
                     weak_ptr_factory_.GetWeakPtr(),
                     stored_credential->password_value));
}

void ActorLoginFillingAuthorizer::OnDeviceReauthCompleted(
    password_manager::PasswordString password,
    bool authenticated) {
  if (!authenticated) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kDeviceReauthFailed));
    return;
  }
  ReturnPassword(password);
}

void ActorLoginFillingAuthorizer::ReturnPassword(
    const password_manager::PasswordString& password) {
  if (!target_frame_ ||
      !target_frame_->GetLastCommittedOrigin().IsSameOriginWith(
          target_frame_origin_)) {
    std::move(callback_).Run(
        base::unexpected(AuthorizeFillingError::kPageChanged));
    return;
  }
  std::move(callback_).Run(password.value());
}

}  // namespace actor_login
