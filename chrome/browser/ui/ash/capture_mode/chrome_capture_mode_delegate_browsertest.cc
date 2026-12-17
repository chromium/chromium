// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/capture_mode/chrome_capture_mode_delegate.h"

#include <optional>
#include <string>
#include <utility>

#include "ash/capture_mode/capture_mode_controller.h"
#include "ash/constants/ash_features.h"
#include "ash/public/cpp/capture_mode/capture_mode_test_api.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shell.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/ash/file_manager/file_manager_test_util.h"
#include "chrome/browser/ash/login/login_manager_test.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "chrome/browser/ui/ash/login/user_adding_screen.h"
#include "chrome/browser/ui/ash/session/session_controller_client_impl.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "components/accessibility/ocr/test/fake_optical_character_recognizer.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/user.h"
#include "content/public/test/browser_test.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "storage/browser/file_system/async_file_util.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace {

AccountId GetAccountIdForProfile(Profile* profile) {
  const user_manager::User* user =
      ash::BrowserContextHelper::Get()->GetUserByBrowserContext(profile);
  return user ? user->GetAccountId() : EmptyAccountId();
}

}  // namespace

class ChromeCaptureModeDelegateBrowserTest
    : public InProcessBrowserTest,
      public screen_ai::ScreenAIInstallState::Observer {
 public:
  ChromeCaptureModeDelegateBrowserTest() = default;
  ChromeCaptureModeDelegateBrowserTest(
      const ChromeCaptureModeDelegateBrowserTest&) = delete;
  ChromeCaptureModeDelegateBrowserTest& operator=(
      const ChromeCaptureModeDelegateBrowserTest&) = delete;
  ~ChromeCaptureModeDelegateBrowserTest() override = default;

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    screen_ai_install_state_observer_.Observe(
        screen_ai::ScreenAIInstallState::GetInstance());
  }

  void TearDownOnMainThread() override {
    // Reset the screen ai install state observer before browser shut down and
    // destruction of the screen_ai::ScreenAIInstallState.
    screen_ai_install_state_observer_.Reset();
  }

  // screen_ai::ScreenAIInstallState::Observer:
  void StateChanged(screen_ai::ScreenAIInstallState::State state) override {
    if (state == screen_ai::ScreenAIInstallState::State::kDownloading) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce([]() {
            screen_ai::ScreenAIInstallState::GetInstance()->SetState(
                screen_ai::ScreenAIInstallState::State::kDownloadFailed);
          }));
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      ash::features::kScannerUpdate};

  // The OCR service is not supported on ChromeOS browser tests, so use an
  // observer to fail the download when requested. Otherwise, the download
  // request will time out.
  base::ScopedObservation<screen_ai::ScreenAIInstallState,
                          screen_ai::ScreenAIInstallState::Observer>
      screen_ai_install_state_observer_{this};
};

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       FileNotRedirected) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Create regular file in downloads.
  const base::FilePath downloads_path =
      delegate->GetUserDefaultDownloadsFolder();
  base::FilePath path;
  base::CreateTemporaryFileInDir(downloads_path, &path);

  // Should not be redirected.
  EXPECT_EQ(path, delegate->RedirectFilePath(path));

  // Successfully finalized to the same location.
  base::test::TestFuture<bool, const base::FilePath&> path_future;
  delegate->FinalizeSavedFile(path_future.GetCallback(), path, gfx::Image(),
                              /*for_video=*/false,
                              GetAccountIdForProfile(browser()->GetProfile()));
  EXPECT_TRUE(path_future.Get<0>());
  EXPECT_EQ(path_future.Get<1>(), path);

  // Cleanup.
  EXPECT_TRUE(base::PathExists(path));
  base::DeleteFile(path);
}

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       OdfsFileRedirected) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;
  // Mount ODFS.
  file_manager::test::FakeProvidedFileSystemOneDrive* provided_file_system =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(
          browser()->GetProfile());
  ASSERT_TRUE(provided_file_system);
  EXPECT_FALSE(delegate->GetOneDriveMountPointPath().empty());
  EXPECT_FALSE(delegate->GetOneDriveVirtualPath().empty());

  // Check that file going to OneDrive will be redirected to /tmp.
  const std::string test_file_name = "capture_mode_delegate.test";
  base::FilePath original_file =
      delegate->GetOneDriveVirtualPath().Append(test_file_name);
  base::FilePath redirected_path = delegate->RedirectFilePath(original_file);
  EXPECT_NE(redirected_path, original_file);
  base::FilePath tmp_dir;
  ASSERT_TRUE(base::GetTempDir(&tmp_dir));
  EXPECT_TRUE(tmp_dir.IsParent(redirected_path));

  // Create the redirected file.
  base::File file(redirected_path,
                  base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());
  file.Close();

  // Check that the file is successfully finalized to different location.
  base::test::TestFuture<bool, const base::FilePath&> path_future;
  delegate->FinalizeSavedFile(path_future.GetCallback(), redirected_path,
                              gfx::Image(), /*for_video=*/false,
                              GetAccountIdForProfile(browser()->GetProfile()));
  EXPECT_TRUE(path_future.Get<0>());

  // Check that file now exists in OneDrive.
  base::test::TestFuture<
      std::unique_ptr<ash::file_system_provider::EntryMetadata>,
      base::File::Error>
      metadata_future;
  provided_file_system->GetMetadata(base::FilePath("/").Append(test_file_name),
                                    {}, metadata_future.GetCallback());
  EXPECT_EQ(base::File::Error::FILE_OK,
            metadata_future.Get<base::File::Error>());

  // Original file was moved.
  EXPECT_FALSE(base::PathExists(redirected_path));

  // Delete the file using delegate.
  base::test::TestFuture<bool> deletion_future;
  delegate->DeleteRemoteFile(path_future.Get<1>(),
                             deletion_future.GetCallback());
  EXPECT_TRUE(deletion_future.Get<0>());

  // Check that file now does not in OneDrive.
  base::test::TestFuture<
      std::unique_ptr<ash::file_system_provider::EntryMetadata>,
      base::File::Error>
      deleted_metadata_future;
  provided_file_system->GetMetadata(base::FilePath("/").Append(test_file_name),
                                    {}, deleted_metadata_future.GetCallback());
  EXPECT_EQ(base::File::Error::FILE_ERROR_NOT_FOUND,
            deleted_metadata_future.Get<base::File::Error>());
}

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       OdfsUploadFailsSynchronously) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;
  // Mount ODFS.
  file_manager::test::FakeProvidedFileSystemOneDrive* provided_file_system =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(
          browser()->GetProfile());
  ASSERT_TRUE(provided_file_system);

  const std::string test_file_name = "capture_mode_delegate_fail.test";
  base::FilePath original_file =
      delegate->GetOneDriveVirtualPath().Append(test_file_name);
  base::FilePath redirected_path = delegate->RedirectFilePath(original_file);
  ASSERT_NE(redirected_path, original_file);

  base::File file(redirected_path,
                  base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());
  file.Close();

  // Revoke the ODFS mount point so OdfsSkyvaultUploader::StartIOTask() fails
  // synchronously during OdfsSkyvaultUploader::Upload(), destroying the upload
  // notification before Upload() returns.
  const base::FilePath mount_path =
      provided_file_system->GetFileSystemInfo().mount_path();
  const std::string mount_point_name = mount_path.BaseName().AsUTF8Unsafe();
  ASSERT_TRUE(
      storage::ExternalMountPoints::GetSystemInstance()->RevokeFileSystem(
          mount_point_name));

  base::test::TestFuture<bool, const base::FilePath&> path_future;
  delegate->FinalizeSavedFile(path_future.GetCallback(), redirected_path,
                              gfx::Image(), /*for_video=*/false,
                              GetAccountIdForProfile(browser()->GetProfile()));
  EXPECT_FALSE(path_future.Get<0>());

  // Re-register the mount point so file_system_provider::Service::Shutdown()
  // can cleanly unmount it during browser teardown.
  ASSERT_TRUE(
      storage::ExternalMountPoints::GetSystemInstance()->RegisterFileSystem(
          mount_point_name, storage::kFileSystemTypeProvided,
          storage::FileSystemMountOption(
              storage::FlushPolicy::FLUSH_ON_COMPLETION),
          mount_path));
}

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       OdfsSubdirFileRedirected) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;
  // Mount ODFS.
  file_manager::test::FakeProvidedFileSystemOneDrive* provided_file_system =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(
          browser()->GetProfile());
  ASSERT_TRUE(provided_file_system);
  EXPECT_FALSE(delegate->GetOneDriveMountPointPath().empty());
  EXPECT_FALSE(delegate->GetOneDriveVirtualPath().empty());

  // Check that a file going to a OneDrive subdirectory will be redirected to
  // /tmp with its relative subdirectory path preserved.
  const std::string test_subdir_name = "Screenshots";
  const std::string test_file_name = "capture_mode_delegate.test";
  base::FilePath original_file = delegate->GetOneDriveVirtualPath()
                                     .Append(test_subdir_name)
                                     .Append(test_file_name);
  base::FilePath redirected_path = delegate->RedirectFilePath(original_file);
  EXPECT_NE(redirected_path, original_file);
  base::FilePath tmp_dir;
  ASSERT_TRUE(base::GetTempDir(&tmp_dir));
  EXPECT_TRUE(tmp_dir.IsParent(redirected_path));
  EXPECT_EQ(redirected_path.BaseName().value(), test_file_name);
  EXPECT_EQ(redirected_path.DirName().BaseName().value(), test_subdir_name);
}

