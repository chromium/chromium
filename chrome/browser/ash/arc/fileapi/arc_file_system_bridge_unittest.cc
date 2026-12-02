// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/arc/fileapi/arc_file_system_bridge.h"

#include <errno.h>

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/mock_log.h"
#include "base/test/scoped_chromeos_version_info.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ash/arc/fileapi/chrome_content_provider_url_util.h"
#include "chrome/browser/ash/file_manager/path_util.h"
#include "chrome/browser/ash/file_system_provider/fake_extension_provider.h"
#include "chrome/browser/ash/file_system_provider/service.h"
#include "chrome/browser/ash/file_system_provider/service_factory.h"
#include "chrome/browser/ash/fileapi/external_file_url_util.h"
#include "chrome/browser/ash/fileapi/file_system_backend.h"
#include "chrome/browser/ash/fusebox/fusebox_moniker.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "chrome/browser/ash/guest_os/guest_id.h"
#include "chrome/browser/ash/guest_os/guest_os_session_tracker.h"
#include "chrome/browser/ash/guest_os/guest_os_session_tracker_factory.h"
#include "chrome/browser/ash/guest_os/guest_os_share_path.h"
#include "chrome/browser/ash/guest_os/guest_os_share_path_factory.h"
#include "chrome/browser/ash/guest_os/public/types.h"
#include "chrome/browser/ash/login/test/chrome_user_session_test_environment_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/dbus/concierge/concierge_client.h"
#include "chromeos/ash/components/dbus/seneschal/seneschal_client.h"
#include "chromeos/ash/components/dbus/virtual_file_provider/fake_virtual_file_provider_client.h"
#include "chromeos/ash/components/dbus/virtual_file_provider/virtual_file_provider_client.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/ash/experiences/arc/mojom/file_system.mojom.h"
#include "chromeos/ash/experiences/arc/session/arc_bridge_service.h"
#include "chromeos/ash/experiences/arc/test/connection_holder_util.h"
#include "chromeos/ash/experiences/arc/test/fake_file_system_instance.h"
#include "components/account_id/account_id_literal.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_utils.h"
#include "google_apis/gaia/gaia_id.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace arc {

namespace {

constexpr AccountId::Literal kTestAccountId =
    AccountId::Literal::FromUserEmailGaiaId("test-user@gmail.com",
                                            GaiaId::Literal("1234567890"));

// Values set by FakeProvidedFileSystem.
constexpr char kTestFileType[] = "text/plain";
constexpr int64_t kTestFileSize = 55;
constexpr char kTestFileLastModified[] = "Fri, 25 Apr 2014 01:47:53";
constexpr char kExtensionId[] = "abc";
constexpr char kFileSystemId[] = "test-filesystem";

constexpr char kLsbReleaseTestImage[] =
    "CHROMEOS_RELEASE_TRACK=testimage-channel\n";
constexpr char kLsbReleaseNonTestImage[] =
    "CHROMEOS_RELEASE_TRACK=stable-channel\n";
constexpr int kUnknownTaskId = 9999;
constexpr char kUnknownTaskIdLogMessage[] =
    "Can't find a SelectFileDialog for task ID : ";

mojom::FileSelectorEventPtr CreateFileSelectorEvent(int task_id) {
  auto event = mojom::FileSelectorEvent::New();
  event->type = mojom::FileSelectorEventType::CLICK_OK;
  event->creator_task_id = task_id;
  event->click_target = mojom::FileSelectorElement::New();
  return event;
}

}  // namespace

class ArcFileSystemBridgeTest : public testing::Test {
 public:
  ArcFileSystemBridgeTest() = default;
  ~ArcFileSystemBridgeTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ash::ConciergeClient::InitializeFake(/*fake_cicerone_client=*/nullptr);
    ash::SeneschalClient::InitializeFake();
    ash::VirtualFileProviderClient::InitializeFake();

    auto* browser_process = TestingBrowserProcess::GetGlobal();
    user_session_test_environment_ = std::make_unique<
        ash::test::UserSessionTestEnvironment>(
        browser_process->local_state(),
        std::make_unique<ash::test::ChromeUserSessionTestEnvironmentDelegate>(
            browser_process));
    ASSERT_TRUE(user_session_test_environment_->AddRegularUser(kTestAccountId));
    user_session_test_environment_->LogIn(kTestAccountId);

