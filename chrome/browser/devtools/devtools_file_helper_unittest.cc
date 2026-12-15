// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/devtools_file_helper.h"

#include <optional>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/files/scoped_temp_file.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/task/current_thread.h"
#include "base/test/android/content_uri_test_utils.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/download/chrome_download_manager_delegate.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/file_system_access/file_system_access_permission_context_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::AnyNumber;
using ::testing::IsEmpty;
using ::testing::IsNull;
using ::testing::NotNull;
using ::testing::Optional;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::SizeIs;
using ::testing::StrictMock;
using ::testing::Test;

namespace {

#if BUILDFLAG(IS_WIN)
static const char kDownloadPath[] = "c:\\\\path\\to\\download";
#elif BUILDFLAG(IS_POSIX)
static const char kDownloadPath[] = "/path/to/download";
#endif  // BUILDFLAG(IS_WIN)

class MockDelegate : public DevToolsFileHelper::Delegate {
 public:
  MOCK_METHOD(void,
              FileSystemAdded,
              (const std::string&, const DevToolsFileHelper::FileSystem*),
              (override));
  MOCK_METHOD(void, FileSystemRemoved, (const std::string&), (override));
  MOCK_METHOD(void,
              FilePathsChanged,
              (const std::vector<std::string>&,
               const std::vector<std::string>&,
               const std::vector<std::string>&),
              (override));
};

class MockStorage : public DevToolsFileHelper::Storage {
 public:
  MOCK_METHOD(DevToolsFileHelper::FileSystem,
              RegisterFileSystem,
              (const base::FilePath&, const std::string&),
              (override));
  MOCK_METHOD(void, UnregisterFileSystem, (const base::FilePath&), (override));

  MOCK_METHOD(std::vector<base::FilePath>,
              GetDraggedFileSystemPaths,
              (const GURL&),
              (override));
};

std::string ReadFile(const base::FilePath& path) {
  std::string contents;
  EXPECT_TRUE(base::ReadFileToString(path, &contents));
  return contents;
}

DevToolsFileHelper::CanConnectCallback AlwaysAllowConnect() {
  return base::BindRepeating([] { return true; });
}

}  // namespace

class DevToolsFileHelperTest : public Test {
 protected:
  StrictMock<MockDelegate>& delegate() const { return *delegate_; }
  DevToolsFileHelper* file_helper() const { return file_helper_.get(); }
  TestingProfile* profile() const { return profile_.get(); }
  StrictMock<MockStorage>& storage() const { return *storage_; }

  DevToolsFileHelper::SelectFileCallback FakeSelectFileCallback(
      ui::SelectedFileInfo file_info) {
    return base::BindLambdaForTesting(
        [file_info](DevToolsFileHelper::SelectedCallback selected_callback,
                    DevToolsFileHelper::CanceledCallback,
                    const base::FilePath&) {
          std::move(selected_callback).Run(file_info);
        });
  }

  // Runs Save() for `url` and returns the path that would be pre-filled in the
  // "Save as" dialog. The selection is canceled, so nothing is written to disk.
  base::FilePath GetSuggestedSavePath(const std::string& url) {
    base::FilePath suggested_path;
    base::test::TestFuture<void> canceled;
    file_helper()->Save(
        url, "some text", /* save_as */ true,
        /* is_base64 */ false,
        base::BindLambdaForTesting(
            [&](DevToolsFileHelper::SelectedCallback,
                DevToolsFileHelper::CanceledCallback canceled_callback,
                const base::FilePath& initial_path) {
              suggested_path = initial_path;
              std::move(canceled_callback).Run();
            }),
        base::DoNothing(), canceled.GetCallback());
    EXPECT_TRUE(canceled.Wait());
    return suggested_path;
  }

  // Saves to `path`, which makes it the directory against which subsequent
  // suggested save paths are resolved. DevToolsFileHelper keeps the last save
  // path in a process-global, so tests that care about the directory must
  // prime it explicitly rather than rely on the order tests run in.
  void PrimeLastSaveDirectory(const base::FilePath& path) {
    base::test::TestFuture<const std::string&> saved;
    file_helper()->Save("https://example.com/primer.txt", "primer",
                        /* save_as */ true,
                        /* is_base64 */ false,
                        FakeSelectFileCallback(ui::SelectedFileInfo(path)),
                        saved.GetCallback(), base::DoNothing());
    EXPECT_TRUE(saved.Wait());
  }

  void ConnectAutomaticFileSystem(const base::FilePath& path,
                                  const base::Uuid& uuid,
                                  bool already_known,
                                  bool permission_granted = true) {
    if (already_known) {
      ScopedDictPrefUpdate update(profile()->GetPrefs(),
                                  prefs::kDevToolsFileSystemPaths);
      update.Get().Set(path.AsUTF8Unsafe(), uuid.AsLowercaseString());
    }

    DevToolsFileHelper::FileSystem file_system{
        "automatic", "test", "filesystem:test", path.AsUTF8Unsafe()};

    if (permission_granted) {
      EXPECT_CALL(storage(), RegisterFileSystem(path, "automatic"))
          .WillOnce(Return(file_system));
      EXPECT_CALL(delegate(), FileSystemAdded(IsEmpty(), Pointee(file_system)));
    } else {
      EXPECT_CALL(delegate(), FileSystemAdded("<permission denied>", IsNull()));
    }

    base::MockCallback<DevToolsFileHelper::HandlePermissionsCallback>
        handle_permissions_callback;
    if (!already_known) {
      EXPECT_CALL(handle_permissions_callback, Run)
          .WillOnce(base::test::RunOnceCallback<2>(permission_granted));
    } else {
      EXPECT_CALL(handle_permissions_callback, Run).Times(0);
    }

    base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
    EXPECT_CALL(connect_cb, Run(permission_granted));

    base::RunLoop run_loop;
    ON_CALL(delegate(), FileSystemAdded).WillByDefault([&] {
      run_loop.Quit();
    });

    file_helper()->ConnectAutomaticFileSystem(
        path.AsUTF8Unsafe(), uuid, /* add_if_missing */ !already_known,
        handle_permissions_callback.Get(), AlwaysAllowConnect(),
        connect_cb.Get());
    run_loop.Run();
  }

