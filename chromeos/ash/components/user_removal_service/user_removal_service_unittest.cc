// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/user_removal_service/user_removal_service.h"

#include <initializer_list>
#include <memory>
#include <optional>

#include "ash/constants/ash_switches.h"
#include "base/check.h"
#include "base/scoped_observation.h"
#include "base/test/scoped_chromeos_version_info.h"
#include "base/test/scoped_command_line.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace {

constexpr AccountId::Literal kOwnerAccountId =
    AccountId::Literal::FromUserEmailGaiaId("owner@example.com",
                                            GaiaId::Literal("owner-id"));
constexpr AccountId::Literal kUserAccountId =
    AccountId::Literal::FromUserEmailGaiaId("user@example.com",
                                            GaiaId::Literal("user-id"));

// Records the reason of the user removal.
class UserRemovedObserver : public user_manager::UserManager::Observer {
 public:
  explicit UserRemovedObserver(user_manager::UserManager* user_manager) {
    observation_.Observe(user_manager);
  }

  // user_manager::UserManager::Observer:
  void OnUserRemoved(const AccountId& account_id,
                     user_manager::UserRemovalReason reason) override {
    reason_ = reason;
  }

  std::optional<user_manager::UserRemovalReason> reason() const {
    return reason_;
  }

 private:
  std::optional<user_manager::UserRemovalReason> reason_;
  base::ScopedObservation<user_manager::UserManager,
                          user_manager::UserManager::Observer>
      observation_{this};
};

class UserRemovalServiceTest : public testing::Test {
 public:
  UserRemovalServiceTest() {
    test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());
    UserRemovalService::RegisterLocalStatePrefs(local_state_.registry());
  }

  void TearDown() override {
    service_.reset();
    user_session_test_environment_.reset();
  }

 protected:
  // Emulates the start up of Chrome, with the persisted `users`. If this is
  // called again, it emulates the restart of Chrome with the same Local State.
  // The owner is not yet determined, and UserRemovalService is not yet
  // initialized.
  void StartUp(std::initializer_list<AccountId> users) {
    service_.reset();
    user_session_test_environment_.reset();
    user_session_test_environment_ =
        std::make_unique<test::UserSessionTestEnvironment>(&local_state_);
    for (const auto& account_id : users) {
      CHECK(user_session_test_environment_->AddRegularUser(account_id));
    }
    service_ = std::make_unique<UserRemovalService>(
        &local_state_, user_manager::UserManager::Get(),
        session_manager::SessionManager::Get());
  }

  bool HasPendingRemoval(const AccountId& account_id) {
    return local_state_.GetDict(UserRemovalService::kPendingRemovalsPref)
        .contains(account_id.GetUserEmail());
  }

  const user_manager::User* FindUser(const AccountId& account_id) {
    return user_manager::UserManager::Get()->FindUser(account_id);
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<test::UserSessionTestEnvironment>
      user_session_test_environment_;
  std::unique_ptr<UserRemovalService> service_;
};

TEST_F(UserRemovalServiceTest, RemoveUserWithoutSession) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();

  service_->RequestUserRemoval(
      kUserAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);
  EXPECT_FALSE(FindUser(kUserAccountId));
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
}

TEST_F(UserRemovalServiceTest, RemoveUserWithSession) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      kUserAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);

  // The user is kept as is during the session.
  const user_manager::User* user = FindUser(kUserAccountId);
  ASSERT_TRUE(user);
  EXPECT_TRUE(user->is_logged_in());
  EXPECT_TRUE(HasPendingRemoval(kUserAccountId));

  // The user is removed on the next start up, before the owner is determined,
  // because the owner was already checked on the request.
  StartUp({kOwnerAccountId, kUserAccountId});
  UserRemovedObserver observer(user_manager::UserManager::Get());
  service_->Initialize();
  EXPECT_FALSE(FindUser(kUserAccountId));
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
  // TODO(crbug.com/583613638): Notify the persisted reason.
  EXPECT_EQ(user_manager::UserRemovalReason::UNKNOWN, observer.reason());
}

TEST_F(UserRemovalServiceTest, KeepRequestOnRestartAfterCrash) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      kUserAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);
  ASSERT_TRUE(HasPendingRemoval(kUserAccountId));

  // On restart after crash, the session is going to be restored, so the user
  // must be kept.
  StartUp({kOwnerAccountId, kUserAccountId});
  {
    base::test::ScopedChromeOSVersionInfo chromeos_version_info(
        "CHROMEOS_RELEASE_NAME=Chrome OS", base::Time());
    base::test::ScopedCommandLine command_line;
    command_line.GetProcessCommandLine()->AppendSwitchASCII(
        switches::kLoginUser, kUserAccountId.GetUserEmail());
    ASSERT_TRUE(user_manager::UserManager::Get()->HasBrowserRestarted());

    service_->Initialize();
    EXPECT_TRUE(FindUser(kUserAccountId));
    EXPECT_TRUE(HasPendingRemoval(kUserAccountId));
  }

  // On the next start up, the user is removed.
  StartUp({kOwnerAccountId, kUserAccountId});
  service_->Initialize();
  EXPECT_FALSE(FindUser(kUserAccountId));
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
}