    profile_ = Profile::FromBrowserContext(
        ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            kTestAccountId));
    ASSERT_TRUE(profile_);

    auto fake_provider =
        ash::file_system_provider::FakeExtensionProvider::Create(kExtensionId);
    const auto kProviderId = fake_provider->GetId();
    auto* service = ash::file_system_provider::Service::Get(profile_);
    service->RegisterProvider(std::move(fake_provider));
    service->MountFileSystem(kProviderId,
                             ash::file_system_provider::MountOptions(
                                 kFileSystemId, "Test FileSystem"));

    const ash::file_system_provider::ProvidedFileSystemInfo& file_system_info =
        service->GetProvidedFileSystem(kProviderId, kFileSystemId)
            ->GetFileSystemInfo();
    mount_point_name_ = file_system_info.mount_path().BaseName().AsUTF8Unsafe();
    test_url_ = GURL("externalfile:" + mount_point_name_ + "/hello.txt");

    arc_file_system_bridge_ =
        std::make_unique<ArcFileSystemBridge>(profile_, &arc_bridge_service_);
    arc_bridge_service_.file_system()->SetInstance(&fake_file_system_);
    WaitForInstanceReady(arc_bridge_service_.file_system());
  }

  void TearDown() override {
    arc_bridge_service_.file_system()->CloseInstance(&fake_file_system_);
    arc_file_system_bridge_.reset();
    profile_ = nullptr;
    user_session_test_environment_.reset();
    ash::VirtualFileProviderClient::Shutdown();
    ash::SeneschalClient::Shutdown();
    ash::ConciergeClient::Shutdown();
  }

 protected:
  bool CreateMoniker(fusebox::Moniker* moniker) {
    base::test::TestFuture<const std::optional<fusebox::Moniker>&> future;
    arc_file_system_bridge_->CreateMoniker(
        EncodeToChromeContentProviderUrl(test_url_),
        /*read_only=*/true, future.GetCallback());
    if (!future.Get().has_value()) {
      return false;
    }
    *moniker = future.Get().value();
    return true;
  }

  bool DestroyMoniker(const fusebox::Moniker moniker) {
    base::test::TestFuture<bool> future;
    arc_file_system_bridge_->DestroyMoniker(moniker, future.GetCallback());
    return future.Get();
  }

  // Enables ARCVM and registers a running ARCVM instance.
  void StartArcVm() {
    base::CommandLine::ForCurrentProcess()->InitFromArgv(
        {"", "--enable-arcvm"});
    ASSERT_TRUE(IsArcVmEnabled());

    const guest_os::GuestId arcvm_id = guest_os::GuestId(
        guest_os::VmType::ARCVM, kArcVmName, /*container_name=*/"");
    guest_os::GuestOsSessionTrackerFactory::GetForProfile(profile_)
        ->AddGuestForTesting(
            arcvm_id, guest_os::GuestInfo{arcvm_id, /*cid=*/32, /*username=*/"",
                                          /*homedir=*/base::FilePath(),
                                          /*ipv4_address=*/"",
                                          /*sftp_vsock_port=*/0});
  }

  // Calls `CreateMoniker()` for the `ChromeContentProvider` URL wrapping `url`.
  std::optional<fusebox::Moniker> CreateMonikerForUrl(const GURL& url,
                                                      bool read_only) {
    base::test::TestFuture<const std::optional<fusebox::Moniker>&> future;
    arc_file_system_bridge_->CreateMoniker(
        EncodeToChromeContentProviderUrl(url), read_only, future.GetCallback());
    return future.Get();
  }

  // Returns the description that `server` has for `moniker`, which ends with
  // " (read-only)" or " (read-write)", or an empty string if `server` does not
  // know `moniker`.
  static std::string GetMonikerDebugString(fusebox::Server& server,
                                           const fusebox::Moniker& moniker) {
    std::string result;
    server.GetDebugJSONForKey(
        "fusebox",
        base::BindLambdaForTesting(
            [&](ash::FilesInternalsDebugJSONProvider::JSONKeyValuePair kv) {
              const base::DictValue* monikers =
                  kv.second.GetDict().FindDict("monikers");
              if (!monikers) {
                return;
              }
              if (std::optional<std::string_view> entry =
                      monikers->FindStr(moniker.ToString())) {
                result = *entry;
              }
            }));
    return result;
  }

  base::ScopedTempDir temp_dir_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  raw_ptr<Profile> profile_ = nullptr;

  std::string mount_point_name_;
  GURL test_url_;

  FakeFileSystemInstance fake_file_system_;
  ArcBridgeService arc_bridge_service_;
  std::unique_ptr<ArcFileSystemBridge> arc_file_system_bridge_;
};

TEST_F(ArcFileSystemBridgeTest, GetFileName) {
  base::RunLoop run_loop;
  arc_file_system_bridge_->GetFileName(
      EncodeToChromeContentProviderUrl(test_url_).spec(),
      base::BindLambdaForTesting([&](const std::optional<std::string>& result) {
        run_loop.Quit();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ("hello.txt", result.value());
      }));
  run_loop.Run();
}

TEST_F(ArcFileSystemBridgeTest, GetFileNameNonASCII) {
  const std::string filename = base::UTF16ToUTF8(std::u16string({
      0x307b,  // HIRAGANA_LETTER_HO
      0x3052,  // HIRAGANA_LETTER_GE
  }));
  const GURL url("externalfile:" + mount_point_name_ + "/" + filename);

  base::RunLoop run_loop;
  arc_file_system_bridge_->GetFileName(
      EncodeToChromeContentProviderUrl(url).spec(),
      base::BindLambdaForTesting([&](const std::optional<std::string>& result) {
        run_loop.Quit();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(filename, result.value());
      }));
  run_loop.Run();
}

