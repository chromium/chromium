// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/system_web_apps/apps/camera_app/chrome_camera_save_delegate.h"

#include <memory>
#include <string>
#include <string_view>

#include "ash/constants/ash_extension_constants.h"
#include "ash/constants/ash_pref_names.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/test/bind.h"
#include "base/values.h"
#include "chrome/browser/ash/drive/drive_integration_service.h"
#include "chrome/browser/ash/drive/drive_integration_service_factory.h"
#include "chrome/browser/ash/file_manager/path_util.h"
#include "chrome/browser/ash/file_manager/volume.h"
#include "chrome/browser/ash/file_manager/volume_manager.h"
#include "chrome/browser/ash/file_manager/volume_manager_factory.h"
#include "chrome/browser/ash/file_system_provider/fake_extension_provider.h"
#include "chrome/browser/ash/file_system_provider/provided_file_system_info.h"
#include "chrome/browser/ash/file_system_provider/provider_interface.h"
#include "chrome/browser/ash/file_system_provider/service.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chromeos/ash/components/disks/disk_mount_manager.h"
#include "chromeos/ash/components/disks/fake_disk_mount_manager.h"
#include "chromeos/ash/experiences/camera/camera_save_handler.h"
#include "components/account_id/account_id.h"
#include "components/drive/drive_pref_names.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/user_manager/scoped_user_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr char kPrimaryEmail[] = "primary@example.com";
constexpr char kSecondaryEmail[] = "secondary@example.com";
constexpr char kOdfsDisplayName[] = "OneDrive";

class ChromeCameraSaveDelegateTest : public testing::Test {
 public:
  ChromeCameraSaveDelegateTest() = default;
  ChromeCameraSaveDelegateTest(const ChromeCameraSaveDelegateTest&) = delete;
  ChromeCameraSaveDelegateTest& operator=(const ChromeCameraSaveDelegateTest&) =
      delete;
  ~ChromeCameraSaveDelegateTest() override = default;

  void SetUp() override {
    ash::disks::DiskMountManager::InitializeForTesting(
        new ash::disks::FakeDiskMountManager);
    profile_ = CreateProfile(base::FilePath("/home/chronos/u-1111111111111111"),
                             kPrimaryEmail, "11111", "salt-primary");
  }

  void TearDown() override {
    secondary_profile_.reset();
    profile_.reset();
    storage::ExternalMountPoints::GetSystemInstance()->RevokeAllFileSystems();
    ash::disks::DiskMountManager::Shutdown();
  }

 protected:
  std::unique_ptr<TestingProfile> CreateProfile(const base::FilePath& path,
                                                std::string_view email,
                                                std::string_view gaia_id,
                                                std::string_view drive_salt) {
    TestingProfile::Builder builder;
    builder.SetPath(path);
    builder.SetProfileName(std::string(email));
    std::unique_ptr<TestingProfile> profile = builder.Build();
    user_manager_->AddUser(
        AccountId::FromUserEmailGaiaId(email, GaiaId(std::string(gaia_id))));
    profile->GetPrefs()->SetString(drive::prefs::kDriveFsProfileSalt,
                                   drive_salt);
    file_manager::VolumeManagerFactory::GetInstance()->SetTestingFactory(
        profile.get(),
        base::BindLambdaForTesting([](content::BrowserContext* context) {
          return std::unique_ptr<KeyedService>(
              std::make_unique<file_manager::VolumeManager>(
                  TestingBrowserProcess::GetGlobal()->local_state(),
                  Profile::FromBrowserContext(context),
                  /*drive_integration_service=*/nullptr,
                  /*power_manager_client=*/nullptr,
                  ash::disks::DiskMountManager::GetInstance(),
                  /*file_system_provider_service=*/nullptr,
                  file_manager::VolumeManager::GetMtpStorageInfoCallback()));
        }));
    return profile;
  }

  void SetManagedSaveLocation(TestingProfile* profile,
                              std::string_view location) {
    profile->GetTestingPrefService()->SetManagedPref(
        ash::prefs::kCameraSaveLocation, base::Value(location));
  }