// The OCR service is not supported on ChromeOS browser tests, so we can't check
// the real detected text.
IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       EmptyDetectedTextWhenOCRNotSupported) {
  base::test::TestFuture<std::optional<std::string>> detected_text_future;

  ChromeCaptureModeDelegate::Get()->DetectTextInImage(
      SkBitmap(), detected_text_future.GetCallback());

  EXPECT_EQ(detected_text_future.Get(), std::nullopt);
}

// Simulates successful text detection using a fake OCR backend.
IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       DetectsTextWhenOCRSupported) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  scoped_refptr<screen_ai::FakeOpticalCharacterRecognizer>
      optical_character_recognizer =
          screen_ai::FakeOpticalCharacterRecognizer::Create(
              /*empty_ax_tree_update_result=*/false);
  auto visual_annotation = screen_ai::mojom::VisualAnnotation::New();
  auto line1 = screen_ai::mojom::LineBox::New();
  line1->text_line = "Text";
  visual_annotation->lines.push_back(std::move(line1));
  auto line2 = screen_ai::mojom::LineBox::New();
  line2->text_line = "😊";
  visual_annotation->lines.push_back(std::move(line2));
  optical_character_recognizer->set_visual_annotation_result(
      std::move(visual_annotation));
  delegate->set_optical_character_recognizer_for_testing(
      std::move(optical_character_recognizer));
  base::test::TestFuture<std::optional<std::string>> detected_text_future;

  delegate->DetectTextInImage(SkBitmap(), detected_text_future.GetCallback());

  EXPECT_EQ(detected_text_future.Get(), "Text\n😊");
}

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       SessionClosedDuringTextDetection) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  delegate->set_optical_character_recognizer_for_testing(
      screen_ai::FakeOpticalCharacterRecognizer::Create(
          /*empty_ax_tree_update_result=*/false));
  base::test::TestFuture<std::optional<std::string>> detected_text_future;

  // Close the session immediately after a text detection request.
  delegate->DetectTextInImage(SkBitmap(), detected_text_future.GetCallback());
  delegate->OnSessionStateChanged(/*started=*/false);

  EXPECT_EQ(detected_text_future.Get(), std::nullopt);
}

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       OdfsFinalizeFailsClosedWhenAccountUnavailable) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;
  file_manager::test::FakeProvidedFileSystemOneDrive* provided_file_system =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(
          browser()->GetProfile());
  ASSERT_TRUE(provided_file_system);

  for (const AccountId& invalid_account :
       {EmptyAccountId(), AccountId::FromUserEmail("unknown@example.com")}) {
    const std::string test_file_name = "capture_unavailable_account.webm";
    const base::FilePath redirected_path = delegate->RedirectFilePath(
        delegate->GetOneDriveVirtualPath().Append(test_file_name));
    ASSERT_TRUE(base::WriteFile(redirected_path, "secret-video-data"));

    base::test::TestFuture<bool, const base::FilePath&> path_future;
    delegate->FinalizeSavedFile(path_future.GetCallback(), redirected_path,
                                gfx::Image(), /*for_video=*/true,
                                invalid_account);
    EXPECT_FALSE(path_future.Get<0>());
    EXPECT_TRUE(path_future.Get<1>().empty());

    // The staged file must be deleted and must never be uploaded to the active
    // user's OneDrive.
    EXPECT_TRUE(base::test::RunUntil(
        [&redirected_path]() { return !base::PathExists(redirected_path); }));

    base::test::TestFuture<
        std::unique_ptr<ash::file_system_provider::EntryMetadata>,
        base::File::Error>
        metadata_future;
    provided_file_system->GetMetadata(
        base::FilePath("/").Append(test_file_name), {},
        metadata_future.GetCallback());
    EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
              metadata_future.Get<base::File::Error>());
  }
}

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateBrowserTest,
                       OdfsFinalizeFailsClosedOnParentTraversalPath) {
  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;

  const base::FilePath redirected_path = delegate->RedirectFilePath(
      delegate->GetOneDriveVirtualPath().Append("probe.webm"));
  const base::FilePath odfs_temp_dir = redirected_path.DirName();
  ASSERT_FALSE(odfs_temp_dir.empty());

  base::FilePath sibling_file;
  ASSERT_TRUE(
      base::CreateTemporaryFileInDir(odfs_temp_dir.DirName(), &sibling_file));
  base::ScopedClosureRunner cleanup_sibling(
      base::BindOnce(base::IgnoreResult(&base::DeleteFile), sibling_file));
  ASSERT_TRUE(base::WriteFile(sibling_file, "outside-odfs-temp-dir"));

  const base::FilePath traversal_path =
      odfs_temp_dir.Append("..").Append(sibling_file.BaseName());
  ASSERT_TRUE(odfs_temp_dir.IsParent(traversal_path));
  ASSERT_TRUE(traversal_path.ReferencesParent());

  base::test::TestFuture<bool, const base::FilePath&> path_future;
  delegate->FinalizeSavedFile(path_future.GetCallback(), traversal_path,
                              gfx::Image(), /*for_video=*/true,
                              GetAccountIdForProfile(browser()->GetProfile()));
  EXPECT_FALSE(path_future.Get<0>());
  EXPECT_TRUE(path_future.Get<1>().empty());
  EXPECT_TRUE(base::PathExists(sibling_file));
}

