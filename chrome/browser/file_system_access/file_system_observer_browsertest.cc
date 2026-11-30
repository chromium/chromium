// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/file_system_access/chrome_file_system_access_permission_context.h"
#include "chrome/browser/file_system_access/file_system_access_permission_request_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/permissions/permission_util.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"

namespace {

#define GET_FILE                                    \
  "const [file] = await self.showOpenFilePicker();" \
  "self.entry = file;"

#define TRY_CATCH_OBSERVE_FILE                         \
  "async function onChange(records, observer) {"       \
  "  numRecords += records.length;"                    \
  "};"                                                 \
  "const observer = new FileSystemObserver(onChange);" \
  "try {"                                              \
  "  await observer.observe(self.entry);"              \
  "} catch (e) {"                                      \
  "  return e.toString();"                             \
  "}"                                                  \
  "return 'success';"

constexpr char kSuccessMessage[] = "success";
constexpr char kSecurityErrorMessage[] =
    "SecurityError: Storage directory access is denied.";

}  // namespace

class TestFileSystemAccessPermissionContext
    : public ChromeFileSystemAccessPermissionContext {
 public:
  explicit TestFileSystemAccessPermissionContext(
      content::BrowserContext* context)
      : ChromeFileSystemAccessPermissionContext(context) {}
  ~TestFileSystemAccessPermissionContext() override = default;

 private:
  base::WeakPtrFactory<TestFileSystemAccessPermissionContext> weak_factory_{
      this};
};

class FileSystemObserverTest : public InProcessBrowserTest {
 public:
  FileSystemObserverTest() = default;
  ~FileSystemObserverTest() override = default;

  FileSystemObserverTest(const FileSystemObserverTest&) = delete;
  FileSystemObserverTest& operator=(const FileSystemObserverTest&) = delete;

  void SetUpOnMainThread() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
#if BUILDFLAG(IS_WIN)
    // Convert path to long format to avoid mixing long and 8.3 formats in test.
    ASSERT_TRUE(temp_dir_.Set(base::MakeLongFilePath(temp_dir_.Take())));
#elif BUILDFLAG(IS_MAC)
    // Temporary files in Mac are created under /var/, which is a symlink that
    // resolves to /private/var/. Set `temp_dir_` directly to the resolved file
    // path, given that the expected FSEvents event paths are reported as
    // resolved paths.
    base::FilePath resolved_path =
        base::MakeAbsoluteFilePath(temp_dir_.GetPath());
    if (!resolved_path.empty()) {
      temp_dir_.Take();
      ASSERT_TRUE(temp_dir_.Set(resolved_path));
    }
#endif
    ASSERT_TRUE(embedded_test_server()->Start());
    test_url_ = embedded_test_server()->GetURL("/title1.html");

    InProcessBrowserTest::SetUpOnMainThread();
  }

  void TearDown() override {
    ASSERT_TRUE(temp_dir_.Delete());
    ui::SelectFileDialog::SetFactory(nullptr);
    InProcessBrowserTest::TearDown();
  }

  content::WebContents* GetWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  base::FilePath CreateFileToBePicked() {
    base::FilePath file_path;
    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      EXPECT_TRUE(
          base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &file_path));
      EXPECT_TRUE(base::WriteFile(file_path, "observe me"));
    }

    ui::SelectFileDialog::SetFactory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{file_path}));
    EXPECT_TRUE(NavigateToURL(GetWebContents(), test_url_));
    return file_path;
  }

  base::FilePath CreateDirectoryToBePicked() {
    base::FilePath dir_path;
    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      EXPECT_TRUE(base::CreateTemporaryDirInDir(
          temp_dir_.GetPath(), FILE_PATH_LITERAL("test"), &dir_path));
    }

    ui::SelectFileDialog::SetFactory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{dir_path}));
    EXPECT_TRUE(NavigateToURL(GetWebContents(), test_url_));
    return dir_path;
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Enable experimental web platform features to enable read/write access.
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "FileSystemObserver");
  }

  void ConfigureCookieSetting(const GURL& url, ContentSetting setting) {
    CookieSettingsFactory::GetForProfile(browser()->GetProfile())
        ->SetCookieSetting(url, setting);
  }

  bool SupportsReportingModifiedPath() const {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_MAC)
    return true;
