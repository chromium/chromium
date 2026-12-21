// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_USER_REMOVAL_SERVICE_USER_REMOVAL_SERVICE_H_
#define CHROMEOS_ASH_COMPONENTS_USER_REMOVAL_SERVICE_USER_REMOVAL_SERVICE_H_

#include <string_view>

#include "base/component_export.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/user_manager/user_manager.h"

class AccountId;
class PrefRegistrySimple;
class PrefService;

namespace session_manager {
class SessionManager;
}  // namespace session_manager

namespace ash {

// Removes users and their data from the device.
//
// UserManager only manages the user list and the users' metadata. This
// service is responsible for the lifecycle of the user removal on top of it.
// Currently, it handles the removal of a user who has a session: the user is in
// use by the session, so the removal is deferred to the next start up.
//
// TODO(crbug.com/583613638): Move the user data removal, e.g. cryptohome, from
// UserManager to this service.
class COMPONENT_EXPORT(USER_REMOVAL_SERVICE) UserRemovalService {
 public:
  // Local State pref to persist the pending user removals. This is a
  // dictionary keyed by the user's email. Each value is a dictionary of:
  // - "account_id": serialized AccountId (string).
  // - "reason": user_manager::UserRemovalReason (int). Not yet used.
  // - "stage": progress of the removal (int). See the .cc file.
  // The format must be kept compatible across versions.
  static constexpr std::string_view kPendingRemovalsPref =
      "ash.user_removal.pending_removals";

  // `local_state`, `user_manager` and `session_manager` must not be nullptr,
  // and must outlive this instance.
  UserRemovalService(PrefService* local_state,
                     user_manager::UserManager* user_manager,
                     session_manager::SessionManager* session_manager);
  UserRemovalService(const UserRemovalService&) = delete;
  UserRemovalService& operator=(const UserRemovalService&) = delete;
  ~UserRemovalService();

  // Returns the global instance. May return nullptr, e.g. in tests that do not
  // set up the browser process.
  static UserRemovalService* Get();

  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

  // Removes the users whose removal was deferred in the previous sessions.
  // This must be called after UserManager is initialized, and before the users
  // are presented, e.g. on the login screen. On restart after crash, this does
  // nothing, because the session is going to be restored.
  // Note: UserManager's observers which start observing after this do not get
  // notified about these removals. They need to reconcile their own data with
  // the users known to UserManager on start observing, if necessary.
  void Initialize();

  // Requests to remove the user identified by `account_id` and their data.
  // `reason` is used to notify UserManager's observers. The removal may not
  // happen immediately: if the user has a session, the removal is deferred to
  // the next start up. In that case, the request is persisted synchronously,
  // so it is not lost even if Chrome is shut down right after this, unless
  // the device owner is not yet determined. The owner is never removed.
  // TODO(crbug.com/583613638): The deferred removal currently removes the user
  // only from the user list, unlike the immediate removal via
  // UserManager::RemoveUser(). Remove the user data, e.g. cryptohome, too.
  void RequestUserRemoval(const AccountId& account_id,
                          user_manager::UserRemovalReason reason);

 private:
  // Persists the request to remove the user identified by `account_id` on the
  // next start up, unless the user is the owner.
  void PersistRequestIfNotOwner(const AccountId& account_id,
                                user_manager::UserRemovalReason reason,
                                const AccountId& owner_account_id);

  SEQUENCE_CHECKER(sequence_checker_);

  const raw_ref<PrefService> local_state_;
  const raw_ref<user_manager::UserManager> user_manager_;
  const raw_ref<session_manager::SessionManager> session_manager_;

  base::WeakPtrFactory<UserRemovalService> weak_factory_{this};
};

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_USER_REMOVAL_SERVICE_USER_REMOVAL_SERVICE_H_