// base::UnescapeURLComponent() leaves UTF-8 lock icons escaped, but they're
// valid file names, so shouldn't be left escaped here.
TEST_F(ArcFileSystemBridgeTest, GetFileNameLockIcon) {
  const GURL url("externalfile:" + mount_point_name_ + "/%F0%9F%94%92");

  base::RunLoop run_loop;
  arc_file_system_bridge_->GetFileName(
      EncodeToChromeContentProviderUrl(url).spec(),
      base::BindLambdaForTesting([&](const std::optional<std::string>& result) {
        run_loop.Quit();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ("\xF0\x9F\x94\x92", result.value());
      }));
  run_loop.Run();
}

// An escaped path separator should cause GetFileName() to fail.
TEST_F(ArcFileSystemBridgeTest, GetFileNameEscapedPathSeparator) {
  const GURL url("externalfile:" + mount_point_name_ + "/foo%2F");

  base::RunLoop run_loop;
  arc_file_system_bridge_->GetFileName(
      EncodeToChromeContentProviderUrl(url).spec(),
      base::BindLambdaForTesting([&](const std::optional<std::string>& result) {
        run_loop.Quit();
        ASSERT_FALSE(result.has_value());
      }));
  run_loop.Run();
}

TEST_F(ArcFileSystemBridgeTest, GetFileSize) {
  base::RunLoop run_loop;
  arc_file_system_bridge_->GetFileSize(
      EncodeToChromeContentProviderUrl(test_url_).spec(),
      base::BindLambdaForTesting([&](int64_t result) {
        EXPECT_EQ(kTestFileSize, result);
        run_loop.Quit();
      }));
  run_loop.Run();
}

TEST_F(ArcFileSystemBridgeTest, GetLastModified) {
  base::Time expected;
  ASSERT_TRUE(base::Time::FromUTCString(kTestFileLastModified, &expected));

  base::RunLoop run_loop;
  arc_file_system_bridge_->GetLastModified(
      EncodeToChromeContentProviderUrl(test_url_),
      base::BindLambdaForTesting([&](const std::optional<base::Time> result) {
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(expected, result.value());
        run_loop.Quit();
      }));
  run_loop.Run();
}

TEST_F(ArcFileSystemBridgeTest, GetFileType) {
  base::RunLoop run_loop;
  arc_file_system_bridge_->GetFileType(
      EncodeToChromeContentProviderUrl(test_url_).spec(),
      base::BindLambdaForTesting([&](const std::optional<std::string>& result) {
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(kTestFileType, result.value());
        run_loop.Quit();
      }));
  run_loop.Run();
}

TEST_F(ArcFileSystemBridgeTest, GetVirtualFileId) {
  // Set up fake virtual file provider client.
  constexpr char kId[] = "testfile";
  auto* fake_client = static_cast<ash::FakeVirtualFileProviderClient*>(
      ash::VirtualFileProviderClient::Get());
  fake_client->set_expected_size(kTestFileSize);
  fake_client->set_result_id(kId);

  // GetVirtualFileId().
  base::RunLoop run_loop;
  arc_file_system_bridge_->GetVirtualFileId(
      EncodeToChromeContentProviderUrl(test_url_).spec(),
      base::BindLambdaForTesting([&](const std::optional<std::string>& id) {
        ASSERT_NE(std::nullopt, id);
        EXPECT_EQ(kId, id.value());
        run_loop.Quit();
      }));
  run_loop.Run();

  content::RunAllTasksUntilIdle();

  // ID is released.
  EXPECT_TRUE(arc_file_system_bridge_->HandleIdReleased(kId));
}

TEST_F(ArcFileSystemBridgeTest, OpenFileToRead) {
  // Set up fake virtual file provider client.
  base::FilePath temp_path;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &temp_path));
  base::File temp_file(temp_path,
                       base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(temp_file.IsValid());

  constexpr char kId[] = "testfile";
  auto* fake_client = static_cast<ash::FakeVirtualFileProviderClient*>(
      ash::VirtualFileProviderClient::Get());
  fake_client->set_expected_size(kTestFileSize);
  fake_client->set_result_id(kId);
  fake_client->set_result_fd(base::ScopedFD(temp_file.TakePlatformFile()));

  // OpenFileToRead().
  base::RunLoop run_loop;
  arc_file_system_bridge_->OpenFileToRead(
      EncodeToChromeContentProviderUrl(test_url_).spec(),
      base::BindLambdaForTesting([&](mojo::PlatformHandle result) {
        EXPECT_TRUE(result.is_valid());
        run_loop.Quit();
      }));
  run_loop.Run();

  // HandleReadRequest().
  int pipe_fds[2] = {-1, -1};
  ASSERT_EQ(0, pipe(pipe_fds));
  base::ScopedFD pipe_read_end(pipe_fds[0]), pipe_write_end(pipe_fds[1]);
  arc_file_system_bridge_->HandleReadRequest(kId, 0, kTestFileSize,
                                             std::move(pipe_write_end));
  content::RunAllTasksUntilIdle();

  // Requested number of bytes are written to the pipe.
  std::vector<char> buf(kTestFileSize);
  ASSERT_TRUE(base::ReadFromFD(pipe_read_end.get(), buf));

  // ID is released.
  EXPECT_TRUE(arc_file_system_bridge_->HandleIdReleased(kId));
}