#else
    return false;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_MAC)
  }

  bool SupportsChangeInfo() const { return SupportsReportingModifiedPath(); }

  // Installs `self.observer` and JS helpers that buffer `FileSystemObserver`
  // record types and resolve waiting tests as soon as expected records arrive
  // (falling back to `action_timeout()` so C++ assertions report what arrived).
  void SetUpRecordCollector() {
    std::string script = content::JsReplace(
        R"""((() => {
          self.actionTimeoutMs = $1;
          self.tinyTimeoutMs = $2;

          // Buffered record.type values delivered since the last drain.
          let records = [];
          // Active waiter registered by waitForRecordsWhere(), if any.
          let pendingWait = null;

          // If a waiter is active and its predicate holds on the buffered
          // records, cancel its fallback timer, drain the buffer, and resolve
          // it with the drained snapshot.
          function maybeResolveWait() {
            if (pendingWait && pendingWait.predicate(records)) {
              const {resolve, timerId} = pendingWait;
              pendingWait = null;
              clearTimeout(timerId);
              const result = [...records];
              records = [];
              resolve(result);
            }
          }

          // Appends incoming observer records and wakes any satisfied waiter.
          function onChange(recs) {
            records.push(...recs.map(record => record.type));
            maybeResolveWait();
          }
          self.observer = new FileSystemObserver(onChange);

          // Resolves with (and drains) buffered records once `predicate` holds.
          // If `predicate` already holds (events arrived before waiting),
          // resolves immediately; otherwise waits for onChange() up to
          // `actionTimeoutMs`, returning whatever arrived on timeout so C++
          // assertions produce a clear failure rather than hanging.
          function waitForRecordsWhere(predicate) {
            if (predicate(records)) {
              const result = [...records];
              records = [];
              return Promise.resolve(result);
            }
            const {promise, resolve} = Promise.withResolvers();
            const timerId = setTimeout(() => {
              pendingWait = null;
              const result = [...records];
              records = [];
              resolve(result);
            }, self.actionTimeoutMs);
            pendingWait = {predicate, resolve, timerId};
            return promise;
          }

          // Waits for at least one change record after modifying a watched
          // file or directory.
          self.waitForNonEmptyRecords = () =>
              waitForRecordsWhere(recs => recs.length > 0);
          // Waits until an 'errored' record arrives (e.g., after revoking
          // permissions), preserving any trailing change records before it.
          self.waitForErroredRecord = () =>
              waitForRecordsWhere(recs => recs.includes('errored'));
          // Waits `tinyTimeoutMs` to let any in-flight notifications settle,
          // then drains and returns all buffered records.
          self.takeRecordsAfterDelay = () => {
            const {promise, resolve} = Promise.withResolvers();
            setTimeout(() => {
              const result = [...records];
              records = [];
              resolve(result);
            }, self.tinyTimeoutMs);
            return promise;
          };
        })())""",
        base::Int64ToValue(TestTimeouts::action_timeout().InMilliseconds()),
        base::Int64ToValue(TestTimeouts::tiny_timeout().InMilliseconds()));
    ASSERT_TRUE(ExecJs(GetWebContents(), script));
  }

  void ExpectErroredRecord(std::string_view initial_change_type) {
    auto records = EvalJs(GetWebContents(), "waitForErroredRecord()")
                       .TakeValue()
                       .TakeList();

    const std::string modified_change_type =
        SupportsChangeInfo() ? "modified" : "unknown";
    // A second notification from the previous WriteFile() may arrive before
    // "errored", so allow trailing change events prior to the single "errored"
    // record.
    ASSERT_THAT(records, testing::Not(testing::IsEmpty()));
    EXPECT_THAT(records.back().GetString(), testing::StrEq("errored"));
    for (size_t i = 0; i + 1 < records.size(); ++i) {
      EXPECT_THAT(records[i].GetString(),
                  testing::AnyOf(testing::StrEq(initial_change_type),
                                 testing::StrEq(modified_change_type)));
    }
  }

  void ExpectNoRecordsAfterWrite(const base::FilePath& file_to_modify) {
    // Watch a sibling sentinel directory so we wait for a real OS file-watcher
    // round-trip after writing to `file_to_modify`, rather than sleeping for
    // `action_timeout()`.
    base::FilePath sentinel_dir;
    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      ASSERT_TRUE(base::CreateTemporaryDirInDir(
          temp_dir_.GetPath(), FILE_PATH_LITERAL("sentinel"), &sentinel_dir));
    }

    FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
        ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);
    ui::SelectFileDialog::SetFactory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{sentinel_dir}));

    std::string sentinel_script = content::JsReplace(
        R"""((async () => {
          const supportsModifiedPath = $1;
          const {promise, resolve} = Promise.withResolvers();
          // Resolves once the OS watcher reports the subsequent write to
          // `done.txt` in the sibling sentinel directory (or any event on
          // platforms that do not populate `relativePathComponents`).
          self.sentinelPromise = promise;
          const sentinelDir = await self.showDirectoryPicker();
          self.sentinelObserver = new FileSystemObserver((recs) => {
            const matched = supportsModifiedPath
                ? recs.some(r => r.relativePathComponents.length === 1 &&
                                 r.relativePathComponents[0] === 'done.txt')
                : recs.length > 0;
            if (matched) {
              resolve(true);
            }
          });
          await self.sentinelObserver.observe(sentinelDir,
                                              { recursive: false });
        })())""",
        SupportsReportingModifiedPath());
    ASSERT_TRUE(ExecJs(GetWebContents(), sentinel_script));

    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      ASSERT_TRUE(base::WriteFile(file_to_modify, "content v2"));
      ASSERT_TRUE(base::WriteFile(
          sentinel_dir.Append(FILE_PATH_LITERAL("done.txt")), "done"));
    }

    auto records = EvalJs(GetWebContents(), R"""((async () => {
          // Wait for the sentinel observer to report `done.txt` (written after
          // `file_to_modify`), bounded by `actionTimeoutMs` so a missed
          // sentinel notification fails explicitly instead of hanging.
          let timeoutId = null;
          const sentinelObserved = await Promise.race([
            self.sentinelPromise,
            new Promise(resolve => {
              timeoutId = setTimeout(() => resolve(false),
                                     self.actionTimeoutMs);
            }),
          ]);
          clearTimeout(timeoutId);
          self.sentinelObserver.disconnect();
          if (!sentinelObserved) {
            throw new Error('Timed out waiting for sentinel file change');
          }
          // After the sentinel proves OS file-watcher events have flowed
          // through, wait a short grace window (`tinyTimeoutMs`) for any
          // in-flight cross-watcher events and return whatever `self.observer`
          // buffered (expected to be empty).
          return await self.takeRecordsAfterDelay();
        })())""")
                       .TakeValue()
                       .TakeList();

    // Expect that no more events are received after it's errored.
    ASSERT_THAT(records, testing::IsEmpty());
  }

 protected:
  base::ScopedTempDir temp_dir_;
  GURL test_url_;
};