  void MountOdfs(TestingProfile* profile,
                 std::string_view file_system_id,
                 const base::FilePath& fusebox_mount) {
    auto* fsp_service = ash::file_system_provider::Service::Get(profile);
    ASSERT_TRUE(fsp_service);
    fsp_service->RegisterProvider(
        ash::file_system_provider::FakeExtensionProvider::Create(
            extension_misc::kODFSExtensionId));
    const auto provider_id =
        ash::file_system_provider::ProviderId::CreateFromExtensionId(
            extension_misc::kODFSExtensionId);
    ASSERT_EQ(
        base::File::FILE_OK,
        fsp_service->MountFileSystem(
            provider_id, ash::file_system_provider::MountOptions(
                             std::string(file_system_id), kOdfsDisplayName)));
    const auto infos = fsp_service->GetProvidedFileSystemInfoList(provider_id);
    ASSERT_EQ(1u, infos.size());

    auto* volume_manager = file_manager::VolumeManager::Get(profile);
    ASSERT_TRUE(volume_manager);
    ASSERT_TRUE(volume_manager->AddVolumeForTesting(
        file_manager::Volume::CreateForProvidedFileSystem(
            infos[0], file_manager::MOUNT_CONTEXT_USER, fusebox_mount)));
  }

  content::BrowserTaskEnvironment task_environment_;
  user_manager::TypedScopedUserManager<ash::FakeChromeUserManager>
      user_manager_{std::make_unique<ash::FakeChromeUserManager>()};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<TestingProfile> secondary_profile_;
};

TEST_F(ChromeCameraSaveDelegateTest, GetDestination) {
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(CameraSaveHandler::FileSaveDestination::kLocal,
              delegate.GetDestination());
  }

  // Unmanaged pref values must be ignored.
  profile_->GetPrefs()->SetString(ash::prefs::kCameraSaveLocation,
                                  "${google_drive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(CameraSaveHandler::FileSaveDestination::kLocal,
              delegate.GetDestination());
  }

  SetManagedSaveLocation(profile_.get(), "");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(CameraSaveHandler::FileSaveDestination::kLocal,
              delegate.GetDestination());
  }

  SetManagedSaveLocation(profile_.get(), "invalid/${google_drive}");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(CameraSaveHandler::FileSaveDestination::kLocal,
              delegate.GetDestination());
  }

  SetManagedSaveLocation(profile_.get(), "${google_drive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(CameraSaveHandler::FileSaveDestination::kGoogleDrive,
              delegate.GetDestination());
  }

  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(CameraSaveHandler::FileSaveDestination::kOneDrive,
              delegate.GetDestination());
  }
}

TEST_F(ChromeCameraSaveDelegateTest, GetMyFilesFolder) {
  ChromeCameraSaveDelegate impl(profile_.get());
  CameraSaveHandler::Delegate& delegate = impl;
  EXPECT_EQ(file_manager::util::GetMyFilesFolderForProfile(profile_.get()),
            delegate.GetMyFilesFolder());
}

TEST_F(ChromeCameraSaveDelegateTest, GetGoogleDriveRoot) {
  auto* drive_service =
      drive::DriveIntegrationServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(drive_service);
  drive_service->SetEnabled(true);
  ASSERT_FALSE(drive_service->GetMountPointPath().empty());

  SetManagedSaveLocation(profile_.get(), "${google_drive}/Camera");
  ChromeCameraSaveDelegate impl(profile_.get());
  CameraSaveHandler::Delegate& delegate = impl;
  EXPECT_EQ(drive_service->GetMountPointPath().Append("root"),
            delegate.GetGoogleDriveRoot());

  drive_service->SetEnabled(false);
  EXPECT_EQ(base::FilePath(), delegate.GetGoogleDriveRoot());
}

TEST_F(ChromeCameraSaveDelegateTest, GetGoogleDriveRootPerProfile) {
  secondary_profile_ =
      CreateProfile(base::FilePath("/home/chronos/u-2222222222222222"),
                    kSecondaryEmail, "22222", "salt-secondary");

  auto* primary_drive =
      drive::DriveIntegrationServiceFactory::GetForProfile(profile_.get());
  auto* secondary_drive = drive::DriveIntegrationServiceFactory::GetForProfile(
      secondary_profile_.get());
  ASSERT_TRUE(primary_drive);
  ASSERT_TRUE(secondary_drive);
  primary_drive->SetEnabled(true);
  secondary_drive->SetEnabled(true);
  ASSERT_FALSE(primary_drive->GetMountPointPath().empty());
  ASSERT_FALSE(secondary_drive->GetMountPointPath().empty());
  ASSERT_NE(primary_drive->GetMountPointPath(),
            secondary_drive->GetMountPointPath());

  SetManagedSaveLocation(profile_.get(), "${google_drive}/Camera");
  SetManagedSaveLocation(secondary_profile_.get(), "${google_drive}/Camera");

  ChromeCameraSaveDelegate primary_impl(profile_.get());
  ChromeCameraSaveDelegate secondary_impl(secondary_profile_.get());
  CameraSaveHandler::Delegate& primary_delegate = primary_impl;
  CameraSaveHandler::Delegate& secondary_delegate = secondary_impl;

  EXPECT_EQ(primary_drive->GetMountPointPath().Append("root"),
            primary_delegate.GetGoogleDriveRoot());
  EXPECT_EQ(secondary_drive->GetMountPointPath().Append("root"),
            secondary_delegate.GetGoogleDriveRoot());

  // Disabling DriveFS for the secondary profile must not fall back to the
  // primary profile's DriveFS root.
  secondary_drive->SetEnabled(false);
  EXPECT_EQ(base::FilePath(), secondary_delegate.GetGoogleDriveRoot());
  EXPECT_EQ(primary_drive->GetMountPointPath().Append("root"),
            primary_delegate.GetGoogleDriveRoot());
}

