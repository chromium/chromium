// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/extensions/scoped_test_mv2_enabler.h"
#include "chrome/browser/extensions/sync/account_extension_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/test/integration/extensions_helper.h"
#include "chrome/browser/sync/test/integration/fake_server_match_status_checker.h"
#include "chrome/browser/sync/test/integration/single_client_status_change_checker.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/service/sync_service_impl.h"
#include "components/sync/test/fake_server.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_launcher.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace {

using extensions_helper::DisableExtension;
using extensions_helper::GetInstalledExtensions;
using extensions_helper::InstallExtension;
using extensions_helper::InstallExtensionForAllProfiles;

std::ostream& operator<<(std::ostream& os,
                         const base::flat_set<std::string>& set) {
  os << "{";
  for (const std::string& element : set) {
    os << element << ", ";
  }
  os << "}";
  return os;
}

base::flat_set<std::string> GetRemoteExtensionIds(
    fake_server::FakeServer* fake_server) {
  std::vector<sync_pb::SyncEntity> entities =
      fake_server->GetSyncEntitiesByDataType(syncer::EXTENSIONS);
  return base::MakeFlatSet<std::string>(
      entities,
      /*comp=*/{}, /*proj=*/[](const sync_pb::SyncEntity& e) {
        return e.specifics().extension().id();
      });
}

// Checks if server extension IDs match the IDs provided in the constructor.
class TestServerExtensionIds
    : public fake_server::FakeServerMatchStatusChecker {
 public:
  TestServerExtensionIds(fake_server::FakeServer* fake_server,
                         base::flat_set<std::string> extension_ids)
      : FakeServerMatchStatusChecker(fake_server),
        expected_extension_ids_(extension_ids) {}

  // FakeServerMatchStatusChecker:
  bool IsExitConditionSatisfied(std::ostream* os) override {
    base::flat_set<std::string> actual_extension_ids =
        GetRemoteExtensionIds(fake_server());
    *os << "Expected ids in fake server: " << expected_extension_ids_
        << ". Actual ids " << actual_extension_ids << ".";
    return expected_extension_ids_ == actual_extension_ids;
  }

 private:
  base::flat_set<std::string> expected_extension_ids_;
};

class SingleClientExtensionsSyncTest
    : public SyncTest,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  SingleClientExtensionsSyncTest() : SyncTest(SINGLE_CLIENT) {}
  ~SingleClientExtensionsSyncTest() override = default;

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

 private:
  // TODO(https://crbug.com/40804030): Remove when these tests use only MV3
  // extensions.
  extensions::ScopedTestMV2Enabler mv2_enabler_;
};

INSTANTIATE_TEST_SUITE_P(,
                         SingleClientExtensionsSyncTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientExtensionsSyncTest, StartWithNoExtensions) {
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(TestServerExtensionIds(GetFakeServer(), {}).Wait());
}

IN_PROC_BROWSER_TEST_P(SingleClientExtensionsSyncTest,
                       StartWithSomeExtensions) {
  ASSERT_TRUE(SetupClients());

  std::string id0 = InstallExtension(GetProfile(0), 0);
  std::string id1 = InstallExtension(GetProfile(0), 1);

  ASSERT_TRUE(SetupSync());

  // Add one more extension after enabling sync, to ensure there's something to
  // wait for.
  std::string id2 = InstallExtension(GetProfile(0), 2);

  if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly) {
    // Only the extension that was added after syncing was turned on should
    // arrive on the server.
    EXPECT_TRUE(TestServerExtensionIds(GetFakeServer(), {id2}).Wait());
  } else {
    EXPECT_TRUE(
        TestServerExtensionIds(GetFakeServer(), {id0, id1, id2}).Wait());
  }
}

IN_PROC_BROWSER_TEST_P(SingleClientExtensionsSyncTest, InstallSomeExtensions) {
  ASSERT_TRUE(SetupSync());

  std::string id0 = InstallExtension(GetProfile(0), 0);
  std::string id1 = InstallExtension(GetProfile(0), 1);
  std::string id2 = InstallExtension(GetProfile(0), 2);

  ASSERT_TRUE(TestServerExtensionIds(GetFakeServer(), {id0, id1, id2}).Wait());
}

