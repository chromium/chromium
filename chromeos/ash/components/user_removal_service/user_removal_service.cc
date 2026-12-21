// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/user_removal_service/user_removal_service.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/values.h"
#include "components/account_id/account_id.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user.h"

namespace ash {
namespace {

// Keys of each entry of kPendingRemovalsPref.
constexpr char kAccountIdKey[] = "account_id";
constexpr char kReasonKey[] = "reason";
constexpr char kStageKey[] = "stage";

// Progress of the user removal. Persisted in kPendingRemovalsPref, so the
// existing values must never be changed or reused.
enum class Stage {
  // The removal is requested, but nothing is removed yet.
  kRequested = 0,

  // TODO(crbug.com/583613638): Add the stages for the user data removal, when
  // it is moved to this service, e.g.:
  // - kRemovingData: the user is removed from the user list, and the removal
  //   of the user data, e.g. cryptohome, is in progress. On restart, the data
  //   removal is resumed (it is not affected by the session restoration,
  //   because the user is not in the list).
};

// Parsed entry of kPendingRemovalsPref.
// Note: the reason is persisted for the future use.
struct PendingRemoval {
  AccountId account_id;
  // Raw value, because it may be one written by a newer version.
  int stage;
};

PendingRemoval ParsePendingRemoval(std::string_view email,
                                   const base::Value& value) {
  std::optional<AccountId> account_id;
  int stage = static_cast<int>(Stage::kRequested);
  if (const base::DictValue* dict = value.GetIfDict()) {
    if (std::optional<std::string_view> serialized =
            dict->FindStr(kAccountIdKey)) {
      account_id = AccountId::Deserialize(*serialized);
    }
    stage = dict->FindInt(kStageKey).value_or(stage);
  }
  return PendingRemoval{
      .account_id = account_id.value_or(AccountId::FromUserEmail(email)),
      .stage = stage,
  };
}

UserRemovalService* g_instance = nullptr;

}  // namespace

UserRemovalService::UserRemovalService(
    PrefService* local_state,
    user_manager::UserManager* user_manager,
    session_manager::SessionManager* session_manager)
    : local_state_(CHECK_DEREF(local_state)),
      user_manager_(CHECK_DEREF(user_manager)),
      session_manager_(CHECK_DEREF(session_manager)) {
  CHECK(!g_instance);
  g_instance = this;
}

UserRemovalService::~UserRemovalService() {
  CHECK_EQ(g_instance, this);
  g_instance = nullptr;
}

// static
UserRemovalService* UserRemovalService::Get() {
  return g_instance;
}

// static
void UserRemovalService::RegisterLocalStatePrefs(PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(kPendingRemovalsPref);
}

void UserRemovalService::Initialize() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (user_manager_->HasBrowserRestarted()) {
    // The session is going to be restored. Keep the requests for the next
    // start up.
    return;
  }

  // Take a snapshot, because RemoveUserFromList() updates the local state.
  std::vector<std::pair<std::string, PendingRemoval>> pending_removals;
  for (const auto [email, value] :
       local_state_->GetDict(kPendingRemovalsPref)) {
    pending_removals.emplace_back(email, ParsePendingRemoval(email, value));
  }

  std::vector<std::string> completed_emails;
  for (const auto& [email, pending_removal] : pending_removals) {
    if (pending_removal.stage != static_cast<int>(Stage::kRequested)) {
      // Written by a newer version. Keep it as is.
      continue;
    }

    // The owner was already checked on the request, so the user can be
    // removed synchronously here, i.e. before the users are presented, e.g. on
    // the login screen.
    // TODO(crbug.com/583613638): Remove the user data, e.g. cryptohome, too,
    // and notify the observers with the persisted reason.
    if (const user_manager::User* user =
            user_manager_->FindUser(pending_removal.account_id)) {
      // Use the canonical AccountId. Copy it, because `user` is destroyed in
      // RemoveUserFromList().
      const AccountId account_id = user->GetAccountId();
      user_manager_->RemoveUserFromList(account_id);
    }
    completed_emails.push_back(email);
  }
  if (completed_emails.empty()) {
    return;
  }

  // Note: each removal above is already persisted. If Chrome crashes before
  // the requests are erased, they are processed again on the next start up,
  // which is no-op for the already removed users.
  {
    ScopedDictPrefUpdate update(&local_state_.get(), kPendingRemovalsPref);
    for (const auto& email : completed_emails) {
      update->Remove(email);
    }
  }
  local_state_->CommitPendingWrite();
}

void UserRemovalService::RequestUserRemoval(
    const AccountId& account_id,
    user_manager::UserRemovalReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!session_manager_->HasSessionForAccountId(account_id)) {
    user_manager_->RemoveUser(account_id, reason);
    return;
  }

  // The user is in use by the session. Defer the removal to the next start up.
  const user_manager::User* user = user_manager_->FindUser(account_id);
  if (!user || !user->HasGaiaAccount()) {
    LOG(ERROR) << "Removal of the user without Gaia account is not supported";
    return;
  }

  // Check the owner now, so that the removal does not need to wait for it on
  // the next start up. Usually, the owner is already determined during the
  // session, so this is persisted synchronously.
  // Use the canonical AccountId, because `account_id` may be email-only.
  user_manager_->GetOwnerAccountIdAsync(
      base::BindOnce(&UserRemovalService::PersistRequestIfNotOwner,
                     weak_factory_.GetWeakPtr(), user->GetAccountId(), reason));
}

void UserRemovalService::PersistRequestIfNotOwner(
    const AccountId& account_id,
    user_manager::UserRemovalReason reason,
    const AccountId& owner_account_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (account_id == owner_account_id) {
    LOG(ERROR) << "The owner cannot be removed";
    return;
  }

  ScopedDictPrefUpdate(&local_state_.get(), kPendingRemovalsPref)
      ->Set(account_id.GetUserEmail(),
            base::DictValue()
                .Set(kAccountIdKey, account_id.Serialize())
                .Set(kReasonKey, static_cast<int>(reason))
                .Set(kStageKey, static_cast<int>(Stage::kRequested)));
  local_state_->CommitPendingWrite();
}

}  // namespace ash