  void SetUp() override {
    TestingProfile::Builder builder;
    profile_ = builder.Build();
    storage_ = std::make_unique<StrictMock<MockStorage>>();
    delegate_ = std::make_unique<StrictMock<MockDelegate>>();
    // DevToolsFileWatcher watches real temp directories on a background thread;
    // OS file watchers (notably FSEvents on macOS) can asynchronously emit
    // empty FilePathsChanged batches after directory creation before watching
    // starts.
    EXPECT_CALL(delegate(), FilePathsChanged(IsEmpty(), IsEmpty(), IsEmpty()))
        .Times(AnyNumber());
    file_helper_ = std::make_unique<DevToolsFileHelper>(
        profile(), delegate_.get(), storage_.get());

    DownloadCoreServiceFactory::GetForBrowserContext(profile())
        ->SetDownloadManagerDelegateForTesting(
            std::make_unique<ChromeDownloadManagerDelegate>(profile()));
    DownloadPrefs::FromBrowserContext(profile())->SetDownloadPath(
        base::FilePath::FromASCII(kDownloadPath));
  }

  void TearDown() override {
    DownloadCoreServiceFactory::GetForBrowserContext(profile())
        ->SetDownloadManagerDelegateForTesting(nullptr);

    file_helper_.reset();
    delegate_.reset();
    storage_.reset();
    profile_.reset();
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<StrictMock<MockDelegate>> delegate_;
  std::unique_ptr<StrictMock<MockStorage>> storage_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<DevToolsFileHelper> file_helper_;
};

TEST_F(DevToolsFileHelperTest, SaveToFileBase64) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::vector<uint8_t> data{0, 'a', 's', 'm', 1, 0, 0, 0};

  base::RunLoop run_loop;
  file_helper()->Save(
      "https://example.com/test.wasm", "AGFzbQEAAAA=", /* save_as */ true,
      /* is_base64 */ true,
      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
      base::BindLambdaForTesting([&](const std::string&) { run_loop.Quit(); }),
      base::DoNothing());
  run_loop.Run();

  EXPECT_EQ(base::ReadFileToBytes(tf.path()), data);
}

TEST_F(DevToolsFileHelperTest, SaveToFileInvalidBase64) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());

  base::RunLoop run_loop;
  file_helper()->Save(
      "https://example.com/test.wasm", "~~~~",
      /* save_as */ true,
      /* is_base64 */ true,
      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
      base::BindLambdaForTesting([&](const std::string&) { run_loop.Quit(); }),
      base::DoNothing());
  run_loop.Run();

  EXPECT_THAT(base::ReadFileToBytes(tf.path()), Optional(IsEmpty()));
}

TEST_F(DevToolsFileHelperTest, SaveToFileText) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::vector<uint8_t> data{'s', 'o', 'm', 'e', ' ', 't', 'e', 'x', 't'};

  base::RunLoop run_loop;
  file_helper()->Save(
      "https://example.com/test.txt", "some text",
      /* save_as */ true,
      /* is_base64 */ false,
      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
      base::BindLambdaForTesting([&](const std::string&) { run_loop.Quit(); }),
      base::DoNothing());
  run_loop.Run();

  EXPECT_EQ(base::ReadFileToBytes(tf.path()), data);
}

TEST_F(DevToolsFileHelperTest, Append) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::vector<uint8_t> data{'s', 'o', 'm', 'e', ' ', 't', 'e', 'x', 't'};

  base::test::TestFuture<const std::string&> future1;
  file_helper()->Save("https://example.com/test.txt", "some",
                      /* save_as */ true,
                      /* is_base64 */ false,
                      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
                      future1.GetCallback(), base::DoNothing());
  EXPECT_TRUE(future1.Wait());

  base::test::TestFuture<void> future2;
  file_helper()->Append("https://example.com/test.txt", " text",
                        future2.GetCallback());
  EXPECT_TRUE(future2.Wait());

  EXPECT_EQ(base::ReadFileToBytes(tf.path()), data);
}

TEST_F(DevToolsFileHelperTest, SaveWithoutSaveAsReusesKnownFile) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::string url = "https://example.com/test.txt";

  base::test::TestFuture<const std::string&> first_save;
  file_helper()->Save(url, "first", /* save_as */ true,
                      /* is_base64 */ false,
                      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
                      first_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(first_save.Wait());

  base::MockCallback<DevToolsFileHelper::SelectFileCallback> select_file;
  EXPECT_CALL(select_file, Run).Times(0);
  base::test::TestFuture<const std::string&> second_save;
  file_helper()->Save(url, "second", /* save_as */ false,
                      /* is_base64 */ false, select_file.Get(),
                      second_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(second_save.Wait());

  EXPECT_EQ(ReadFile(tf.path()), "second");
}

TEST_F(DevToolsFileHelperTest, RestrictedSaveAlwaysShowsSaveAsDialog) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::string url = "https://example.com/test.txt";
  file_helper()->RestrictToUserMediatedSaves();

  base::test::TestFuture<const std::string&> first_save;
  file_helper()->Save(url, "first", /* save_as */ false,
                      /* is_base64 */ false,
                      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
                      first_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(first_save.Wait());

  // Saving the same URL again without `save_as` must still ask the user.
  base::MockCallback<DevToolsFileHelper::SelectFileCallback> select_file;
  EXPECT_CALL(select_file, Run)
      .WillOnce(
          [](DevToolsFileHelper::SelectedCallback,
             DevToolsFileHelper::CanceledCallback canceled_callback,
             const base::FilePath&) { std::move(canceled_callback).Run(); });
  base::test::TestFuture<void> canceled;
  file_helper()->Save(url, "second", /* save_as */ false,
                      /* is_base64 */ false, select_file.Get(),
                      base::DoNothing(), canceled.GetCallback());
  EXPECT_TRUE(canceled.Wait());

  EXPECT_EQ(ReadFile(tf.path()), "first");
}

TEST_F(DevToolsFileHelperTest, RestrictedSaveDoesNotUseOrStoreEditedFiles) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::string url = "https://example.com/export.txt";

  // A local save remembers the chosen file in prefs and pre-fills it. (On
  // Android only the display name is remembered.)
  base::test::TestFuture<const std::string&> local_save;
  file_helper()->Save(url, "local", /* save_as */ true,
                      /* is_base64 */ false,
                      FakeSelectFileCallback(ui::SelectedFileInfo(tf.path())),
                      local_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(local_save.Wait());
  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsEditedFiles),
              SizeIs(1));
  const base::FilePath remembered_path = GetSuggestedSavePath(url);
  EXPECT_EQ(remembered_path.BaseName(), tf.path().BaseName());

  file_helper()->RestrictToUserMediatedSaves();

  // The remembered path is no longer suggested...
  const base::FilePath suggested_path = GetSuggestedSavePath(url);
  EXPECT_NE(suggested_path, remembered_path);
  EXPECT_EQ(suggested_path,
            tf.path().DirName().Append(FILE_PATH_LITERAL("export.txt")));

  // ...and new saves are not remembered.
  base::ScopedTempFile other_tf;
  ASSERT_TRUE(other_tf.Create());
  base::test::TestFuture<const std::string&> restricted_save;
  file_helper()->Save(
      "https://example.com/other.txt", "remote", /* save_as */ true,
      /* is_base64 */ false,
      FakeSelectFileCallback(ui::SelectedFileInfo(other_tf.path())),
      restricted_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(restricted_save.Wait());
  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsEditedFiles),
              SizeIs(1));
}