class ChromeCaptureModeDelegateMultiUserBrowserTest
    : public ash::LoginManagerTest {
 public:
  ChromeCaptureModeDelegateMultiUserBrowserTest() {
    login_mixin_.AppendRegularUsers(2);
  }
  ChromeCaptureModeDelegateMultiUserBrowserTest(
      const ChromeCaptureModeDelegateMultiUserBrowserTest&) = delete;
  ChromeCaptureModeDelegateMultiUserBrowserTest& operator=(
      const ChromeCaptureModeDelegateMultiUserBrowserTest&) = delete;
  ~ChromeCaptureModeDelegateMultiUserBrowserTest() override = default;

 protected:
  void LoginTwoUsersAndActivateFirst() {
    LoginUser(login_mixin_.users()[0].account_id);
    ash::UserAddingScreen::Get()->Start();
    AddUser(login_mixin_.users()[1].account_id);
    SessionControllerClientImpl::Get()->SwitchActiveUser(
        login_mixin_.users()[0].account_id);
    ASSERT_EQ(ash::Shell::Get()->session_controller()->GetActiveAccountId(),
              login_mixin_.users()[0].account_id);
  }

  Profile* GetProfileForAccount(const AccountId& account_id) {
    return Profile::FromBrowserContext(
        ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            account_id));
  }

  ash::LoginManagerMixin login_mixin_{&mixin_host_};
};