TEST_F(ChromeCameraSaveDelegateTest, GetFinalPathRelativeToRoot) {
  SetManagedSaveLocation(profile_.get(), "");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(base::FilePath(), delegate.GetFinalPathRelativeToRoot());
  }

  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(base::FilePath(), delegate.GetFinalPathRelativeToRoot());
  }

  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(base::FilePath("Camera"), delegate.GetFinalPathRelativeToRoot());
  }

  // Only one level of nested subfolders is supported.
  SetManagedSaveLocation(profile_.get(), "${google_drive}/Camera/Subfolder");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(base::FilePath("Camera"), delegate.GetFinalPathRelativeToRoot());
  }
}

TEST_F(ChromeCameraSaveDelegateTest, GetOneDriveUploadFolder) {
  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(base::FilePath(), delegate.GetOneDriveUploadFolder());
  }

  const base::FilePath fusebox_mount("/media/fuse/fusebox/fsp.odfs.primary");
  MountOdfs(profile_.get(), "odfs-primary", fusebox_mount);

  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(fusebox_mount.Append("Camera"),
              delegate.GetOneDriveUploadFolder());
  }

  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    EXPECT_EQ(fusebox_mount, delegate.GetOneDriveUploadFolder());
  }
}

TEST_F(ChromeCameraSaveDelegateTest, GetOneDriveUploadFolderPerProfile) {
  secondary_profile_ =
      CreateProfile(base::FilePath("/home/chronos/u-2222222222222222"),
                    kSecondaryEmail, "22222", "salt-secondary");

  // Use distinct file system IDs so system-wide ExternalMountPoints names do
  // not collide when TestingProfiles have no logged-in BrowserContextHelper
  // user mapping (empty username hash suffix).
  const base::FilePath primary_mount("/media/fuse/fusebox/fsp.odfs.primary");
  MountOdfs(profile_.get(), "odfs-primary", primary_mount);

  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}/PrimaryCam");
  SetManagedSaveLocation(secondary_profile_.get(),
                         "${microsoft_onedrive}/SecondaryCam");

  ChromeCameraSaveDelegate primary_impl(profile_.get());
  ChromeCameraSaveDelegate secondary_impl(secondary_profile_.get());
  CameraSaveHandler::Delegate& primary_delegate = primary_impl;
  CameraSaveHandler::Delegate& secondary_delegate = secondary_impl;

  EXPECT_EQ(primary_mount.Append("PrimaryCam"),
            primary_delegate.GetOneDriveUploadFolder());
  EXPECT_EQ(base::FilePath(), secondary_delegate.GetOneDriveUploadFolder());

  const base::FilePath secondary_mount(
      "/media/fuse/fusebox/fsp.odfs.secondary");
  MountOdfs(secondary_profile_.get(), "odfs-secondary", secondary_mount);
  EXPECT_EQ(secondary_mount.Append("SecondaryCam"),
            secondary_delegate.GetOneDriveUploadFolder());
}

TEST_F(ChromeCameraSaveDelegateTest, CancelUploadsWhenEmpty) {
  SetManagedSaveLocation(profile_.get(), "${microsoft_onedrive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    delegate.CancelUploads();
  }

  SetManagedSaveLocation(profile_.get(), "${google_drive}/Camera");
  {
    ChromeCameraSaveDelegate impl(profile_.get());
    CameraSaveHandler::Delegate& delegate = impl;
    delegate.CancelUploads();
  }
}

}  // namespace