IN_PROC_BROWSER_TEST_F(FileSystemObserverTest, StorageAccessAllowed) {
  CreateFileToBePicked();
  ConfigureCookieSetting(test_url_, CONTENT_SETTING_ALLOW);

  // Start observing the file.
  std::string script =
      // clang-format off
      "(async () => {"
         GET_FILE
         TRY_CATCH_OBSERVE_FILE
      "})()";
  // clang-format on
  EXPECT_EQ(EvalJs(GetWebContents(), script), kSuccessMessage);
}

IN_PROC_BROWSER_TEST_F(FileSystemObserverTest, StorageAccessBlocked) {
  CreateFileToBePicked();
  ConfigureCookieSetting(test_url_, CONTENT_SETTING_ALLOW);

  // Pick a file to observe.
  std::string script =
      // clang-format off
      "(async () => {"
         GET_FILE
      "})()";
  // clang-format on
  EXPECT_TRUE(ExecJs(GetWebContents(), script));

  ConfigureCookieSetting(test_url_, CONTENT_SETTING_BLOCK);
  // Attempt to observe the file. This should fail as the storage access is
  // blocked.
  script =
      // clang-format off
      "(async () => {"
        TRY_CATCH_OBSERVE_FILE
      "})()";
  // clang-format on
  EXPECT_EQ(EvalJs(GetWebContents(), script), kSecurityErrorMessage);
}

IN_PROC_BROWSER_TEST_F(FileSystemObserverTest,
                       StorageAccessChangeFromAllowedToBlocked) {
  CreateFileToBePicked();
  ConfigureCookieSetting(test_url_, CONTENT_SETTING_ALLOW);

  // Start observing the file.
  std::string script =
      // clang-format off
      "(async () => {"
        GET_FILE
        TRY_CATCH_OBSERVE_FILE
      "})()";
  // clang-format on
  EXPECT_EQ(EvalJs(GetWebContents(), script), kSuccessMessage);

  ConfigureCookieSetting(test_url_, CONTENT_SETTING_BLOCK);

  // The cached value will be used. So, the new state will be ignored.
  EXPECT_EQ(EvalJs(GetWebContents(), script), kSuccessMessage);
}

