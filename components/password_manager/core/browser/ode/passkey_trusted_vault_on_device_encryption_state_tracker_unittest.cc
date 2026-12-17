// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/ode/passkey_trusted_vault_on_device_encryption_state_tracker.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/password_manager/core/browser/ode/caching_security_domain_checker.h"
#include "components/password_manager/core/browser/ode/mock_on_device_encryption_state_tracker_observer.h"
#include "components/password_manager/core/browser/ode/on_device_encryption_state_tracker.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/trusted_vault/test/fake_trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace password_manager {

namespace {

using ::testing::Bool;
using ::testing::Combine;
using ::testing::StrictMock;
using ::testing::Values;
using ::testing::ValuesIn;

std::vector<std::vector<uint8_t>> GetTestKeys() {
  return {{1, 2, 3}};
}

CoreAccountInfo CreateOtherAccount() {
  CoreAccountInfo account;
  account.account_id = CoreAccountId::FromGaiaId(GaiaId("other_gaia"));
  account.gaia = GaiaId("other_gaia");
  account.email = "other@gmail.com";
  return account;
}

enum class AccountState {
  kNotSignedIn,
  kSignInPending,
  kSignedIn,
};

std::string_view AccountStateToString(AccountState state) {
  switch (state) {
    case AccountState::kNotSignedIn:
      return "ProfileNotSignedIn";
    case AccountState::kSignInPending:
      return "ProfileSignInPending";
    case AccountState::kSignedIn:
      return "ProfileSignedIn";
  }
}

enum class SelectedSyncTypes {
  kNone,
  kPasswordsOnly,
  kSyncEverything,
};

std::string_view SelectedSyncTypesToString(SelectedSyncTypes state) {
  switch (state) {
    case SelectedSyncTypes::kNone:
      return "SyncTypesNone";
    case SelectedSyncTypes::kPasswordsOnly:
      return "SyncTypesPasswordsOnly";
    case SelectedSyncTypes::kSyncEverything:
      return "SyncEverything";
  }
}

enum class SecurityDomainCheckState {
  kInFlight,
  kDomainCheckError,
  kDomainEmpty,
  kDomainNotEmpty,
};

constexpr SecurityDomainCheckState kAllSecurityDomainCheckStates[] = {
    SecurityDomainCheckState::kInFlight,
    SecurityDomainCheckState::kDomainCheckError,
    SecurityDomainCheckState::kDomainEmpty,
    SecurityDomainCheckState::kDomainNotEmpty,
};

std::string_view SecurityDomainCheckStateToString(
    SecurityDomainCheckState state) {
  switch (state) {
    case SecurityDomainCheckState::kInFlight:
      return "DomainCheckInFlight";
    case SecurityDomainCheckState::kDomainCheckError:
      return "DomainCheckError";
    case SecurityDomainCheckState::kDomainEmpty:
      return "DomainEmpty";
    case SecurityDomainCheckState::kDomainNotEmpty:
      return "DomainNotEmpty";
  }
}

CachingSecurityDomainChecker::CheckIsSecurityDomainEmptyCallback
CreateCheckIsSecurityDomainEmptyCallback(
    SecurityDomainCheckState security_domain_check_state,
    int* domain_check_count = nullptr) {
  return base::BindRepeating(
      [](SecurityDomainCheckState state, int* count,
         const CoreAccountInfo& /*account_info*/,
         base::OnceCallback<void(std::optional<bool>)> callback) {
        if (count) {
          ++(*count);
        }
        switch (state) {
          case SecurityDomainCheckState::kInFlight:
            break;
          case SecurityDomainCheckState::kDomainCheckError:
            std::move(callback).Run(std::nullopt);
            break;
          case SecurityDomainCheckState::kDomainEmpty:
            std::move(callback).Run(true);
            break;
          case SecurityDomainCheckState::kDomainNotEmpty:
            std::move(callback).Run(false);
            break;
        }
      },
      security_domain_check_state, domain_check_count);
}

// Used in parameterized tests which verify that the correct state is being
// derived for different combinations of the parameters.
struct StateComputationTestCase {
  AccountState account_state;
  bool is_sync_engine_initialized;
  SelectedSyncTypes selected_sync_types;
  bool is_key_fetch_completed;
  bool are_keys_available;
  SecurityDomainCheckState security_domain_check_state;
  OnDeviceEncryptionState expected_state;
};

class PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest
    : public testing::TestWithParam<
          std::tuple<AccountState /*account_state*/,
                     bool /*is_sync_engine_initialized*/,
                     SelectedSyncTypes /*selected_sync_types*/,
                     bool /*is_key_fetch_completed*/,
                     bool /*are_keys_available*/,
                     SecurityDomainCheckState /*security_domain_check_state*/,
                     OnDeviceEncryptionState /*expected_state*/>> {
 public:
  StateComputationTestCase GetTestCase() const {
    return StateComputationTestCase{
        .account_state = std::get<0>(GetParam()),
        .is_sync_engine_initialized = std::get<1>(GetParam()),
        .selected_sync_types = std::get<2>(GetParam()),
        .is_key_fetch_completed = std::get<3>(GetParam()),
        .are_keys_available = std::get<4>(GetParam()),
        .security_domain_check_state = std::get<5>(GetParam()),
        .expected_state = std::get<6>(GetParam()),
    };
  }

 protected:
  base::test::TaskEnvironment task_environment_;
};

// Used for creating human-readable names for parameterized test cases.
std::string ParamInfoToString(
    const testing::TestParamInfo<
        PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest::ParamType>&
        info) {
  return base::StrCat({
      AccountStateToString(std::get<0>(info.param)),
      "_",
      std::get<1>(info.param) ? "SyncEngineInitialized_"
                              : "SyncEngineNotInitialized_",
      SelectedSyncTypesToString(std::get<2>(info.param)),
      "_",
      std::get<3>(info.param) ? "KeyFetchCompleted_" : "KeyFetchInFlight_",
      std::get<4>(info.param) ? "KeysAvailable_" : "KeysNotAvailable_",
      SecurityDomainCheckStateToString(std::get<5>(info.param)),
  });
}

TEST_P(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
       ComputesCorrectState) {
  const StateComputationTestCase test_case = GetTestCase();

  syncer::TestSyncService sync_service;
  switch (test_case.account_state) {
    case AccountState::kNotSignedIn:
      sync_service.SetSignedOut();
      break;
    case AccountState::kSignInPending:
      // Setting a persistent auth error puts sync into the `PAUSED` state.
      sync_service.SetPersistentAuthError();
      break;
    case AccountState::kSignedIn:
      break;
  }
  // For `kSignInPending`, sync must stay in `PAUSED` state, so do not override
  // it with `INITIALIZING`.
  if (!test_case.is_sync_engine_initialized &&
      test_case.account_state != AccountState::kSignInPending) {
    sync_service.SetMaxTransportState(
        syncer::SyncService::TransportState::INITIALIZING);
  }
  switch (test_case.selected_sync_types) {
    case SelectedSyncTypes::kNone:
      sync_service.GetUserSettings()->SetSelectedTypes(
          /*sync_everything=*/false,
          /*types=*/{});
      break;
    case SelectedSyncTypes::kPasswordsOnly:
      sync_service.GetUserSettings()->SetSelectedTypes(
          /*sync_everything=*/false,
          // `kPasswords` indicates that syncing of passkeys and passwords is
          // active.
          /*types=*/{syncer::UserSelectableType::kPasswords});
      break;
    case SelectedSyncTypes::kSyncEverything:
      sync_service.GetUserSettings()->SetSelectedTypes(
          /*sync_everything=*/true,
          /*types=*/syncer::UserSelectableTypeSet::All());
      break;
  }

  trusted_vault::FakeTrustedVaultClient trusted_vault_client;
  if (test_case.are_keys_available &&
      !sync_service.GetAccountInfo().IsEmpty()) {
    trusted_vault_client.StoreKeys(sync_service.GetAccountInfo().gaia,
                                   GetTestKeys(), /*last_key_version=*/1,
                                   /*trigger=*/std::nullopt);
  }

  TestingPrefServiceSimple pref_service;
  CachingSecurityDomainChecker::RegisterProfilePrefs(pref_service.registry());
  auto tracker =
      PasskeyTrustedVaultOnDeviceEncryptionStateTracker::CreateForTesting(
          &sync_service, &trusted_vault_client, &pref_service,
          CreateCheckIsSecurityDomainEmptyCallback(
              test_case.security_domain_check_state));
  if (test_case.is_key_fetch_completed) {
    trusted_vault_client.CompleteAllPendingRequests();
  }
  EXPECT_EQ(tracker->GetEncryptionState(), test_case.expected_state);
}

// When the profile is not signed in, the on-device encryption state is
// "profile not signed in".
INSTANTIATE_TEST_SUITE_P(
    ProfileNotSignedIn,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kNotSignedIn),
        /*is_sync_engine_initialized=*/Values(false),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kNone,
               SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Bool(),
        /*are_keys_available=*/Bool(),
        /*security_domain_check_state=*/ValuesIn(kAllSecurityDomainCheckStates),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kProfileNotSignedIn)),
    &ParamInfoToString);