TEST_F(ArcFileSystemBridgeTest, CreateAndDestroyMoniker) {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  command_line->InitFromArgv({"", "--enable-arcvm"});
  EXPECT_TRUE(IsArcVmEnabled());

  const guest_os::GuestId arcvm_id = guest_os::GuestId(
      guest_os::VmType::ARCVM, kArcVmName, /*container_name=*/"");
  guest_os::GuestOsSessionTrackerFactory::GetForProfile(profile_)
      ->AddGuestForTesting(
          arcvm_id,
          guest_os::GuestInfo{arcvm_id, /*cid=*/32, /*username=*/"",
                              /*homedir=*/base::FilePath(), /*ipv4_address=*/"",
                              /*sftp_vsock_port=*/0});

  fusebox::Server fusebox_server(/*delegate=*/nullptr);
  fusebox::Moniker moniker;
  EXPECT_TRUE(CreateMoniker(&moniker));
  EXPECT_TRUE(
      guest_os::GuestOsSharePathFactory::GetForProfile(profile_)->IsPathShared(
          kArcVmName,
          base::FilePath(fusebox::MonikerMap::GetFilename(moniker))));
  EXPECT_TRUE(DestroyMoniker(moniker));
}

// ARC must not be able to obtain a writable Moniker just by asking for one,
// since the browser has no record of having granted ARC write access to the
// requested file.
TEST_F(ArcFileSystemBridgeTest, CreateMonikerIgnoresRequestForWriteAccess) {
  StartArcVm();
  fusebox::Server fusebox_server(/*delegate=*/nullptr);

  // Even when `read_only=false` is requested, a read-only Moniker is created
  // and shared.
  const std::optional<fusebox::Moniker> moniker =
      CreateMonikerForUrl(test_url_, /*read_only=*/false);
  ASSERT_TRUE(moniker.has_value());
  EXPECT_TRUE(
      guest_os::GuestOsSharePathFactory::GetForProfile(profile_)->IsPathShared(
          kArcVmName,
          base::FilePath(fusebox::MonikerMap::GetFilename(*moniker))));
  EXPECT_THAT(GetMonikerDebugString(fusebox_server, *moniker),
              testing::EndsWith(" (read-only)"));

  // Requesting a read-only Moniker keeps working as before.
  const std::optional<fusebox::Moniker> read_only_moniker =
      CreateMonikerForUrl(test_url_, /*read_only=*/true);
  ASSERT_TRUE(read_only_moniker.has_value());
  EXPECT_THAT(GetMonikerDebugString(fusebox_server, *read_only_moniker),
              testing::EndsWith(" (read-only)"));

  EXPECT_TRUE(DestroyMoniker(*moniker));
  EXPECT_TRUE(DestroyMoniker(*read_only_moniker));
}