TEST_F(DevToolsFileHelperTest, RestrictedAppendOnlyWritesToUserPickedFiles) {
  base::ScopedTempFile local_tf;
  ASSERT_TRUE(local_tf.Create());
  base::ScopedTempFile remote_tf;
  ASSERT_TRUE(remote_tf.Create());
  const std::string local_url = "https://example.com/local.txt";
  const std::string remote_url = "https://example.com/remote.txt";

  base::test::TestFuture<const std::string&> local_save;
  file_helper()->Save(
      local_url, "local", /* save_as */ true,
      /* is_base64 */ false,
      FakeSelectFileCallback(ui::SelectedFileInfo(local_tf.path())),
      local_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(local_save.Wait());

  file_helper()->RestrictToUserMediatedSaves();

  // Files saved before the restriction are forgotten. Append returns without
  // posting any file task for unknown URLs, so the file can be checked
  // synchronously.
  base::MockCallback<base::OnceClosure> unexpected_append;
  EXPECT_CALL(unexpected_append, Run).Times(0);
  file_helper()->Append(local_url, " more", unexpected_append.Get());
  file_helper()->Append(remote_url, " more", unexpected_append.Get());
  EXPECT_EQ(ReadFile(local_tf.path()), "local");

  base::test::TestFuture<const std::string&> remote_save;
  file_helper()->Save(
      remote_url, "remote", /* save_as */ true,
      /* is_base64 */ false,
      FakeSelectFileCallback(ui::SelectedFileInfo(remote_tf.path())),
      remote_save.GetCallback(), base::DoNothing());
  EXPECT_TRUE(remote_save.Wait());

  base::test::TestFuture<void> appended;
  file_helper()->Append(remote_url, " more", appended.GetCallback());
  EXPECT_TRUE(appended.Wait());
  EXPECT_EQ(ReadFile(remote_tf.path()), "remote more");
}

TEST_F(DevToolsFileHelperTest, RestrictDuringPendingSaveCancelsSave) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::string url = "https://example.com/pending.txt";

  DevToolsFileHelper::SelectedCallback pending_selected;
  base::MockCallback<DevToolsFileHelper::SaveCallback> saved;
  EXPECT_CALL(saved, Run).Times(0);
  base::test::TestFuture<void> canceled;

  file_helper()->Save(
      url, "pending", /* save_as */ true, /* is_base64 */ false,
      base::BindLambdaForTesting(
          [&](DevToolsFileHelper::SelectedCallback selected_callback,
              DevToolsFileHelper::CanceledCallback, const base::FilePath&) {
            pending_selected = std::move(selected_callback);
          }),
      saved.Get(), canceled.GetCallback());
  ASSERT_TRUE(pending_selected);

  // Switching to remote while the local dialog is open invalidates the pending
  // selection.
  file_helper()->RestrictToUserMediatedSaves();

  std::move(pending_selected).Run(ui::SelectedFileInfo(tf.path()));
  EXPECT_TRUE(canceled.Wait());
  EXPECT_EQ(ReadFile(tf.path()), "");

  base::MockCallback<base::OnceClosure> unexpected_append;
  EXPECT_CALL(unexpected_append, Run).Times(0);
  file_helper()->Append(url, " more", unexpected_append.Get());
  EXPECT_EQ(ReadFile(tf.path()), "");
}

TEST_F(DevToolsFileHelperTest, SuggestedSavePathUsesLastSaveDirectory) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  PrimeLastSaveDirectory(tf.path());

  EXPECT_EQ(GetSuggestedSavePath("https://example.com/script.js"),
            tf.path().DirName().Append(FILE_PATH_LITERAL("script.js")));
}

TEST_F(DevToolsFileHelperTest, SuggestedSavePathPreservesRawFileName) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  PrimeLastSaveDirectory(tf.path());
  const base::FilePath dir = tf.path().DirName();

  EXPECT_EQ(GetSuggestedSavePath("Trace-20261019T154233.json"),
            dir.Append(FILE_PATH_LITERAL("Trace-20261019T154233.json")));
  EXPECT_EQ(GetSuggestedSavePath("Trace-20261019T154233.json.gz"),
            dir.Append(FILE_PATH_LITERAL("Trace-20261019T154233.json.gz")));
  EXPECT_EQ(GetSuggestedSavePath("CPU-20261019T154233.cpuprofile"),
            dir.Append(FILE_PATH_LITERAL("CPU-20261019T154233.cpuprofile")));
  EXPECT_EQ(
      GetSuggestedSavePath("www.paulirish.com-20261019T154354.har"),
      dir.Append(FILE_PATH_LITERAL("www.paulirish.com-20261019T154354.har")));
}