// When the profile is in sign-in pending state (sync is paused), the on-device
// encryption state is "sign-in pending".
INSTANTIATE_TEST_SUITE_P(
    ProfileSignInPending,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignInPending),
        /*is_sync_engine_initialized=*/Values(false),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kNone,
               SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Bool(),
        /*are_keys_available=*/Bool(),
        /*security_domain_check_state=*/ValuesIn(kAllSecurityDomainCheckStates),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kProfileSignInPending)),
    &ParamInfoToString);

// When sync engine is not initialized the on-device encryption state can't be
// computed.
INSTANTIATE_TEST_SUITE_P(
    SyncEngineNotInitialized,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(false),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kNone,
               SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Bool(),
        /*are_keys_available=*/Bool(),
        /*security_domain_check_state=*/ValuesIn(kAllSecurityDomainCheckStates),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable)),
    &ParamInfoToString);

// Testing the cases when password and passkey sync is disabled.
INSTANTIATE_TEST_SUITE_P(
    WebauthnCredentialSyncNotEnabled,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(true),
        /*selected_sync_types=*/Values(SelectedSyncTypes::kNone),
        /*is_key_fetch_completed=*/Bool(),
        /*are_keys_available=*/Bool(),
        /*security_domain_check_state=*/ValuesIn(kAllSecurityDomainCheckStates),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kPasswordAndPasskeySyncDisabled)),
    &ParamInfoToString);