// Waits until the number of installed extensions in `profile` equals
// `expected_count`. `profile` must be non-null and must outlive `this`.
class InstalledExtensionCountChecker : public SingleClientStatusChangeChecker {
 public:
  InstalledExtensionCountChecker(syncer::SyncServiceImpl* service,
                                 Profile* profile,
                                 size_t expected_count)
      : SingleClientStatusChangeChecker(service),
        profile_(CHECK_DEREF(profile)),
        expected_count_(expected_count) {}

  // SingleClientStatusChangeChecker:
  bool IsExitConditionSatisfied(std::ostream* os) override {
    const size_t actual_count = GetInstalledExtensions(&profile_.get()).size();
    *os << "Waiting for profile to have " << expected_count_
        << " extensions; actual count " << actual_count;
    return actual_count == expected_count_;
  }

 private:
  const raw_ref<Profile> profile_;
  const size_t expected_count_;
};

// Tests the case of an uninstall from the server conflicting with a local
// modification, which we expect to be resolved in favor of the uninstall.
IN_PROC_BROWSER_TEST_P(SingleClientExtensionsSyncTest, UninstallWinsConflicts) {
  ASSERT_TRUE(SetupSync());
  std::string id0 = InstallExtension(GetProfile(0), 0);
  ASSERT_TRUE(TestServerExtensionIds(GetFakeServer(), {id0}).Wait());

  std::vector<sync_pb::SyncEntity> server_extensions =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::EXTENSIONS);
  ASSERT_EQ(1ul, server_extensions.size());

  // Reject commits temporarily so the local modification cannot overwrite the
  // server tombstone before the remote deletion is downloaded.
  GetFakeServer()->TriggerCommitError(sync_pb::SyncEnums::TRANSIENT_ERROR);

  // Modify the extension in the local profile to cause a conflict.
  DisableExtension(GetProfile(0), 0);
  ASSERT_EQ(1u, GetInstalledExtensions(GetProfile(0)).size());

  // Simulate a concurrent delete at the server.
  std::unique_ptr<syncer::LoopbackServerEntity> tombstone(
      syncer::PersistentTombstoneEntity::CreateFromEntity(
          server_extensions[0]));
  GetFakeServer()->InjectEntity(std::move(tombstone));

  // Expect the extension to get uninstalled locally.
  EXPECT_TRUE(InstalledExtensionCountChecker(GetSyncService(0), GetProfile(0),
                                             /*expected_count=*/0u)
                  .Wait());
  GetFakeServer()->TriggerCommitError(sync_pb::SyncEnums::SUCCESS);
  EXPECT_TRUE(GetInstalledExtensions(GetProfile(0)).empty());

  // Expect the extension to remain uninstalled at the server.
  server_extensions =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::EXTENSIONS);
  EXPECT_EQ(0ul, server_extensions.size());
}