TEST_F(DevToolsFileHelperTest, SuggestedSavePathFallsBackToDefaultName) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  PrimeLastSaveDirectory(tf.path());
  const base::FilePath dir = tf.path().DirName();

  // URLs or inputs without a usable file name must fall back to the default
  // name.
  for (const char* url : {"https://example.com/", "about:blank",
                          "data:text/plain,hello", "..", ".", ""}) {
    EXPECT_EQ(GetSuggestedSavePath(url),
              dir.Append(FILE_PATH_LITERAL("download")))
        << url;
  }
}

// Regression test: `url` is page-controlled, so the file name derived from it
// must never be able to escape the target directory, no matter how the
// separators and parent references are escaped.
TEST_F(DevToolsFileHelperTest, SuggestedSavePathCannotEscapeDirectory) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  PrimeLastSaveDirectory(tf.path());
  const base::FilePath dir = tf.path().DirName();

  for (const char* url : {
           "https://example.com/a%2F..%2F..%2Fevil.sh",
           "https://example.com/%2e%2e%2f%2e%2e%2fevil.sh",
           "https://example.com/a%5C..%5C..%5Cevil.sh",
           "https://example.com/%2Fetc%2Fpasswd",
           "../../evil.sh",
           "..\\..\\evil.sh",
           "/etc/passwd",
           "a%2F..%2F..%2Fevil.sh",
           "%2e%2e/%2e%2e/evil.sh",
           "C:\\Windows\\System32\\cmd.exe",
           "\\\\server\\share\\evil.sh",
       }) {
    const base::FilePath suggested = GetSuggestedSavePath(url);
    EXPECT_FALSE(suggested.ReferencesParent()) << url;
    EXPECT_EQ(suggested.DirName(), dir) << url;
  }
}

// Regression test: the suggested file name must not carry BiDi control
// characters, which can be used to spoof the extension shown in the dialog.
TEST_F(DevToolsFileHelperTest, SuggestedSavePathStripsBidiControlCharacters) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  PrimeLastSaveDirectory(tf.path());

  for (const char* url : {
           "https://example.com/report%E2%80%AEfdp.exe",
           "report\u202efdp.exe",
       }) {
    const base::FilePath suggested = GetSuggestedSavePath(url);

    EXPECT_EQ(suggested.value().find(FILE_PATH_LITERAL("\u202e")),
              base::FilePath::StringType::npos)
        << url;
    EXPECT_EQ(suggested.DirName(), tf.path().DirName()) << url;
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DevToolsFileHelperTest, SaveToFileContentUri) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::vector<uint8_t> data{'s', 'o', 'm', 'e', ' ', 't', 'e', 'x', 't'};

  base::FilePath content_uri =
      *base::test::android::GetContentUriFromCacheDirFilePath(tf.path());

  ui::SelectedFileInfo file_info(content_uri);
  file_info.display_name = "test.txt";

  base::RunLoop run_loop;
  file_helper()->Save(
      "https://example.com/test.txt", "some text",
      /* save_as */ true,
      /* is_base64 */ false, FakeSelectFileCallback(file_info),
      base::BindLambdaForTesting([&](const std::string&) { run_loop.Quit(); }),
      base::DoNothing());
  run_loop.Run();

  EXPECT_EQ(base::ReadFileToBytes(tf.path()), data);
}