// While `TrustedVaultClient::FetchKeys()` is in flight, the on-device
// encryption state is not yet available.
INSTANTIATE_TEST_SUITE_P(
    KeyFetchInFlight,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(true),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Values(false),
        /*are_keys_available=*/Bool(),
        /*security_domain_check_state=*/ValuesIn(kAllSecurityDomainCheckStates),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable)),
    &ParamInfoToString);

// When key fetch completes with no keys and the security domain check is still
// in flight or failed, the state is not available.
INSTANTIATE_TEST_SUITE_P(
    SecurityDomainCheckIncompleteOrFailed,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(true),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Values(true),
        /*are_keys_available=*/Values(false),
        /*security_domain_check_state=*/
        Values(SecurityDomainCheckState::kInFlight,
               SecurityDomainCheckState::kDomainCheckError),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable)),
    &ParamInfoToString);

// When key fetch completes with no keys and the security domain is empty,
// on-device encryption is not enabled.
INSTANTIATE_TEST_SUITE_P(
    KeysNotAvailableAndDomainEmpty,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(true),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Values(true),
        /*are_keys_available=*/Values(false),
        /*security_domain_check_state=*/
        Values(SecurityDomainCheckState::kDomainEmpty),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled)),
    &ParamInfoToString);

// When key fetch completes with no keys and the security domain is not empty,
// the device is not ready.
INSTANTIATE_TEST_SUITE_P(
    KeysNotAvailableAndDomainNotEmpty,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(true),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Values(true),
        /*are_keys_available=*/Values(false),
        /*security_domain_check_state=*/
        Values(SecurityDomainCheckState::kDomainNotEmpty),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kDeviceNotReady)),
    &ParamInfoToString);

// When key fetch completes with available keys, the device is ready.
INSTANTIATE_TEST_SUITE_P(
    KeysAvailable,
    PasskeyTrustedVaultOnDeviceEncryptionStateTrackerStateTest,
    Combine(
        /*account_state=*/Values(AccountState::kSignedIn),
        /*is_sync_engine_initialized=*/Values(true),
        /*selected_sync_types=*/
        Values(SelectedSyncTypes::kPasswordsOnly,
               SelectedSyncTypes::kSyncEverything),
        /*is_key_fetch_completed=*/Values(true),
        /*are_keys_available=*/Values(true),
        /*security_domain_check_state=*/ValuesIn(kAllSecurityDomainCheckStates),
        /*expected_state=*/
        Values(OnDeviceEncryptionState::kDeviceReady)),
    &ParamInfoToString);

class PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest
    : public ::testing::Test {
 public:
  void SetUp() override {
    CachingSecurityDomainChecker::RegisterProfilePrefs(
        pref_service_.registry());
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, {syncer::UserSelectableType::kPasswords});
  }

 protected:
  std::unique_ptr<PasskeyTrustedVaultOnDeviceEncryptionStateTracker>
  CreateTracker(SecurityDomainCheckState domain_check_state,
                int* domain_check_count = nullptr) {
    return PasskeyTrustedVaultOnDeviceEncryptionStateTracker::CreateForTesting(
        &sync_service_, &trusted_vault_client_, &pref_service_,
        CreateCheckIsSecurityDomainEmptyCallback(domain_check_state,
                                                 domain_check_count));
  }

  void PopulateDomainEmptyCache() {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
    ASSERT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    ASSERT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple pref_service_;
  syncer::TestSyncService sync_service_;
  trusted_vault::FakeTrustedVaultClient trusted_vault_client_;
  StrictMock<MockOnDeviceEncryptionStateTrackerObserver> observer_;
};

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       TransitionsFromNotReadyToReadyWhenKeysChange) {
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceNotReady);

  base::ScopedObservation<OnDeviceEncryptionStateTracker,
                          OnDeviceEncryptionStateTracker::Observer>
      observation(&observer_);
  observation.Observe(tracker.get());

  // Storing keys triggers OnTrustedVaultKeysChanged(), which resets cached
  // state to kOnDeviceEncryptionStateNotAvailable while re-fetching.
  EXPECT_CALL(
      observer_,
      OnDeviceEncryptionStateChanged(
          OnDeviceEncryptionState::kDeviceNotReady,
          OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable));
  trusted_vault_client_.StoreKeys(sync_service_.GetAccountInfo().gaia,
                                  GetTestKeys(), /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);

  EXPECT_CALL(observer_,
              OnDeviceEncryptionStateChanged(
                  OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable,
                  OnDeviceEncryptionState::kDeviceReady));
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       NotifiesWhenFetchKeysFollowsKeyRotation) {
  const std::vector<std::vector<uint8_t>> kInitialKeys = GetTestKeys();
  const std::vector<std::vector<uint8_t>> kRotatedKeys = {kInitialKeys[0],
                                                          {4, 5, 6}};
  const CoreAccountInfo account_info = sync_service_.GetAccountInfo();

  trusted_vault_client_.StoreKeys(account_info.gaia, kInitialKeys,
                                  /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);

  base::ScopedObservation<OnDeviceEncryptionStateTracker,
                          OnDeviceEncryptionStateTracker::Observer>
      observation(&observer_);
  observation.Observe(tracker.get());

  // Rotate keys on the server, mark local keys as stale, and trigger a
  // `FetchKeys()` call that downloads the rotated keys.
  trusted_vault_client_.server()->StoreKeysOnServer(account_info.gaia,
                                                    kRotatedKeys);
  trusted_vault_client_.MarkLocalKeysAsStale(account_info, base::DoNothing());
  trusted_vault_client_.FetchKeys(account_info, base::DoNothing());
  EXPECT_EQ(trusted_vault_client_.GetStoredKeys(account_info.gaia),
            kInitialKeys);

  // Completing the `FetchKeys()` call notifies observers via
  // `OnTrustedVaultKeysChanged()`, which resets cached state while re-fetching.
  EXPECT_CALL(
      observer_,
      OnDeviceEncryptionStateChanged(
          OnDeviceEncryptionState::kDeviceReady,
          OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable));
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(trusted_vault_client_.GetStoredKeys(account_info.gaia),
            kRotatedKeys);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);

  EXPECT_CALL(observer_,
              OnDeviceEncryptionStateChanged(
                  OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable,
                  OnDeviceEncryptionState::kDeviceReady));
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest, SyncShutdown) {
  trusted_vault_client_.StoreKeys(sync_service_.GetAccountInfo().gaia,
                                  GetTestKeys(), /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);

  sync_service_.Shutdown();
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       CancelsInFlightFetchOnSyncShutdown) {
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  sync_service_.Shutdown();
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
  EXPECT_FALSE(pref_service_.HasPrefPath(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState));
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       UsesCachedResultWithin24HoursAndRefreshesAfter) {
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
    EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  }

  task_environment_.FastForwardBy(base::Hours(23));
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  }

  task_environment_.FastForwardBy(base::Hours(1));
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
    EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kDeviceNotReady);
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
  }
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       CachesDomainNotEmptyAndHasKeysResults) {
  int domain_check_count = 0;
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty,
                                 &domain_check_count);
    EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kDeviceNotReady);
  }
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty,
                                 &domain_check_count);
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kDeviceNotReady);
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
    EXPECT_EQ(domain_check_count, 1);

    // Storing keys invalidates cache and completes without a domain check.
    trusted_vault_client_.StoreKeys(sync_service_.GetAccountInfo().gaia,
                                    GetTestKeys(), /*last_key_version=*/1,
                                    /*trigger=*/std::nullopt);
    EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kDeviceReady);
  }
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty,
                               &domain_check_count);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
  EXPECT_EQ(domain_check_count, 1);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       CancelsInFlightFetchWhenKeysChange) {
  int domain_check_count = 0;
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty,
                               &domain_check_count);

  trusted_vault_client_.StoreKeys(sync_service_.GetAccountInfo().gaia,
                                  GetTestKeys(), /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
  EXPECT_EQ(domain_check_count, 0);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       CachesDomainCheckErrorFor24Hours) {
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainCheckError);
    EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);

    // Subsequent sync updates reuse the cached `kUnknown` result.
    sync_service_.FireStateChanged();
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  }

  task_environment_.FastForwardBy(base::Hours(23));
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  }

  task_environment_.FastForwardBy(base::Hours(1));
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       RefreshesWhenCachedStateIsInvalid) {
  PopulateDomainEmptyCache();

  // Future check timestamp is treated as invalid and cleared before fetching.
  pref_service_.SetTime(prefs::kOnDeviceEncryptionPasskeyLastKeyCheckTime,
                        base::Time::Now() + base::Hours(1));
  {
    auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
    EXPECT_FALSE(pref_service_.HasPrefPath(
        prefs::kOnDeviceEncryptionPasskeyLastKeyCheckTime));
    EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
    EXPECT_EQ(tracker->GetEncryptionState(),
              OnDeviceEncryptionState::kDeviceNotReady);
    EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
  }

  // Out-of-range cached enum state is also ignored and refreshed.
  pref_service_.SetInteger(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState, -1);
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 3);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       ClearsCacheOnSignOutAndAccountSwitch) {
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);

  sync_service_.SetSignedOut();
  sync_service_.FireStateChanged();
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileNotSignedIn);

  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service_.FireStateChanged();
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);

  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin,
                            CreateOtherAccount());
  sync_service_.FireStateChanged();
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 3);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       CancelsInFlightFetchOnAccountSwitch) {
  const CoreAccountInfo other_account = CreateOtherAccount();
  trusted_vault_client_.StoreKeys(other_account.gaia, GetTestKeys(),
                                  /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  int domain_check_count = 0;
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty,
                               &domain_check_count);

  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin, other_account);
  sync_service_.FireStateChanged();
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
  EXPECT_EQ(domain_check_count, 0);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       ClearsCacheOnSignedOutStartup) {
  PopulateDomainEmptyCache();

  sync_service_.SetSignedOut();
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileNotSignedIn);
  EXPECT_FALSE(pref_service_.HasPrefPath(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState));
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       DoesNotReuseCachedResultForDifferentAccountAcrossRestarts) {
  PopulateDomainEmptyCache();

  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin,
                            CreateOtherAccount());
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceNotReady);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       DefersFetchUntilSyncActive) {
  sync_service_.SetPersistentAuthError();
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileSignInPending);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 0);

  sync_service_.ClearAuthError();
  sync_service_.FireStateChanged();
  sync_service_.FireStateChanged();
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       DoesNotOverwritePreconditionStateIfSyncPausesMidFetch) {
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);

  sync_service_.SetPersistentAuthError();
  sync_service_.FireStateChanged();
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileSignInPending);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileSignInPending);

  sync_service_.ClearAuthError();
  sync_service_.FireStateChanged();
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 2);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       DoesNotOverwritePreconditionStateIfSyncPausesMidDomainCheck) {
  base::OnceCallback<void(std::optional<bool>)> domain_callback;
  auto tracker =
      PasskeyTrustedVaultOnDeviceEncryptionStateTracker::CreateForTesting(
          &sync_service_, &trusted_vault_client_, &pref_service_,
          base::BindLambdaForTesting(
              [&](const CoreAccountInfo&,
                  base::OnceCallback<void(std::optional<bool>)> cb) {
                domain_callback = std::move(cb);
              }));
  ASSERT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());

  sync_service_.SetPersistentAuthError();
  sync_service_.FireStateChanged();
  ASSERT_TRUE(domain_callback);
  std::move(domain_callback).Run(true);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileSignInPending);
  EXPECT_FALSE(pref_service_.HasPrefPath(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState));
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       ClearsCacheWhenKeysChangeWhileSyncPaused) {
  PopulateDomainEmptyCache();

  sync_service_.SetPersistentAuthError();
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainEmpty);
  trusted_vault_client_.StoreKeys(sync_service_.GetAccountInfo().gaia,
                                  GetTestKeys(), /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kProfileSignInPending);
  EXPECT_FALSE(pref_service_.HasPrefPath(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState));
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       PreservesCacheAcrossTransientSyncGates) {
  PopulateDomainEmptyCache();

  sync_service_.SetMaxTransportState(
      syncer::SyncService::TransportState::INITIALIZING);
  auto tracker = CreateTracker(SecurityDomainCheckState::kDomainNotEmpty);

  sync_service_.SetMaxTransportState(
      syncer::SyncService::TransportState::ACTIVE);
  sync_service_.SetPersistentAuthError();
  sync_service_.FireStateChanged();

  sync_service_.ClearAuthError();
  sync_service_.GetUserSettings()->SetSelectedTypes(/*sync_everything=*/false,
                                                    {});
  sync_service_.FireStateChanged();

  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kPasswords});
  sync_service_.FireStateChanged();

  EXPECT_EQ(tracker->GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);

  sync_service_.Shutdown();
  EXPECT_TRUE(pref_service_.HasPrefPath(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       UsesTrustedVaultClientWhenNotEnrolled) {
  trusted_vault_client_.SetIsEnrolled(false);
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker tracker(
      &sync_service_, &trusted_vault_client_, &pref_service_);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  EXPECT_EQ(pref_service_.GetInteger(
                prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState),
            static_cast<int>(
                CachingSecurityDomainChecker::CachedState::kNoKeysDomainEmpty));

  // The result is cached, so plain sync updates and restarts do not re-fetch.
  sync_service_.FireStateChanged();
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker second_tracker(
      &sync_service_, &trusted_vault_client_, &pref_service_);
  EXPECT_EQ(second_tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled);
  EXPECT_EQ(trusted_vault_client_.fetch_count(), 1);
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       UsesTrustedVaultClientWhenEnrolled) {
  trusted_vault_client_.SetIsEnrolled(true);
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker tracker(
      &sync_service_, &trusted_vault_client_, &pref_service_);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceNotReady);
  EXPECT_EQ(
      pref_service_.GetInteger(
          prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState),
      static_cast<int>(
          CachingSecurityDomainChecker::CachedState::kNoKeysDomainNotEmpty));

  // Subsequent sync updates reuse the cached result without re-querying.
  sync_service_.FireStateChanged();
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       UsesTrustedVaultClientWhenEnrollmentStatusUnknown) {
  trusted_vault_client_.SetIsEnrolled(
      /*is_enrolled=*/true,
      trusted_vault::TrustedVaultClient::Staleness::kUnknown);
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker tracker(
      &sync_service_, &trusted_vault_client_, &pref_service_);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
  EXPECT_EQ(
      pref_service_.GetInteger(
          prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState),
      static_cast<int>(CachingSecurityDomainChecker::CachedState::kUnknown));

  // Subsequent sync updates reuse the cached result without re-querying.
  sync_service_.FireStateChanged();
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       UsesTrustedVaultClientWhenEnrollmentStatusStale) {
  trusted_vault_client_.SetIsEnrolled(
      /*is_enrolled=*/true,
      trusted_vault::TrustedVaultClient::Staleness::kStale);
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker tracker(
      &sync_service_, &trusted_vault_client_, &pref_service_);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 1);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
  EXPECT_EQ(
      pref_service_.GetInteger(
          prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState),
      static_cast<int>(CachingSecurityDomainChecker::CachedState::kUnknown));
}

TEST_F(PasskeyTrustedVaultOnDeviceEncryptionStateTrackerTest,
       DoesNotQueryIsEnrolledWhenKeysAvailable) {
  trusted_vault_client_.StoreKeys(sync_service_.GetAccountInfo().gaia,
                                  GetTestKeys(), /*last_key_version=*/1,
                                  /*trigger=*/std::nullopt);
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker tracker(
      &sync_service_, &trusted_vault_client_, &pref_service_);
  EXPECT_TRUE(trusted_vault_client_.CompleteAllPendingRequests());
  EXPECT_EQ(tracker.GetEncryptionState(),
            OnDeviceEncryptionState::kDeviceReady);
  EXPECT_EQ(trusted_vault_client_.is_enrolled_call_count(), 0);
}
#endif

}  // namespace

}  // namespace password_manager