TEST_F(UserRemovalServiceTest, DropRequestForRemovedUser) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      kUserAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);
  ASSERT_TRUE(HasPendingRemoval(kUserAccountId));

  // The user is removed by others before the service starts.
  StartUp({kOwnerAccountId});
  service_->Initialize();
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
}

TEST_F(UserRemovalServiceTest, DoNotRequestRemovalOfOwner) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();

  user_session_test_environment_->LogIn(kOwnerAccountId);
  service_->RequestUserRemoval(
      kOwnerAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);
  EXPECT_FALSE(HasPendingRemoval(kOwnerAccountId));
}

TEST_F(UserRemovalServiceTest, RequestBeforeOwnerIsDetermined) {
  // The owner is not yet determined.
  StartUp({kOwnerAccountId, kUserAccountId});
  service_->Initialize();

  // The request is persisted once the owner is determined.
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      kUserAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  EXPECT_TRUE(HasPendingRemoval(kUserAccountId));
}

TEST_F(UserRemovalServiceTest, DoNotRequestRemovalOfOwnerDeterminedLater) {
  // The owner is not yet determined.
  StartUp({kOwnerAccountId, kUserAccountId});
  service_->Initialize();

  // The user turns out to be the owner.
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      kUserAccountId, user_manager::UserRemovalReason::LOCAL_USER_INITIATED);
  user_manager::UserManager::Get()->SetOwnerId(kUserAccountId);
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
}

// The persisted format must be kept compatible across versions.
TEST_F(UserRemovalServiceTest, PersistedFormat) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      kUserAccountId,
      user_manager::UserRemovalReason::ONLINE_WILDCARD_LOGIN_BLOCKED);

  EXPECT_EQ(base::DictValue().Set(
                kUserAccountId.GetUserEmail(),
                base::DictValue()
                    .Set("account_id", AccountId(kUserAccountId).Serialize())
                    .Set("reason",
                         static_cast<int>(user_manager::UserRemovalReason::
                                              ONLINE_WILDCARD_LOGIN_BLOCKED))
                    .Set("stage", 0)),
            local_state_.GetDict(UserRemovalService::kPendingRemovalsPref));
}

// The canonical AccountId is persisted, even if the request is made with an
// email-only AccountId.
TEST_F(UserRemovalServiceTest, RequestWithEmailOnlyAccountId) {
  StartUp({kOwnerAccountId, kUserAccountId});
  user_manager::UserManager::Get()->SetOwnerId(kOwnerAccountId);
  service_->Initialize();
  user_session_test_environment_->LogIn(kUserAccountId);
  service_->RequestUserRemoval(
      AccountId::FromUserEmail(kUserAccountId.GetUserEmail()),
      user_manager::UserRemovalReason::LOCAL_USER_INITIATED);

  const base::DictValue* entry =
      local_state_.GetDict(UserRemovalService::kPendingRemovalsPref)
          .FindDict(kUserAccountId.GetUserEmail());
  ASSERT_TRUE(entry);
  EXPECT_EQ(AccountId(kUserAccountId).Serialize(),
            entry->FindStr("account_id"));

  StartUp({kOwnerAccountId, kUserAccountId});
  service_->Initialize();
  EXPECT_FALSE(FindUser(kUserAccountId));
  EXPECT_FALSE(HasPendingRemoval(kUserAccountId));
}

TEST_F(UserRemovalServiceTest, KeepRequestWithUnknownStage) {
  // A request written by a newer version.
  ScopedDictPrefUpdate(&local_state_, UserRemovalService::kPendingRemovalsPref)
      ->Set(kUserAccountId.GetUserEmail(),
            base::DictValue()
                .Set("account_id", AccountId(kUserAccountId).Serialize())
                .Set("reason", 0)
                .Set("stage", 100));

  StartUp({kOwnerAccountId, kUserAccountId});
  service_->Initialize();
  EXPECT_TRUE(FindUser(kUserAccountId));
  EXPECT_TRUE(HasPendingRemoval(kUserAccountId));
}

}  // namespace
}  // namespace ash