TEST_F(DevToolsFileHelperTest, AppendContentUri) {
  base::ScopedTempFile tf;
  ASSERT_TRUE(tf.Create());
  const std::vector<uint8_t> data{'s', 'o', 'm', 'e', ' ', 't', 'e', 'x', 't'};

  base::FilePath content_uri =
      *base::test::android::GetContentUriFromCacheDirFilePath(tf.path());

  ui::SelectedFileInfo file_info(content_uri);
  file_info.display_name = "test.txt";

  base::test::TestFuture<const std::string&> future1;
  file_helper()->Save("https://example.com/test.txt", "some",
                      /* save_as */ true,
                      /* is_base64 */ false, FakeSelectFileCallback(file_info),
                      future1.GetCallback(), base::DoNothing());
  EXPECT_TRUE(future1.Wait());

  base::test::TestFuture<void> future2;
  file_helper()->Append("https://example.com/test.txt", " text",
                        future2.GetCallback());
  EXPECT_TRUE(future2.Wait());

  EXPECT_EQ(base::ReadFileToBytes(tf.path()), data);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(DevToolsFileHelperTest, AddFileSystemWithIllegalTypeAutomatic) {
  EXPECT_CALL(delegate(), FileSystemAdded("<illegal type>", IsNull()));

  file_helper()->AddFileSystem("automatic", base::DoNothing(),
                               base::DoNothing());

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, AddFileSystemWithIllegalTypeUUID) {
  EXPECT_CALL(delegate(), FileSystemAdded("<illegal type>", IsNull()));

  file_helper()->AddFileSystem(
      base::Uuid::GenerateRandomV4().AsLowercaseString(), base::DoNothing(),
      base::DoNothing());

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, AddFileSystemWithSelectionCanceled) {
  base::MockCallback<DevToolsFileHelper::SelectFileCallback> select_file_cb;
  EXPECT_CALL(select_file_cb, Run).WillOnce(base::test::RunOnceClosure<1>());
  EXPECT_CALL(delegate(), FileSystemAdded("<selection cancelled>", IsNull()));

  file_helper()->AddFileSystem("", select_file_cb.Get(), base::DoNothing());

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemWithRelativePath) {
  base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
  EXPECT_CALL(connect_cb, Run(false));
  EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

  file_helper()->ConnectAutomaticFileSystem(
      "path/to/folder", base::Uuid::GenerateRandomV4(),
      /* add_if_missing */ false, base::DoNothing(), AlwaysAllowConnect(),
      connect_cb.Get());

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemWithNetworkPath) {
  std::vector<std::string> network_paths = {"//attacker.com/share"};
#if BUILDFLAG(IS_WIN)
  network_paths.push_back("\\\\attacker.com\\share");
#endif

  for (const std::string& path_str : network_paths) {
    base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
    EXPECT_CALL(connect_cb, Run(false));
    EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

    file_helper()->ConnectAutomaticFileSystem(
        path_str, base::Uuid::GenerateRandomV4(),
        /* add_if_missing */ false, base::DoNothing(), AlwaysAllowConnect(),
        connect_cb.Get());

    EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
                IsEmpty());
  }
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemWithParentReferences) {
#if BUILDFLAG(IS_WIN)
  std::string traversal_path = "c:\\foo\\bar\\..\\baz";
#else
  std::string traversal_path = "/foo/bar/../baz";
#endif

  base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
  EXPECT_CALL(connect_cb, Run(false));
  EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

  file_helper()->ConnectAutomaticFileSystem(
      traversal_path, base::Uuid::GenerateRandomV4(),
      /* add_if_missing */ false, base::DoNothing(), AlwaysAllowConnect(),
      connect_cb.Get());

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemWithNonExistentPath) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath().AppendASCII("NonExistent");
  base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
  EXPECT_CALL(connect_cb, Run(false));
  EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

  base::RunLoop run_loop;
  ON_CALL(delegate(), FileSystemAdded).WillByDefault([&] { run_loop.Quit(); });
  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), base::Uuid::GenerateRandomV4(),
      /* add_if_missing */ true, base::DoNothing(), AlwaysAllowConnect(),
      connect_cb.Get());
  run_loop.Run();

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemButNotAddingMissing) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath();
  base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
  base::RunLoop run_loop;
  EXPECT_CALL(connect_cb, Run(false)).WillOnce([&]() { run_loop.Quit(); });

  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), base::Uuid::GenerateRandomV4(),
      /* add_if_missing */ false, base::DoNothing(), AlwaysAllowConnect(),
      connect_cb.Get());

  run_loop.Run();

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemWithSensitivePath) {
  base::FilePath sensitive_path = profile()->GetPath();

  base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
  EXPECT_CALL(connect_cb, Run(false));
  EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

  // The ConnectAutomaticFileSystem will call ConfirmSensitiveEntryAccess,
  // which runs asynchronously to check the blocklist.
  base::RunLoop run_loop;
  ON_CALL(delegate(), FileSystemAdded).WillByDefault([&] { run_loop.Quit(); });

  file_helper()->ConnectAutomaticFileSystem(
      sensitive_path.AsUTF8Unsafe(), base::Uuid::GenerateRandomV4(),
      /* add_if_missing */ true, base::DoNothing(), AlwaysAllowConnect(),
      connect_cb.Get());

  run_loop.Run();

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemWithRootPath) {
  std::vector<std::string> root_paths = {"/", "///"};
#if BUILDFLAG(IS_WIN)
  root_paths.insert(root_paths.end(), {"C:\\", "c:/", "D:\\", "D:\\\\"});
#endif

  for (const std::string& path_str : root_paths) {
    SCOPED_TRACE(path_str);
    base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
    EXPECT_CALL(connect_cb, Run(false));
    EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

    file_helper()->ConnectAutomaticFileSystem(
        path_str, base::Uuid::GenerateRandomV4(),
        /* add_if_missing */ true, base::DoNothing(), AlwaysAllowConnect(),
        connect_cb.Get());

    EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
                IsEmpty());
  }
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemWithInvalidCharactersOrDotSegments) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const std::string valid_path = td.GetPath().AsUTF8Unsafe();

  std::vector<std::string> invalid_paths = {
      "",
      " " + valid_path,
      valid_path + " ",
      "/.",
      "/./",
      "/foo/./bar",
      valid_path + std::string("\0/innocent", 10),
      valid_path + "\n",
      valid_path + "\x7f",
      valid_path + "\xc2\x85",
      valid_path + "\xe2\x80\xae",
      valid_path + "\xe2\x81\xa6",
      valid_path + "\xd8\x9c",
      valid_path + "\xff",
      valid_path + "\xe2\x80",
      "\xc2\xa0" + valid_path,
      valid_path + "\xc2\xa0",
      valid_path + "\xe2\x80\x8b",
      valid_path + "\xe2\x80\xa8",
      valid_path + "\xe2\x80\xa9",
      valid_path + "\xe2\x81\xa0",
      valid_path + "\xef\xbb\xbf",
  };
#if BUILDFLAG(IS_WIN)
  invalid_paths.insert(
      invalid_paths.end(),
      {"C:\\.", "D:\\. \\", "C:\\foo.\\bar", "C:\\foo:stream"});