// TODO(crbug.com/328400930): Investigate why these tests fail on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
class SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest
    : public SyncTest {
 public:
  SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest()
      : SyncTest(SINGLE_CLIENT) {
    scoped_feature_list_.InitWithFeatureState(
        switches::kMigrateSyncingUserToSignedIn, !content::IsPreTest());
  }

  // The value doesn't matter, since the tests use SetupSyncWithMode(..) to
  // explicitly pick Sync-the-feature or Sync-the-transport.
  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return SetupSyncMode::kSyncTheFeature;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    PRE_PRE_ShouldDeduplicateLocalAndAccountExtension) {
  ASSERT_TRUE(SetupClients());

  extensions::ExtensionId extension_id = InstallExtension(GetProfile(0), 0);
  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  ASSERT_TRUE(SetupSyncWithMode(SetupSyncMode::kSyncTheFeature));
  ASSERT_THAT(GetRemoteExtensionIds(GetFakeServer()),
              testing::ElementsAre(extension_id));

  // For some reason, the extension is not yet marked as
  // `kAccountInstalledLocally` at this point.
  ASSERT_EQ(extensions::AccountExtensionTracker::AccountExtensionType::kLocal,
            extensions::AccountExtensionTracker::Get(GetProfile(0))
                ->GetAccountExtensionType(extension_id));
}

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    PRE_ShouldDeduplicateLocalAndAccountExtension) {
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  // The extension is now marked as `kAccountInstalledLocally` since the same
  // extension was also on the server (uploaded during initial sync in the PRE_
  // test).
  EXPECT_EQ(
      extensions::AccountExtensionTracker::AccountExtensionType::
          kAccountInstalledLocally,
      extensions::AccountExtensionTracker::Get(GetProfile(0))
          ->GetAccountExtensionType(extensions_helper::GetExtensionId(0)));
}

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    ShouldDeduplicateLocalAndAccountExtension) {
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  // The extension is now marked as `kAccountInstalledSignedIn` after the
  // migration.
  EXPECT_EQ(
      extensions::AccountExtensionTracker::AccountExtensionType::
          kAccountInstalledSignedIn,
      extensions::AccountExtensionTracker::Get(GetProfile(0))
          ->GetAccountExtensionType(extensions_helper::GetExtensionId(0)));
}

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    PRE_ShouldNotDeduplicateLocalExtension) {
  ASSERT_TRUE(SetupClients());

  extensions::ExtensionId extension_id = InstallExtension(GetProfile(0), 0);
  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  ASSERT_TRUE(SignIn());
  ASSERT_THAT(GetRemoteExtensionIds(GetFakeServer()), testing::IsEmpty());

  ASSERT_EQ(extensions::AccountExtensionTracker::AccountExtensionType::kLocal,
            extensions::AccountExtensionTracker::Get(GetProfile(0))
                ->GetAccountExtensionType(extension_id));
}

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    ShouldNotDeduplicateLocalExtension) {
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  // The extension is not marked as `kAccountInstalledSignedIn`.
  EXPECT_EQ(
      extensions::AccountExtensionTracker::AccountExtensionType::kLocal,
      extensions::AccountExtensionTracker::Get(GetProfile(0))
          ->GetAccountExtensionType(extensions_helper::GetExtensionId(0)));
}

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    PRE_ShouldNotDeduplicateAccountExtension) {
  ASSERT_TRUE(SetupSync());

  extensions::ExtensionId extension_id = InstallExtension(GetProfile(0), 0);
  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  ASSERT_EQ(extensions::AccountExtensionTracker::AccountExtensionType::
                kAccountInstalledSignedIn,
            extensions::AccountExtensionTracker::Get(GetProfile(0))
                ->GetAccountExtensionType(extension_id));
}

IN_PROC_BROWSER_TEST_F(
    SingleClientExtensionsMigrateSyncingUserToSignedInSyncTest,
    ShouldNotDeduplicateAccountExtension) {
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  ASSERT_THAT(extensions_helper::GetInstalledExtensions(GetProfile(0)),
              testing::ElementsAre(0));

  EXPECT_EQ(
      extensions::AccountExtensionTracker::AccountExtensionType::
          kAccountInstalledSignedIn,
      extensions::AccountExtensionTracker::Get(GetProfile(0))
          ->GetAccountExtensionType(extensions_helper::GetExtensionId(0)));
}

class SingleClientExtensionsExplicitSigninSyncTest : public SyncTest {
 public:
  SingleClientExtensionsExplicitSigninSyncTest() : SyncTest(SINGLE_CLIENT) {}

  // The value doesn't matter, since the tests use SetupSyncWithMode(..) to
  // explicitly pick Sync-the-feature or Sync-the-transport.
  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return SetupSyncMode::kSyncTheFeature;
  }
};

IN_PROC_BROWSER_TEST_F(SingleClientExtensionsExplicitSigninSyncTest,
                       PRE_ExtensionsEnabledDefaultValue) {
  ASSERT_TRUE(SignIn());

  // Simulate signing in before explicit sign-in for extensions was launched.
  const GaiaId gaia_id = GetSyncService(0)->GetSyncAccountInfoForPrefs().gaia;
  SigninPrefs(*GetProfile(0)->GetPrefs())
      .SetExtensionsExplicitBrowserSignin(gaia_id, false);

  ASSERT_FALSE(GetSyncService(0)->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kExtensions));
}

IN_PROC_BROWSER_TEST_F(SingleClientExtensionsExplicitSigninSyncTest,
                       ExtensionsEnabledDefaultValue) {
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  // Syncing extensions is turned off by default for pre-existing sessions.
  EXPECT_FALSE(GetSyncService(0)->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kExtensions));
}

IN_PROC_BROWSER_TEST_F(SingleClientExtensionsExplicitSigninSyncTest,
                       ExtensionsEnabledAfterSignIn) {
  // When the user signs in, extensions should always be available. See
  // `PrimaryAccountManager::SetExplicitBrowserSigninPrefs()`.
  ASSERT_TRUE(SignIn());

  EXPECT_TRUE(GetSyncService(0)->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kExtensions));
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace
