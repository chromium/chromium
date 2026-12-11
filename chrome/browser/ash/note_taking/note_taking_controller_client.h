// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_NOTE_TAKING_NOTE_TAKING_CONTROLLER_CLIENT_H_
#define CHROME_BROWSER_ASH_NOTE_TAKING_NOTE_TAKING_CONTROLLER_CLIENT_H_

#include "ash/public/cpp/note_taking_client.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ash/note_taking/note_taking_helper.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/core/session_manager_observer.h"
#include "components/user_manager/user_manager.h"

namespace user_manager {
class User;
}  // namespace user_manager

namespace ash {

class NoteTakingControllerClient
    : public NoteTakingClient,
      public session_manager::SessionManagerObserver,
      public user_manager::UserManager::Observer {
 public:
  explicit NoteTakingControllerClient(NoteTakingHelper* helper);

  NoteTakingControllerClient(const NoteTakingControllerClient&) = delete;
  NoteTakingControllerClient& operator=(const NoteTakingControllerClient&) =
      delete;

  ~NoteTakingControllerClient() override;

  // NoteTakingClient:
  bool CanCreateNote() override;
  void CreateNote() override;

  // session_manager::SessionManagerObserver:
  void OnActiveSessionSwitched(
      const session_manager::Session& session) override;

  // user_manager::UserManager::Observer:
  void OnUserProfileWillBeDestroyed(const user_manager::User& user) override;

  void SetUserForTesting(const user_manager::User* user) { user_ = user; }

 private:
  void SetUser(const user_manager::User* user);

  // Unowned pointer to the note taking helper.
  raw_ptr<NoteTakingHelper> helper_ = nullptr;

  // The active user whose Profile has been created. Reset when the Profile is
  // being destroyed.
  raw_ptr<const user_manager::User> user_ = nullptr;

  base::ScopedObservation<session_manager::SessionManager,
                          session_manager::SessionManagerObserver>
      session_manager_observation_{this};

  base::ScopedObservation<user_manager::UserManager,
                          user_manager::UserManager::Observer>
      user_manager_observation_{this};

  base::WeakPtrFactory<NoteTakingControllerClient> weak_ptr_factory_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_NOTE_TAKING_NOTE_TAKING_CONTROLLER_CLIENT_H_