#endif

  for (const std::string& path_str : invalid_paths) {
    SCOPED_TRACE(testing::PrintToString(path_str));
    base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
    EXPECT_CALL(connect_cb, Run(false));
    EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

    file_helper()->ConnectAutomaticFileSystem(
        path_str, base::Uuid::GenerateRandomV4(),
        /* add_if_missing */ true, base::DoNothing(), AlwaysAllowConnect(),
        connect_cb.Get());

    EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
                IsEmpty());
  }
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemWithTrailingSeparatorAndDotProjectDir) {
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));

  const base::FilePath project_dir = td.GetPath().AppendASCII("project");
  const base::FilePath trailing_sep_path = project_dir.AsEndingWithSeparator();
  const base::FilePath dot_app_path = td.GetPath().AppendASCII(".local-app");
  const base::FilePath utf8_path =
      td.GetPath().Append(base::FilePath::FromUTF8Unsafe("פרויקט-日-🚀"));
  const base::FilePath zwj_path =
      td.GetPath().Append(base::FilePath::FromUTF8Unsafe(
          "dev-\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x92\xbb"));
  ASSERT_TRUE(base::CreateDirectory(project_dir));
  ASSERT_TRUE(base::CreateDirectory(dot_app_path));
  ASSERT_TRUE(base::CreateDirectory(utf8_path));
  ASSERT_TRUE(base::CreateDirectory(zwj_path));

  const base::Uuid trailing_sep_uuid = base::Uuid::GenerateRandomV4();
  ConnectAutomaticFileSystem(trailing_sep_path, trailing_sep_uuid,
                             /* already_known */ false);

  const base::Uuid dot_app_uuid = base::Uuid::GenerateRandomV4();
  ConnectAutomaticFileSystem(dot_app_path, dot_app_uuid,
                             /* already_known */ false);

  const base::Uuid utf8_uuid = base::Uuid::GenerateRandomV4();
  ConnectAutomaticFileSystem(utf8_path, utf8_uuid, /* already_known */ false);

  const base::Uuid zwj_uuid = base::Uuid::GenerateRandomV4();
  ConnectAutomaticFileSystem(zwj_path, zwj_uuid, /* already_known */ false);

  const base::DictValue& file_system_paths_value =
      profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths);
  EXPECT_THAT(file_system_paths_value, SizeIs(4));
  EXPECT_THAT(
      file_system_paths_value.FindString(trailing_sep_path.AsUTF8Unsafe()),
      Pointee(trailing_sep_uuid.AsLowercaseString()));
  EXPECT_THAT(file_system_paths_value.FindString(dot_app_path.AsUTF8Unsafe()),
              Pointee(dot_app_uuid.AsLowercaseString()));
  EXPECT_THAT(file_system_paths_value.FindString(utf8_path.AsUTF8Unsafe()),
              Pointee(utf8_uuid.AsLowercaseString()));
  EXPECT_THAT(file_system_paths_value.FindString(zwj_path.AsUTF8Unsafe()),
              Pointee(zwj_uuid.AsLowercaseString()));
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemWithSensitiveWriteSubdirectories) {
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());
  base::ScopedTempDir repo_dir;
  ASSERT_TRUE(
      repo_dir.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath git_dir = repo_dir.GetPath().AppendASCII(".git");
  const base::FilePath git_hooks_dir = git_dir.AppendASCII("hooks");
  const base::FilePath git_objects_info_dir =
      git_dir.AppendASCII("objects").AppendASCII("info");
  const base::FilePath git_refs_dir = git_dir.AppendASCII("refs");
  ASSERT_TRUE(base::CreateDirectory(git_hooks_dir));
  ASSERT_TRUE(base::CreateDirectory(git_objects_info_dir));
  ASSERT_TRUE(base::CreateDirectory(git_refs_dir));

  for (const base::FilePath& blocked_path :
       {git_dir, git_hooks_dir, git_objects_info_dir}) {
    SCOPED_TRACE(blocked_path);
    base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
    EXPECT_CALL(connect_cb, Run(false));
    EXPECT_CALL(delegate(), FileSystemAdded("<illegal path>", IsNull()));

    base::RunLoop run_loop;
    ON_CALL(delegate(), FileSystemAdded).WillByDefault([&] {
      run_loop.Quit();
    });

    file_helper()->ConnectAutomaticFileSystem(
        blocked_path.AsUTF8Unsafe(), base::Uuid::GenerateRandomV4(),
        /* add_if_missing */ true,
        base::BindLambdaForTesting([&](const std::string&,
                                       const std::u16string&,
                                       base::OnceCallback<void(bool)>) {
          ADD_FAILURE() << "Blocked path should not prompt for permission: "
                        << blocked_path;
          run_loop.Quit();
        }),
        AlwaysAllowConnect(), connect_cb.Get());

    run_loop.Run();

    EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
                IsEmpty());
  }

  const base::Uuid repo_uuid = base::Uuid::GenerateRandomV4();
  ConnectAutomaticFileSystem(repo_dir.GetPath(), repo_uuid,
                             /* already_known */ false);

  const base::Uuid refs_uuid = base::Uuid::GenerateRandomV4();
  ConnectAutomaticFileSystem(git_refs_dir, refs_uuid,
                             /* already_known */ false);

  const base::DictValue& file_system_paths_value =
      profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths);
  EXPECT_THAT(file_system_paths_value, SizeIs(2));
  EXPECT_THAT(
      file_system_paths_value.FindString(repo_dir.GetPath().AsUTF8Unsafe()),
      Pointee(repo_uuid.AsLowercaseString()));
  EXPECT_THAT(file_system_paths_value.FindString(git_refs_dir.AsUTF8Unsafe()),
              Pointee(refs_uuid.AsLowercaseString()));
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemInfoBarDenied) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath();

  ConnectAutomaticFileSystem(path, base::Uuid::GenerateRandomV4(),
                             /* already_known */ false,
                             /* permission_granted */ false);

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemAlreadyKnown) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath();
  base::Uuid uuid = base::Uuid::GenerateRandomV4();

  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  ConnectAutomaticFileSystem(path, uuid, /* already_known */ true);

  const base::DictValue& file_system_paths_value =
      profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths);
  EXPECT_THAT(file_system_paths_value, SizeIs(1));
  EXPECT_THAT(file_system_paths_value.FindString(path.AsUTF8Unsafe()),
              Pointee(uuid.AsLowercaseString()));
}