// Replays the Fusebox requests that the guest's `open(O_RDWR)`, `write()`,
// `truncate()`, and `unlink()` on a Moniker path turn into, and checks that
// none of them modifies the host file even though ARC asked for a writable
// Moniker. The file lives on a local (non-VFS) mount point, like the files
// under `/media/removable` or under Guest OS SFTP mounts, for which
// `IsUrlAllowed()` performs no sharing check on ARCVM.
TEST_F(ArcFileSystemBridgeTest, WritableMonikerRequestCannotModifyHostFile) {
  StartArcVm();
  // `fusebox::Server` resolves the `FileSystemContext` from the active session.
  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  ASSERT_TRUE(active_session);
  ASSERT_EQ(active_session->account_id(), kTestAccountId);

  constexpr char kMountName[] = "arc-file-system-bridge-test-local";
  constexpr char kFileName[] = "target.txt";
  constexpr char kOriginalContents[] = "original contents";
  storage::ExternalMountPoints* const mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
  ASSERT_TRUE(mount_points->RegisterFileSystem(
      kMountName, storage::kFileSystemTypeLocal,
      storage::FileSystemMountOption(), temp_dir_.GetPath()));
  base::ScopedClosureRunner revoke_mount(base::BindLambdaForTesting(
      [&] { mount_points->RevokeFileSystem(kMountName); }));
  const base::FilePath file_path = temp_dir_.GetPath().Append(kFileName);
  ASSERT_TRUE(base::WriteFile(file_path, kOriginalContents));
  const GURL url = ash::VirtualPathToExternalFileURL(
      base::FilePath(kMountName).Append(kFileName));

  fusebox::Server fusebox_server(/*delegate=*/nullptr);
  const std::optional<fusebox::Moniker> moniker =
      CreateMonikerForUrl(url, /*read_only=*/false);
  ASSERT_TRUE(moniker.has_value());
  // The FileSystemURL that the Fusebox daemon uses for the Moniker's path.
  const std::string moniker_fs_url = "moniker/" + moniker->ToString();

  // open(O_RDWR) succeeds, but write() is rejected.
  fusebox::Open2RequestProto open_request;
  open_request.set_file_system_url(moniker_fs_url);
  open_request.set_access_mode(fusebox::AccessMode::READ_WRITE);
  base::test::TestFuture<const fusebox::Open2ResponseProto&> open_future;
  fusebox_server.Open2(open_request, open_future.GetCallback());
  ASSERT_EQ(0, open_future.Get().posix_error_code());
  const uint64_t fuse_handle = open_future.Get().fuse_handle();

  fusebox::Write2RequestProto write_request;
  write_request.set_fuse_handle(fuse_handle);
  write_request.set_offset(0);
  write_request.set_data("data written by ARC");
  base::test::TestFuture<const fusebox::Write2ResponseProto&> write_future;
  fusebox_server.Write2(write_request, write_future.GetCallback());
  EXPECT_EQ(EACCES, write_future.Get().posix_error_code());

  fusebox::Close2RequestProto close_request;
  close_request.set_fuse_handle(fuse_handle);
  base::test::TestFuture<const fusebox::Close2ResponseProto&> close_future;
  fusebox_server.Close2(close_request, close_future.GetCallback());
  EXPECT_EQ(0, close_future.Get().posix_error_code());

  // truncate() is rejected.
  fusebox::TruncateRequestProto truncate_request;
  truncate_request.set_file_system_url(moniker_fs_url);
  truncate_request.set_length(0);
  base::test::TestFuture<const fusebox::TruncateResponseProto&> truncate_future;
  fusebox_server.Truncate(truncate_request, truncate_future.GetCallback());
  EXPECT_EQ(EACCES, truncate_future.Get().posix_error_code());

  // unlink() is rejected.
  fusebox::UnlinkRequestProto unlink_request;
  unlink_request.set_file_system_url(moniker_fs_url);
  base::test::TestFuture<const fusebox::UnlinkResponseProto&> unlink_future;
  fusebox_server.Unlink(unlink_request, unlink_future.GetCallback());
  EXPECT_EQ(EACCES, unlink_future.Get().posix_error_code());

  content::RunAllTasksUntilIdle();
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(file_path, &contents));
  EXPECT_EQ(kOriginalContents, contents);

  EXPECT_TRUE(DestroyMoniker(*moniker));
}

TEST_F(ArcFileSystemBridgeTest, MaxNumberOfSharedMonikers) {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  command_line->InitFromArgv({"", "--enable-arcvm"});
  EXPECT_TRUE(IsArcVmEnabled());

  const guest_os::GuestId arcvm_id = guest_os::GuestId(
      guest_os::VmType::ARCVM, kArcVmName, /*container_name=*/"");
  guest_os::GuestOsSessionTrackerFactory::GetForProfile(profile_)
      ->AddGuestForTesting(
          arcvm_id,
          guest_os::GuestInfo{arcvm_id, /*cid=*/32, /*username=*/"",
                              /*homedir=*/base::FilePath(), /*ipv4_address=*/"",
                              /*sftp_vsock_port=*/0});

  fusebox::Server fusebox_server(/*delegate=*/nullptr);
  arc_file_system_bridge_->SetMaxNumberOfSharedMonikersForTesting(3);
  fusebox::Moniker monikers[14] = {};          // []
  EXPECT_TRUE(CreateMoniker(&monikers[0]));    // [0]
  EXPECT_TRUE(CreateMoniker(&monikers[1]));    // [0, 1]
  EXPECT_TRUE(CreateMoniker(&monikers[2]));    // [0, 1, 2]
  EXPECT_TRUE(CreateMoniker(&monikers[3]));    // [1, 2, 3]
  EXPECT_FALSE(DestroyMoniker(monikers[0]));   // [1, 2, 3]
  EXPECT_TRUE(DestroyMoniker(monikers[1]));    // [2, 3]
  EXPECT_TRUE(CreateMoniker(&monikers[4]));    // [2, 3, 4]
  EXPECT_TRUE(CreateMoniker(&monikers[5]));    // [3, 4, 5]
  EXPECT_FALSE(DestroyMoniker(monikers[2]));   // [3, 4, 5]
  EXPECT_TRUE(DestroyMoniker(monikers[4]));    // [3, 5]
  EXPECT_TRUE(CreateMoniker(&monikers[6]));    // [3, 5, 6]
  EXPECT_TRUE(CreateMoniker(&monikers[7]));    // [5, 6, 7]
  EXPECT_FALSE(DestroyMoniker(monikers[3]));   // [5, 6, 7]
  EXPECT_TRUE(DestroyMoniker(monikers[7]));    // [5, 6]
  EXPECT_TRUE(CreateMoniker(&monikers[8]));    // [5, 6, 8]
  EXPECT_TRUE(CreateMoniker(&monikers[9]));    // [6, 8, 9]
  EXPECT_FALSE(DestroyMoniker(monikers[5]));   // [6, 8, 9]
  EXPECT_TRUE(DestroyMoniker(monikers[6]));    // [8, 9]
  EXPECT_TRUE(DestroyMoniker(monikers[8]));    // [9]
  EXPECT_TRUE(DestroyMoniker(monikers[9]));    // []
  EXPECT_TRUE(CreateMoniker(&monikers[10]));   // [10]
  EXPECT_TRUE(CreateMoniker(&monikers[11]));   // [10, 11]
  EXPECT_TRUE(CreateMoniker(&monikers[12]));   // [10, 11, 12]
  EXPECT_TRUE(CreateMoniker(&monikers[13]));   // [11, 12, 13]
  EXPECT_FALSE(DestroyMoniker(monikers[10]));  // [11, 12, 13]
  EXPECT_TRUE(DestroyMoniker(monikers[13]));   // [11, 12]
  EXPECT_TRUE(DestroyMoniker(monikers[12]));   // [11]
  EXPECT_TRUE(DestroyMoniker(monikers[11]));   // []
}