IN_PROC_BROWSER_TEST_F(ChromeCaptureModeDelegateMultiUserBrowserTest,
                       OdfsFinalizeRoutesToInitiatingUserAfterUserSwitch) {
  LoginTwoUsersAndActivateFirst();

  const AccountId user_a = login_mixin_.users()[0].account_id;
  const AccountId user_b = login_mixin_.users()[1].account_id;
  Profile* profile_a = GetProfileForAccount(user_a);
  Profile* profile_b = GetProfileForAccount(user_b);
  ASSERT_TRUE(profile_a);
  ASSERT_TRUE(profile_b);

  file_manager::test::FakeProvidedFileSystemOneDrive* odfs_a =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(profile_a);
  file_manager::test::FakeProvidedFileSystemOneDrive* odfs_b =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(profile_b);
  ASSERT_TRUE(odfs_a);
  ASSERT_TRUE(odfs_b);

  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  base::ScopedAllowBlockingForTesting allow_blocking;
  const std::string test_file_name = "user_a_recording.webm";
  const base::FilePath redirected_path = delegate->RedirectFilePath(
      delegate->GetOneDriveVirtualPath().Append(test_file_name));
  ASSERT_TRUE(base::WriteFile(redirected_path, "user-a-recording-content"));

  // Switch active user to user B before finalizing user A's staged recording.
  SessionControllerClientImpl::Get()->SwitchActiveUser(user_b);
  ASSERT_EQ(ash::Shell::Get()->session_controller()->GetActiveAccountId(),
            user_b);

  base::test::TestFuture<bool, const base::FilePath&> path_future;
  delegate->FinalizeSavedFile(path_future.GetCallback(), redirected_path,
                              gfx::Image(), /*for_video=*/true, user_a);
  EXPECT_TRUE(path_future.Get<0>());

  // User A's OneDrive must receive the recording; user B's must not.
  base::test::TestFuture<
      std::unique_ptr<ash::file_system_provider::EntryMetadata>,
      base::File::Error>
      metadata_a;
  odfs_a->GetMetadata(base::FilePath("/").Append(test_file_name), {},
                      metadata_a.GetCallback());
  EXPECT_EQ(base::File::FILE_OK, metadata_a.Get<base::File::Error>());

  base::test::TestFuture<
      std::unique_ptr<ash::file_system_provider::EntryMetadata>,
      base::File::Error>
      metadata_b;
  odfs_b->GetMetadata(base::FilePath("/").Append(test_file_name), {},
                      metadata_b.GetCallback());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            metadata_b.Get<base::File::Error>());

  EXPECT_TRUE(base::test::RunUntil(
      [&redirected_path]() { return !base::PathExists(redirected_path); }));
}