TEST_F(DevToolsFileHelperTest, ConnectAutomaticFileSystemNewlyAdded) {
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath();
  base::Uuid uuid = base::Uuid::GenerateRandomV4();

  ConnectAutomaticFileSystem(path, uuid, /* already_known */ false);

  const base::DictValue& file_system_paths_value =
      profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths);
  EXPECT_THAT(file_system_paths_value, SizeIs(1));
  EXPECT_THAT(file_system_paths_value.FindString(path.AsUTF8Unsafe()),
              Pointee(uuid.AsLowercaseString()));
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemRejectedWhenDisallowedAtStart) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath path = td.GetPath();
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  {
    ScopedDictPrefUpdate update(profile()->GetPrefs(),
                                prefs::kDevToolsFileSystemPaths);
    update.Get().Set(path.AsUTF8Unsafe(), uuid.AsLowercaseString());
  }
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  base::MockCallback<DevToolsFileHelper::ConnectCallback> connect_cb;
  EXPECT_CALL(connect_cb, Run(false));

  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), uuid, /*add_if_missing=*/false, base::DoNothing(),
      base::BindRepeating([] { return false; }), connect_cb.Get());

  EXPECT_FALSE(file_helper()->IsFileSystemAdded(path.AsUTF8Unsafe()));
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemRejectedWhenDisallowedAfterBlocklistCheck) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath path = td.GetPath();
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  {
    ScopedDictPrefUpdate update(profile()->GetPrefs(),
                                prefs::kDevToolsFileSystemPaths);
    update.Get().Set(path.AsUTF8Unsafe(), uuid.AsLowercaseString());
  }
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  base::MockCallback<DevToolsFileHelper::CanConnectCallback> can_connect;
  EXPECT_CALL(can_connect, Run())
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  base::test::TestFuture<bool> connected;
  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), uuid, /*add_if_missing=*/false, base::DoNothing(),
      can_connect.Get(), connected.GetCallback());

  EXPECT_FALSE(connected.Get());
  EXPECT_FALSE(file_helper()->IsFileSystemAdded(path.AsUTF8Unsafe()));
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemRejectedWhenDisallowedAfterDirectoryCheck) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath path = td.GetPath();
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  base::MockCallback<DevToolsFileHelper::CanConnectCallback> can_connect;
  EXPECT_CALL(can_connect, Run())
      .WillOnce(Return(true))
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  base::MockCallback<DevToolsFileHelper::HandlePermissionsCallback>
      handle_permissions_callback;
  EXPECT_CALL(handle_permissions_callback, Run).Times(0);

  base::test::TestFuture<bool> connected;
  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), uuid, /*add_if_missing=*/true,
      handle_permissions_callback.Get(), can_connect.Get(),
      connected.GetCallback());

  EXPECT_FALSE(connected.Get());
  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemRejectedWhenDisallowedDuringPermissionPrompt) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath path = td.GetPath();
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  bool can_connect = true;
  base::RunLoop prompt_shown;
  base::OnceCallback<void(bool)> pending_permission_callback;
  base::test::TestFuture<bool> connected;
  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), uuid, /*add_if_missing=*/true,
      base::BindLambdaForTesting([&](const std::string&, const std::u16string&,
                                     base::OnceCallback<void(bool)> callback) {
        pending_permission_callback = std::move(callback);
        prompt_shown.Quit();
      }),
      base::BindLambdaForTesting([&] { return can_connect; }),
      connected.GetCallback());
  prompt_shown.Run();

  can_connect = false;
  std::move(pending_permission_callback).Run(/*allowed=*/true);

  EXPECT_FALSE(connected.Get());
  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
  EXPECT_FALSE(file_helper()->IsFileSystemAdded(path.AsUTF8Unsafe()));
}

TEST_F(DevToolsFileHelperTest,
       ConnectAutomaticFileSystemNewlyAddedRegistersBeforeConnectCallback) {
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath path = td.GetPath();
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  const DevToolsFileHelper::FileSystem file_system{
      "automatic", "test", "filesystem:test", path.AsUTF8Unsafe()};

  EXPECT_CALL(storage(), RegisterFileSystem(path, "automatic"))
      .WillOnce(Return(file_system));
  EXPECT_CALL(delegate(), FileSystemAdded(IsEmpty(), Pointee(file_system)));

  bool added_when_connected = false;
  base::test::TestFuture<bool> connected;
  file_helper()->ConnectAutomaticFileSystem(
      path.AsUTF8Unsafe(), uuid, /*add_if_missing=*/true,
      base::BindLambdaForTesting([](const std::string&, const std::u16string&,
                                    base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(/*allowed=*/true);
      }),
      AlwaysAllowConnect(), base::BindLambdaForTesting([&](bool success) {
        added_when_connected =
            file_helper()->IsFileSystemAdded(path.AsUTF8Unsafe());
        connected.SetValue(success);
      }));

  EXPECT_TRUE(connected.Get());
  EXPECT_TRUE(added_when_connected);
  // Flush the posted pref-change task to ensure it does not register twice.
  base::RunLoop run_loop;
  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                               run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(DevToolsFileHelperTest, ConnectAndDisconnectKnownAutomaticFileSystem) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath();
  base::Uuid uuid = base::Uuid::GenerateRandomV4();

  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  {
    // Connect the known automatic file system.
    ConnectAutomaticFileSystem(path, uuid, /* already_known */ true);
    EXPECT_TRUE(file_helper()->IsFileSystemAdded(path.AsUTF8Unsafe()));
  }

  EXPECT_CALL(storage(), UnregisterFileSystem(path));
  EXPECT_CALL(delegate(), FileSystemRemoved(path.AsUTF8Unsafe()));

  {
    // Disconnect the previously connected automatic file system.
    base::RunLoop run_loop;
    ON_CALL(delegate(), FileSystemRemoved).WillByDefault([&] {
      run_loop.Quit();
    });
    file_helper()->DisconnectAutomaticFileSystem(path.AsUTF8Unsafe());
    run_loop.Run();

    EXPECT_FALSE(file_helper()->IsFileSystemAdded(path.AsUTF8Unsafe()));
  }
}

TEST_F(DevToolsFileHelperTest, DisconnectAutomaticFileSystemNotConnected) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));

  file_helper()->DisconnectAutomaticFileSystem(td.GetPath().AsUTF8Unsafe());
}

TEST_F(DevToolsFileHelperTest, RemoveAutomaticFileSystemNotConnected) {
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath path = td.GetPath();
  base::Uuid uuid = base::Uuid::GenerateRandomV4();
  {
    ScopedDictPrefUpdate update(profile()->GetPrefs(),
                                prefs::kDevToolsFileSystemPaths);
    update.Get().Set(path.AsUTF8Unsafe(), uuid.AsLowercaseString());
  }

  file_helper()->RemoveFileSystem(path.AsUTF8Unsafe());

  EXPECT_THAT(profile()->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths),
              IsEmpty());
}