TEST_F(ArcFileSystemBridgeTest, GetLinuxVFSPathFromExternalFileURL) {
  storage::ExternalMountPoints* system_mount_points =
      storage::ExternalMountPoints::GetSystemInstance();

  // Check: FSPs aren't visible on the VFS so should yield no path.
  base::FilePath fsp_path =
      arc_file_system_bridge_->GetLinuxVFSPathFromExternalFileURL(profile_,
                                                                  test_url_);
  EXPECT_EQ(fsp_path, base::FilePath());

  // SmbFs is visible on the VFS, so should yield a path.
  constexpr char kSmbFsTestMountName[] = "test-smb";
  constexpr char kSmbFsTestMountPoint[] = "/dummy/mount";
  constexpr char kTestPathInsideMount[] = "path/to/file";
  EXPECT_TRUE(system_mount_points->RegisterFileSystem(
      kSmbFsTestMountName, storage::FileSystemType::kFileSystemTypeSmbFs, {},
      base::FilePath(kSmbFsTestMountPoint)));

  base::FilePath smbfs_path_expected(
      base::FilePath(kSmbFsTestMountPoint).Append(kTestPathInsideMount));

  // Create externalfile: URL as would be encoded inside the
  // ChromeContentProvider URL.
  GURL smbfs_url =
      ash::CreateExternalFileURLFromPath(profile_, smbfs_path_expected, true);

  // Check: The path returned matches the path encoded into the URL.
  base::FilePath smbfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathFromExternalFileURL(profile_,
                                                                  smbfs_url);
  EXPECT_EQ(smbfs_path, smbfs_path_expected);
  system_mount_points->RevokeFileSystem(kSmbFsTestMountName);
}

TEST_F(ArcFileSystemBridgeTest, GetLinuxVFSPathForPathOnFileSystemType) {
  // Check: DriveFS paths are returned as passed in.
  const base::FilePath filesystem_path("/path/on/filesystem/file");
  base::FilePath drivefs_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, filesystem_path, storage::kFileSystemTypeDriveFs);
  EXPECT_EQ(drivefs_vfs_path, filesystem_path);

  // Check: SmbFs paths are returned as passed in.
  base::FilePath smbfs_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, filesystem_path, storage::kFileSystemTypeSmbFs);
  EXPECT_EQ(smbfs_vfs_path, filesystem_path);

  // Check: Fusebox paths are returned as passed in.
  const base::FilePath fusebox_path =
      base::FilePath(file_manager::util::kFuseBoxMediaPath)
          .Append("path/to/file");
  base::FilePath fusebox_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, fusebox_path, storage::kFileSystemTypeFuseBox);
  EXPECT_EQ(fusebox_vfs_path, fusebox_path);

  // Check: Crostini paths are returned as passed in.
  const base::FilePath crostini_path =
      file_manager::util::GetCrostiniMountDirectory(profile_).Append(
          "path/to/file");
  base::FilePath crostini_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, crostini_path, storage::kFileSystemTypeLocal);
  EXPECT_EQ(crostini_vfs_path, crostini_path);

  // Check: fuse-zip and rar2fs paths are returned as passed in.
  const base::FilePath archive_path =
      base::FilePath(file_manager::util::kArchiveMountPath)
          .Append("path/to/file");
  base::FilePath archive_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, archive_path, storage::kFileSystemTypeLocal);
  EXPECT_EQ(archive_vfs_path, archive_path);

  // Check: Other kFileSystemTypeLocal paths that are not descendants of
  // the Crostini, fuse-zip or rar2fs mount points return an empty path.
  const base::FilePath empty_path,
      unsupported_local_path = base::FilePath("/path/to/file");
  base::FilePath unsupported_local_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, unsupported_local_path, storage::kFileSystemTypeLocal);
  EXPECT_EQ(empty_path, unsupported_local_vfs_path);

  // Check: Paths from unsupported FileSystemTypes return an empty path.
  const base::FilePath unsupported_filesystem_path =
      base::FilePath("/special/path");
  base::FilePath unsupported_filesystem_vfs_path =
      arc_file_system_bridge_->GetLinuxVFSPathForPathOnFileSystemType(
          profile_, unsupported_filesystem_path,
          storage::kFileSystemTypeProvided);
  EXPECT_EQ(empty_path, unsupported_filesystem_vfs_path);
}

TEST_F(ArcFileSystemBridgeTest, PropagatesOnMediaStoreUriAddedEvents) {
  class MockObserver : public ArcFileSystemBridge::Observer {
   public:
    MOCK_METHOD(void,
                OnMediaStoreUriAdded,
                (const GURL& uri, const mojom::MediaStoreMetadata& metadata),
                (override));
  };

  // Register a mock observer.
  testing::NiceMock<MockObserver> observer;
  base::ScopedObservation<ArcFileSystemBridge, ArcFileSystemBridge::Observer>
      observation{&observer};
  observation.Observe(arc_file_system_bridge_.get());

  // Prepare data for an `OnMediaStoreUriAdded()` event.
  const GURL uri("uri");
  auto metadata = mojom::MediaStoreMetadata::NewDownload(
      mojom::MediaStoreDownloadMetadata::New(
          /*display_name=*/"foo.pdf",
          /*owner_package_name=*/"com.android.documentsui",
          /*relative_path=*/base::FilePath("Download/")));

  // Expect observer to be notified of an `OnMediaStoreUriAdded()` event.
  EXPECT_CALL(observer,
              OnMediaStoreUriAdded(testing::Eq(uri),
                                   testing::Eq(testing::ByRef(*metadata))));

  // Simulate an `OnMediaStoreUriAdded()` event from ARC.
  arc_file_system_bridge_->OnMediaStoreUriAdded(uri, mojo::Clone(metadata));
}

TEST_F(ArcFileSystemBridgeTest,
       DropsOnMediaStoreUriAddedEventsForInvalidNames) {
  class MockObserver : public ArcFileSystemBridge::Observer {
   public:
    MOCK_METHOD(void,
                OnMediaStoreUriAdded,
                (const GURL& uri, const mojom::MediaStoreMetadata& metadata),
                (override));
  };

  // Register a mock observer.
  testing::NiceMock<MockObserver> observer;
  base::ScopedObservation<ArcFileSystemBridge, ArcFileSystemBridge::Observer>
      observation{&observer};
  observation.Observe(arc_file_system_bridge_.get());

  // Expect observer never to be notified for any of the events below.
  EXPECT_CALL(observer, OnMediaStoreUriAdded).Times(0);

  // Display names which are not a single path component should be rejected.
  for (const std::string display_name :
       {"../foo.pdf", "..", "bar/foo.pdf", "/foo.pdf"}) {
    auto metadata = mojom::MediaStoreMetadata::NewDownload(
        mojom::MediaStoreDownloadMetadata::New(
            display_name,
            /*owner_package_name=*/"com.android.documentsui",
            /*relative_path=*/base::FilePath("Download/")));

    // Simulate an `OnMediaStoreUriAdded()` event from ARC.
    arc_file_system_bridge_->OnMediaStoreUriAdded(GURL("uri"),
                                                  std::move(metadata));
  }
}

TEST_F(ArcFileSystemBridgeTest, OpenFileToReadOnArcVmRequiresSharedPath) {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  command_line->InitFromArgv({"", "--enable-arcvm"});
  EXPECT_TRUE(IsArcVmEnabled());

  const guest_os::GuestId arcvm_id = guest_os::GuestId(
      guest_os::VmType::ARCVM, kArcVmName, /*container_name=*/"");
  guest_os::GuestOsSessionTrackerFactory::GetForProfile(profile_)
      ->AddGuestForTesting(
          arcvm_id,
          guest_os::GuestInfo{arcvm_id, /*cid=*/32, /*username=*/"",
                              /*homedir=*/base::FilePath(), /*ipv4_address=*/"",
                              /*sftp_vsock_port=*/0});

  // Create a real file in temp directory that we will try to open.
  base::FilePath temp_file_path;
  ASSERT_TRUE(
      base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &temp_file_path));
  ASSERT_TRUE(base::WriteFile(temp_file_path, "hello"));

  // Register the temp directory as an SmbFs mount point.
  storage::ExternalMountPoints* system_mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
  constexpr char kSmbFsTestMountName[] = "test-smb";
  EXPECT_TRUE(system_mount_points->RegisterFileSystem(
      kSmbFsTestMountName, storage::FileSystemType::kFileSystemTypeSmbFs, {},
      temp_dir_.GetPath()));

  // Create the externalfile URL.
  GURL smbfs_url =
      ash::CreateExternalFileURLFromPath(profile_, temp_file_path, true);
  GURL chrome_content_provider_url =
      EncodeToChromeContentProviderUrl(smbfs_url);

  // 1. Without sharing the path, OpenFileToRead should fail.
  {
    base::test::TestFuture<mojo::PlatformHandle> future;
    arc_file_system_bridge_->OpenFileToRead(chrome_content_provider_url.spec(),
                                            future.GetCallback());
    EXPECT_FALSE(future.Get().is_valid());
  }

  // 2. Register the path as shared.
  guest_os::GuestOsSharePathFactory::GetForProfile(profile_)
      ->RegisterSharedPath(kArcVmName, temp_file_path);

  // 3. With sharing the path, OpenFileToRead should succeed.
  {
    base::test::TestFuture<mojo::PlatformHandle> future;
    arc_file_system_bridge_->OpenFileToRead(chrome_content_provider_url.spec(),
                                            future.GetCallback());
    EXPECT_TRUE(future.Get().is_valid());
  }

  system_mount_points->RevokeFileSystem(kSmbFsTestMountName);
}

