// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/note_taking/note_taking_controller_client.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "components/session_manager/core/session.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"

namespace ash {

NoteTakingControllerClient::NoteTakingControllerClient(NoteTakingHelper* helper)
    : helper_(helper) {
  session_manager_observation_.Observe(session_manager::SessionManager::Get());
  user_manager_observation_.Observe(user_manager::UserManager::Get());
}

NoteTakingControllerClient::~NoteTakingControllerClient() = default;

bool NoteTakingControllerClient::CanCreateNote() {
  return user_ && helper_->IsAppAvailable(*user_);
}

void NoteTakingControllerClient::CreateNote() {
  CHECK(user_);
  helper_->LaunchAppForNewNote(*user_);
}

void NoteTakingControllerClient::OnActiveSessionSwitched(
    const session_manager::Session& session) {
  user_manager::User& active_user =
      CHECK_DEREF(user_manager::UserManager::Get()->FindUserAndModify(
          session.account_id()));
  active_user.AddProfileCreatedObserver(
      base::BindOnce(&NoteTakingControllerClient::SetUser,
                     weak_ptr_factory_.GetWeakPtr(), &active_user));
}

void NoteTakingControllerClient::OnUserProfileWillBeDestroyed(
    const user_manager::User& user) {
  // Update `user_` when exiting a session or shutting down.
  if (user_ == &user) {
    user_ = nullptr;
  }
}

void NoteTakingControllerClient::SetUser(const user_manager::User* user) {
  user_ = user;
}

}  // namespace ash
