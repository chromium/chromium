// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/skyvault/file_location_utils.h"

#include "base/check_deref.h"
#include "chrome/browser/ash/drive/drive_integration_service.h"
#include "chrome/browser/ash/drive/drive_integration_service_factory.h"
#include "chrome/browser/ash/file_manager/path_util.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_type.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/gaia_id.h"

namespace policy::local_user_files {

namespace {

const user_manager::User& ActiveUser() {
  return CHECK_DEREF(user_manager::UserManager::Get()->GetActiveUser());
}

}  // namespace

using FileLocationUtilsTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(FileLocationUtilsTest, ResolveGoogleDrive) {
  auto* drive_integration_service =
      drive::DriveIntegrationServiceFactory::FindForProfile(
          browser()->GetProfile());
  ASSERT_FALSE(drive_integration_service->GetMountPointPath().empty());
  EXPECT_EQ(drive_integration_service->GetMountPointPath()
                .AppendASCII("root")
                .AppendASCII("folder"),
            ResolvePath(ActiveUser(), "${google_drive}/folder"));
  EXPECT_EQ(drive_integration_service->GetMountPointPath().AppendASCII("root"),
            GetGoogleDriveRoot(browser()->GetProfile()));
  drive_integration_service->SetEnabled(false);
  EXPECT_EQ(base::FilePath(),
            ResolvePath(ActiveUser(), "${google_drive}/folder"));
  EXPECT_EQ(base::FilePath(), GetGoogleDriveRoot(browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(FileLocationUtilsTest, ResolveODFS) {
  // Even without mounted ODFS, it should be resolved to the virtual path.
  EXPECT_EQ(GetODFSVirtualPath(),
            ResolvePath(ActiveUser(), "${microsoft_onedrive}"));
}

IN_PROC_BROWSER_TEST_F(FileLocationUtilsTest, ResolveRegular) {
  EXPECT_EQ(base::FilePath("/some/path"),
            ResolvePath(ActiveUser(), "/some/path"));
}

IN_PROC_BROWSER_TEST_F(FileLocationUtilsTest, ResolveEmpty) {
  EXPECT_EQ(file_manager::util::GetDownloadsFolder(ActiveUser()),
            ResolvePath(ActiveUser(), ""));
}

IN_PROC_BROWSER_TEST_F(FileLocationUtilsTest, ResolveForSecondaryUser) {
  Profile* primary_profile = browser()->GetProfile();
  const user_manager::User& primary_user =
      CHECK_DEREF(ash::BrowserContextHelper::Get()->GetUserByBrowserContext(
          primary_profile));
  ASSERT_EQ(&primary_user, user_manager::UserManager::Get()->GetPrimaryUser());

  const AccountId secondary_account_id = AccountId::FromUserEmailGaiaId(
      "secondary@example.com", GaiaId("123456789"));
  ASSERT_TRUE(user_manager::UserManager::Get()->EnsureUser(
      secondary_account_id, user_manager::UserType::kRegular,
      /*is_ephemeral=*/false));
  user_manager::KnownUser known_user(g_browser_process->local_state());
  known_user.SetProfileRequiresPolicy(
      secondary_account_id,
      user_manager::ProfileRequiresPolicy::kNoPolicyRequired);
  const std::string secondary_hash =
      user_manager::TestHelper::GetFakeUsernameHash(secondary_account_id);
  session_manager::SessionManager::Get()->CreateSession(
      secondary_account_id, secondary_hash,
      /*new_user=*/false,
      /*has_active_session=*/false);
  Profile& secondary_profile = profiles::testing::CreateProfileSync(
      g_browser_process->profile_manager(),
      ash::BrowserContextHelper::Get()->GetBrowserContextPathByUserIdHash(
          secondary_hash));
  ASSERT_NE(primary_profile, &secondary_profile);

  const user_manager::User& secondary_user = CHECK_DEREF(
      user_manager::UserManager::Get()->FindUser(secondary_account_id));
  ASSERT_EQ(&secondary_user, user_manager::UserManager::Get()->GetActiveUser());

  auto* primary_drive_service =
      drive::DriveIntegrationServiceFactory::FindForProfile(primary_profile);
  auto* secondary_drive_service =
      drive::DriveIntegrationServiceFactory::FindForProfile(&secondary_profile);
  ASSERT_TRUE(primary_drive_service);
  ASSERT_TRUE(secondary_drive_service);
  ASSERT_FALSE(primary_drive_service->GetMountPointPath().empty());
  ASSERT_FALSE(secondary_drive_service->GetMountPointPath().empty());
  ASSERT_NE(primary_drive_service->GetMountPointPath(),
            secondary_drive_service->GetMountPointPath());

  EXPECT_EQ(secondary_drive_service->GetMountPointPath()
                .AppendASCII("root")
                .AppendASCII("folder"),
            ResolvePath(secondary_user, "${google_drive}/folder"));
  EXPECT_EQ(secondary_drive_service->GetMountPointPath().AppendASCII("root"),
            GetGoogleDriveRoot(&secondary_profile));
  EXPECT_EQ(primary_drive_service->GetMountPointPath()
                .AppendASCII("root")
                .AppendASCII("folder"),
            ResolvePath(primary_user, "${google_drive}/folder"));
  EXPECT_EQ(primary_drive_service->GetMountPointPath().AppendASCII("root"),
            GetGoogleDriveRoot(primary_profile));

  // Disabling the secondary user's DriveFS must not fall back to the primary
  // user's DriveFS mount.
  secondary_drive_service->SetEnabled(false);
  EXPECT_EQ(base::FilePath(),
            ResolvePath(secondary_user, "${google_drive}/folder"));
  EXPECT_EQ(base::FilePath(), GetGoogleDriveRoot(&secondary_profile));
  EXPECT_EQ(primary_drive_service->GetMountPointPath()
                .AppendASCII("root")
                .AppendASCII("folder"),
            ResolvePath(primary_user, "${google_drive}/folder"));

  // Re-enabling secondary DriveFS and switching back to primary must still
  // resolve each user to their own DriveFS mount.
  secondary_drive_service->SetEnabled(true);
  user_manager::UserManager::Get()->SwitchActiveUser(
      primary_user.GetAccountId());
  ASSERT_EQ(&primary_user, user_manager::UserManager::Get()->GetActiveUser());
  EXPECT_EQ(secondary_drive_service->GetMountPointPath()
                .AppendASCII("root")
                .AppendASCII("folder"),
            ResolvePath(secondary_user, "${google_drive}/folder"));
  EXPECT_EQ(secondary_drive_service->GetMountPointPath().AppendASCII("root"),
            GetGoogleDriveRoot(&secondary_profile));
  EXPECT_EQ(primary_drive_service->GetMountPointPath()
                .AppendASCII("root")
                .AppendASCII("folder"),
            ResolvePath(primary_user, "${google_drive}/folder"));
}

}  // namespace policy::local_user_files