TEST_F(ArcFileSystemBridgeTest, OnFileSelectorEventRejectedOnNonTestImage) {
  base::test::ScopedChromeOSVersionInfo version(kLsbReleaseNonTestImage,
                                                base::Time());
  base::test::MockLog log;
  EXPECT_CALL(log, Log(::logging::LOGGING_ERROR, testing::_, testing::_,
                       testing::_, testing::_))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(
      log,
      Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
          testing::HasSubstr(
              "OnFileSelectorEvent is only allowed under test conditions")))
      .WillOnce(testing::Return(false));
  EXPECT_CALL(log,
              Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
                  testing::HasSubstr(kUnknownTaskIdLogMessage)))
      .Times(0);

  log.StartCapturingLogs();
  base::test::TestFuture<void> future;
  arc_file_system_bridge_->OnFileSelectorEvent(
      CreateFileSelectorEvent(kUnknownTaskId), future.GetCallback());
  EXPECT_TRUE(future.Wait());
  log.StopCapturingLogs();
}

TEST_F(ArcFileSystemBridgeTest, OnFileSelectorEventForwardedOnTestImage) {
  base::test::ScopedChromeOSVersionInfo version(kLsbReleaseTestImage,
                                                base::Time());
  base::test::MockLog log;
  EXPECT_CALL(log, Log(::logging::LOGGING_ERROR, testing::_, testing::_,
                       testing::_, testing::_))
      .WillRepeatedly(testing::Return(false));
  // Forwarding reaches ArcSelectFilesHandlersManager, which logs an error for
  // the unknown task ID and still invokes the callback.
  EXPECT_CALL(log,
              Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
                  testing::HasSubstr(kUnknownTaskIdLogMessage)))
      .WillOnce(testing::Return(false));

  log.StartCapturingLogs();
  base::test::TestFuture<void> future;
  arc_file_system_bridge_->OnFileSelectorEvent(
      CreateFileSelectorEvent(kUnknownTaskId), future.GetCallback());
  EXPECT_TRUE(future.Wait());
  log.StopCapturingLogs();
}

TEST_F(ArcFileSystemBridgeTest, GetFileSelectorElementsRejectedOnNonTestImage) {
  base::test::ScopedChromeOSVersionInfo version(kLsbReleaseNonTestImage,
                                                base::Time());
  base::test::MockLog log;
  EXPECT_CALL(log, Log(::logging::LOGGING_ERROR, testing::_, testing::_,
                       testing::_, testing::_))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(
      log,
      Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
          testing::HasSubstr(
              "GetFileSelectorElements is only allowed under test conditions")))
      .WillOnce(testing::Return(false));
  EXPECT_CALL(log,
              Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
                  testing::HasSubstr(kUnknownTaskIdLogMessage)))
      .Times(0);

  auto request = mojom::GetFileSelectorElementsRequest::New();
  request->creator_task_id = kUnknownTaskId;

  log.StartCapturingLogs();
  base::test::TestFuture<mojom::FileSelectorElementsPtr> future;
  arc_file_system_bridge_->GetFileSelectorElements(std::move(request),
                                                   future.GetCallback());
  mojom::FileSelectorElementsPtr elements = future.Take();
  log.StopCapturingLogs();

  ASSERT_TRUE(elements);
  EXPECT_TRUE(elements->directory_elements.empty());
  EXPECT_TRUE(elements->file_elements.empty());
  EXPECT_FALSE(elements->search_query.has_value());
}

TEST_F(ArcFileSystemBridgeTest, GetFileSelectorElementsForwardedOnTestImage) {
  base::test::ScopedChromeOSVersionInfo version(kLsbReleaseTestImage,
                                                base::Time());
  base::test::MockLog log;
  EXPECT_CALL(log, Log(::logging::LOGGING_ERROR, testing::_, testing::_,
                       testing::_, testing::_))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(log,
              Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
                  testing::HasSubstr(kUnknownTaskIdLogMessage)))
      .WillOnce(testing::Return(false));

  auto request = mojom::GetFileSelectorElementsRequest::New();
  request->creator_task_id = kUnknownTaskId;

  log.StartCapturingLogs();
  base::test::TestFuture<mojom::FileSelectorElementsPtr> future;
  arc_file_system_bridge_->GetFileSelectorElements(std::move(request),
                                                   future.GetCallback());
  mojom::FileSelectorElementsPtr elements = future.Take();
  log.StopCapturingLogs();

  ASSERT_TRUE(elements);
}

}  // namespace arc