TEST_F(DevToolsFileHelperTest, IsFileInFileSystem) {
  EXPECT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  base::FilePath fs_path = td.GetPath();
  base::Uuid uuid = base::Uuid::GenerateRandomV4();

  // 1. Initially, should be false since no filesystem is connected/added.
  base::FilePath file_path = fs_path.AppendASCII("src").AppendASCII("index.js");
  EXPECT_FALSE(file_helper()->IsFileInFileSystem(file_path.AsUTF8Unsafe()));
  EXPECT_FALSE(file_helper()->IsFileInFileSystem(fs_path.AsUTF8Unsafe()));

  // 2. Add and connect a file system.
  ConnectAutomaticFileSystem(fs_path, uuid, /* already_known */ true);

  // 3. Now verify IsFileInFileSystem behaviors.
  // - Exact match (with or without trailing separator) should be true.
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(fs_path.AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(
      fs_path.AsEndingWithSeparator().AsUTF8Unsafe()));
  // - Subpath should be true.
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(file_path.AsUTF8Unsafe()));
  // - Siblings/outside paths should be false.
  base::FilePath parent_path = fs_path.DirName();
  EXPECT_FALSE(file_helper()->IsFileInFileSystem(parent_path.AsUTF8Unsafe()));

  base::FilePath other_path =
      parent_path.AppendASCII("OtherFolder").AppendASCII("file.txt");
  EXPECT_FALSE(file_helper()->IsFileInFileSystem(other_path.AsUTF8Unsafe()));

  // - Directory traversal attacks (using parent references) should be blocked.
  base::FilePath traversal_path =
      fs_path.AppendASCII("..").AppendASCII("escape.txt");
  EXPECT_FALSE(
      file_helper()->IsFileInFileSystem(traversal_path.AsUTF8Unsafe()));

  base::FilePath deep_traversal_path = fs_path.AppendASCII("src")
                                           .AppendASCII("..")
                                           .AppendASCII("..")
                                           .AppendASCII("escape.txt");
  EXPECT_FALSE(
      file_helper()->IsFileInFileSystem(deep_traversal_path.AsUTF8Unsafe()));

  // 4. Disconnect the file system and verify it returns to false.
  EXPECT_CALL(storage(), UnregisterFileSystem(fs_path));
  EXPECT_CALL(delegate(), FileSystemRemoved(fs_path.AsUTF8Unsafe()));
  {
    base::RunLoop run_loop_disconnect;
    ON_CALL(delegate(), FileSystemRemoved).WillByDefault([&] {
      run_loop_disconnect.Quit();
    });
    file_helper()->DisconnectAutomaticFileSystem(fs_path.AsUTF8Unsafe());
    run_loop_disconnect.Run();
  }

  EXPECT_FALSE(file_helper()->IsFileInFileSystem(fs_path.AsUTF8Unsafe()));
  EXPECT_FALSE(file_helper()->IsFileInFileSystem(file_path.AsUTF8Unsafe()));

  // 5. Verify matching when the registered workspace root itself ends with a
  // trailing separator.
  base::FilePath fs_path_with_sep = fs_path.AsEndingWithSeparator();
  ConnectAutomaticFileSystem(fs_path_with_sep, uuid, /* already_known */ true);
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(fs_path.AsUTF8Unsafe()));
  EXPECT_TRUE(
      file_helper()->IsFileInFileSystem(fs_path_with_sep.AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(file_path.AsUTF8Unsafe()));

  EXPECT_CALL(storage(), UnregisterFileSystem(fs_path_with_sep));
  EXPECT_CALL(delegate(), FileSystemRemoved(fs_path_with_sep.AsUTF8Unsafe()));
  {
    base::RunLoop run_loop_disconnect;
    ON_CALL(delegate(), FileSystemRemoved).WillByDefault([&] {
      run_loop_disconnect.Quit();
    });
    file_helper()->DisconnectAutomaticFileSystem(
        fs_path_with_sep.AsUTF8Unsafe());
    run_loop_disconnect.Run();
  }

#if BUILDFLAG(IS_WIN)
  // 6. On Windows, verify a forward-slash registered root matches backslash
  // queries.
  base::FilePath forward_slash_fs_path =
      fs_path.NormalizePathSeparatorsTo(FILE_PATH_LITERAL('/'));
  base::FilePath backslash_fs_path = fs_path.NormalizePathSeparators();
  ASSERT_NE(forward_slash_fs_path.value(), backslash_fs_path.value());
  ConnectAutomaticFileSystem(forward_slash_fs_path, uuid,
                             /* already_known */ true);
  EXPECT_TRUE(
      file_helper()->IsFileInFileSystem(backslash_fs_path.AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(
      backslash_fs_path.AsEndingWithSeparator().AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(
      file_path.NormalizePathSeparators().AsUTF8Unsafe()));

  EXPECT_CALL(storage(), UnregisterFileSystem(forward_slash_fs_path));
  EXPECT_CALL(delegate(),
              FileSystemRemoved(forward_slash_fs_path.AsUTF8Unsafe()));
  {
    base::RunLoop run_loop_disconnect;
    ON_CALL(delegate(), FileSystemRemoved).WillByDefault([&] {
      run_loop_disconnect.Quit();
    });
    file_helper()->DisconnectAutomaticFileSystem(
        forward_slash_fs_path.AsUTF8Unsafe());
    run_loop_disconnect.Run();
  }
#endif  // BUILDFLAG(IS_WIN)
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DevToolsFileHelperTest, IsFileInFileSystemVirtualDocumentPath) {
  base::FilePath cache_dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_CACHE, &cache_dir));
  base::ScopedTempDir td;
  ASSERT_TRUE(td.CreateUniqueTempDirUnderPath(cache_dir));
  std::optional<base::FilePath> saf_dir =
      base::test::android::GetVirtualDocumentPathFromCacheDirDirectory(
          td.GetPath());
  ASSERT_TRUE(saf_dir.has_value());
  base::FilePath saf_path = *saf_dir;

  DevToolsFileHelper::FileSystem file_system{"", "test", "filesystem:test",
                                             saf_path.AsUTF8Unsafe()};
  EXPECT_CALL(storage(), RegisterFileSystem(saf_path, ""))
      .WillOnce(Return(file_system));
  EXPECT_CALL(delegate(), FileSystemAdded(IsEmpty(), Pointee(file_system)));

  ASSERT_THAT(file_helper()->GetFileSystems(), IsEmpty());

  base::RunLoop run_loop;
  ON_CALL(delegate(), FileSystemAdded).WillByDefault([&] { run_loop.Quit(); });
  file_helper()->AddFileSystem(
      "", FakeSelectFileCallback(ui::SelectedFileInfo(saf_path)),
      base::BindRepeating([](const std::string&, const std::u16string&,
                             base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(true);
      }));
  run_loop.Run();

  // NavigatorView passes a trailing '/' when opening the root workspace folder.
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(saf_path.AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(
      saf_path.AsEndingWithSeparator().AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(
      saf_path.AppendASCII("sub").AsUTF8Unsafe()));
  EXPECT_TRUE(file_helper()->IsFileInFileSystem(
      saf_path.AppendASCII("hello.js").AsUTF8Unsafe()));
}
#endif  // BUILDFLAG(IS_ANDROID)