IN_PROC_BROWSER_TEST_F(FileSystemObserverTest,
                       StorageAccessChangeFromBlockedToAllowed) {
  CreateFileToBePicked();
  ConfigureCookieSetting(test_url_, CONTENT_SETTING_ALLOW);

  // Pick a file to observe.
  std::string script =
      // clang-format off
      "(async () => {"
         GET_FILE
      "})()";
  // clang-format on
  EXPECT_TRUE(ExecJs(GetWebContents(), script));

  ConfigureCookieSetting(test_url_, CONTENT_SETTING_BLOCK);
  // Attempt to observe the file. This should fail as the storage access is
  // blocked.
  script =
      // clang-format off
      "(async () => {"
        TRY_CATCH_OBSERVE_FILE
      "})()";
  // clang-format on
  EXPECT_EQ(EvalJs(GetWebContents(), script), kSecurityErrorMessage);

  ConfigureCookieSetting(test_url_, CONTENT_SETTING_ALLOW);

  // The cached value will be used. So, the new state will be ignored.
  EXPECT_EQ(EvalJs(GetWebContents(), script), kSecurityErrorMessage);
}

IN_PROC_BROWSER_TEST_F(FileSystemObserverTest,
                       ErrorsAfterPermissionsAreRevoked) {
  auto file = CreateFileToBePicked();

  auto* browser_profile = browser()->GetProfile();
  TestFileSystemAccessPermissionContext permission_context(browser_profile);
  content::SetFileSystemAccessPermissionContext(browser_profile,
                                                &permission_context);
  base::ScopedClosureRunner reset_permission_context(base::BindOnce(
      [](content::BrowserContext* context) {
        content::SetFileSystemAccessPermissionContext(context, nullptr);
      },
      browser_profile));

  ASSERT_NO_FATAL_FAILURE(SetUpRecordCollector());
  ASSERT_TRUE(ExecJs(GetWebContents(), R"""((async () => {
    const [file] = await self.showOpenFilePicker();
    await self.observer.observe(file);
  })())"""));

  const std::string expected_change_type =
      SupportsChangeInfo() ? "modified" : "unknown";
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(file, "content"));
    auto records = EvalJs(GetWebContents(), "waitForNonEmptyRecords()")
                       .TakeValue()
                       .TakeList();

    // Expect that we received at least one "modified" event.
    ASSERT_THAT(records, testing::Not(testing::IsEmpty()));
    EXPECT_THAT(records.front().GetString(),
                testing::StrEq(expected_change_type));
  }

  auto origin = url::Origin::Create(test_url_);
  permission_context.RevokeGrants(origin);

  ASSERT_NO_FATAL_FAILURE(ExpectErroredRecord(expected_change_type));
  ASSERT_NO_FATAL_FAILURE(ExpectNoRecordsAfterWrite(file));
}

IN_PROC_BROWSER_TEST_F(FileSystemObserverTest,
                       ErrorsAfterRevokeAllActiveGrants) {
  auto dir = CreateDirectoryToBePicked();

  auto* browser_profile = browser()->GetProfile();
  TestFileSystemAccessPermissionContext permission_context(browser_profile);
  content::SetFileSystemAccessPermissionContext(browser_profile,
                                                &permission_context);
  base::ScopedClosureRunner reset_permission_context(base::BindOnce(
      [](content::BrowserContext* context) {
        content::SetFileSystemAccessPermissionContext(context, nullptr);
      },
      browser_profile));

  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  ASSERT_NO_FATAL_FAILURE(SetUpRecordCollector());
  ASSERT_TRUE(ExecJs(GetWebContents(), R"""((async () => {
    const dir = await self.showDirectoryPicker();
    await self.observer.observe(dir, { recursive: false });
  })())"""));

  base::FilePath file = dir.Append(FILE_PATH_LITERAL("file.txt"));
  const std::string expected_change_type =
      SupportsChangeInfo() ? "appeared" : "unknown";
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(file, "content"));
    auto records = EvalJs(GetWebContents(), "waitForNonEmptyRecords()")
                       .TakeValue()
                       .TakeList();

    // We expect to receive an "appeared" event when the file is created.
    ASSERT_THAT(records, testing::Not(testing::IsEmpty()));
    EXPECT_THAT(records.front().GetString(),
                testing::StrEq(expected_change_type));
  }

  permission_context.RevokeAllActiveGrants();

  ASSERT_NO_FATAL_FAILURE(ExpectErroredRecord(expected_change_type));
  ASSERT_NO_FATAL_FAILURE(ExpectNoRecordsAfterWrite(file));
}