IN_PROC_BROWSER_TEST_F(
    ChromeCaptureModeDelegateMultiUserBrowserTest,
    VideoRecordingStopsOnUserSwitchAndUploadsToInitiatingUserOdfs) {
  LoginTwoUsersAndActivateFirst();

  const AccountId user_a = login_mixin_.users()[0].account_id;
  const AccountId user_b = login_mixin_.users()[1].account_id;
  Profile* profile_a = GetProfileForAccount(user_a);
  Profile* profile_b = GetProfileForAccount(user_b);
  ASSERT_TRUE(profile_a);
  ASSERT_TRUE(profile_b);

  file_manager::test::FakeProvidedFileSystemOneDrive* odfs_a =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(profile_a);
  file_manager::test::FakeProvidedFileSystemOneDrive* odfs_b =
      file_manager::test::MountFakeProvidedFileSystemOneDrive(profile_b);
  ASSERT_TRUE(odfs_a);
  ASSERT_TRUE(odfs_b);

  ChromeCaptureModeDelegate* delegate = ChromeCaptureModeDelegate::Get();
  auto* controller = ash::CaptureModeController::Get();
  controller->SetCustomCaptureFolder(delegate->GetOneDriveVirtualPath());

  ash::CaptureModeTestApi test_api;
  base::RunLoop recording_started_loop;
  test_api.SetOnVideoRecordingStartedCallback(
      recording_started_loop.QuitClosure());
  base::test::TestFuture<const base::FilePath&> saved_file_future;
  test_api.SetOnCaptureFileSavedCallback(saved_file_future.GetCallback());

  test_api.StartForFullscreen(/*for_video=*/true);
  test_api.PerformCapture(/*skip_count_down=*/true);
  recording_started_loop.Run();
  ASSERT_TRUE(test_api.IsVideoRecordingInProgress());

  // Switch to user B while recording; this stops recording and triggers async
  // finalization while user B is active.
  SessionControllerClientImpl::Get()->SwitchActiveUser(user_b);
  ASSERT_EQ(ash::Shell::Get()->session_controller()->GetActiveAccountId(),
            user_b);

  const base::FilePath saved_path = saved_file_future.Get();
  ASSERT_FALSE(saved_path.empty());
  EXPECT_TRUE(saved_path.MatchesExtension(".webm"));

  auto count_webm_entries =
      [](file_manager::test::FakeProvidedFileSystemOneDrive* odfs) {
        base::test::TestFuture<base::File::Error,
                               storage::AsyncFileUtil::EntryList, bool>
            dir_future;
        odfs->ReadDirectory(base::FilePath("/"),
                            dir_future.GetRepeatingCallback());
        EXPECT_EQ(dir_future.Get<0>(), base::File::FILE_OK);
        size_t count = 0;
        for (const auto& entry : dir_future.Get<1>()) {
          if (entry.name.path().MatchesExtension(".webm")) {
            ++count;
          }
        }
        return count;
      };

  EXPECT_EQ(count_webm_entries(odfs_a), 1u);
  EXPECT_EQ(count_webm_entries(odfs_b), 0u);

  const base::FilePath uploaded_entry_path =
      base::FilePath("/").Append(saved_path.BaseName());
  base::test::TestFuture<
      std::unique_ptr<ash::file_system_provider::EntryMetadata>,
      base::File::Error>
      metadata_a;
  odfs_a->GetMetadata(uploaded_entry_path, {}, metadata_a.GetCallback());
  EXPECT_EQ(base::File::FILE_OK, metadata_a.Get<base::File::Error>());

  base::test::TestFuture<
      std::unique_ptr<ash::file_system_provider::EntryMetadata>,
      base::File::Error>
      metadata_b;
  odfs_b->GetMetadata(uploaded_entry_path, {}, metadata_b.GetCallback());
  EXPECT_EQ(base::File::FILE_ERROR_NOT_FOUND,
            metadata_b.Get<base::File::Error>());
}
