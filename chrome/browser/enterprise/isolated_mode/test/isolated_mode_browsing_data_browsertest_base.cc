// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/isolated_mode/test/isolated_mode_browsing_data_browsertest_base.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/base_paths.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/download/public/common/download_task_runner.h"
#include "components/enterprise/isolated_mode/isolated_mode_features.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/content_paths.h"
#include "content/public/test/browser_test_base.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/leveldatabase/leveldb_chrome.h"
#include "third_party/leveldatabase/src/db/filename.h"
#include "third_party/leveldatabase/src/include/leveldb/dumpfile.h"
#include "third_party/leveldatabase/src/include/leveldb/env.h"
#include "third_party/leveldatabase/src/include/leveldb/slice.h"
#include "third_party/leveldatabase/src/include/leveldb/status.h"
#include "url/gurl.h"

namespace enterprise_isolated_mode {

namespace {

class StringWritableFile : public leveldb::WritableFile {
 public:
  explicit StringWritableFile(std::string* buffer)
      : buffer_(raw_ref<std::string>::from_ptr(buffer)) {}

  // leveldb::WritableFile:
  leveldb::Status Append(const leveldb::Slice& data) override {
    buffer_->append(data.data(), data.size());
    return leveldb::Status::OK();
  }
  leveldb::Status Close() override { return leveldb::Status::OK(); }
  leveldb::Status Flush() override { return leveldb::Status::OK(); }
  leveldb::Status Sync() override { return leveldb::Status::OK(); }

 private:
  const raw_ref<std::string> buffer_;
};

void FlushDownloadTaskRunner() {
  base::RunLoop run_loop;
  download::GetDownloadTaskRunner()->PostTaskAndReply(
      FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
  run_loop.Run();
}

void CheckContentForCanaries(std::string_view label,
                             std::string_view relative_path,
                             std::string_view content,
                             base::span<const std::string> canaries) {
  static constexpr size_t kSurroundingContextBytes = 30;

  for (const std::string& canary : canaries) {
    size_t pos = content.find(canary);
    if (pos != std::string::npos) {
      size_t start =
          pos < kSurroundingContextBytes ? 0 : pos - kSurroundingContextBytes;
      size_t end = std::min(content.size(),
                            pos + canary.size() + kSurroundingContextBytes);
      std::string partial_content_b64 =
          base::Base64Encode(content.substr(start, end - start));
      ADD_FAILURE() << "Found " << label << ": " << relative_path
                    << " containing " << canary << "\n"
                    << "  which had partial_content (base64 encoded): "
                    << partial_content_b64;
    }
  }
}

bool ShouldDumpLevelDbFile(const base::FilePath& path, int64_t file_size) {
  if (file_size <= 0) {
    return false;
  }
  uint64_t number = 0;
  leveldb::FileType file_type;
  if (!leveldb_chrome::ParseFileName(path.BaseName().AsUTF8Unsafe(), &number,
                                     &file_type)) {
    return false;
  }
  if (file_type == leveldb::kTableFile ||
      file_type == leveldb::kDescriptorFile) {
    return true;
  }
  if (file_type == leveldb::kLogFile) {
    return leveldb_chrome::PossiblyValidDB(path.DirName(),
                                           leveldb::Env::Default());
  }
  return false;
}

// Walks `root` in a single pass and verifies that no relative path, raw file
// content, or (when `check_leveldb_files` is true) LevelDB table/WAL/manifest
// dump contains any printable ASCII string in `canaries`. Uses
// `leveldb::DumpFile` rather than `leveldb_env::OpenDB` so post-shutdown scans
// remain read-only, do not post compaction tasks to a stopped `ThreadPool`, do
// not block on `LOCK` files, and work regardless of custom comparators.
void CheckDirectoryForCanaries(const base::FilePath& root,
                               base::span<const std::string> canaries,
                               bool check_leveldb_files,
                               bool strict_checking) {
  if (canaries.empty() || root.empty()) {
    return;
  }

  base::ScopedAllowBlockingForTesting allow_blocking;
  const std::string normalized_root =
      root.NormalizePathSeparatorsTo('/').AsUTF8Unsafe();
  base::FileEnumerator enumerator(
      root, /*recursive=*/true,
      base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = enumerator.Next(); !path.empty();
       path = enumerator.Next()) {
    const std::string normalized_path =
        path.NormalizePathSeparatorsTo('/').AsUTF8Unsafe();
    std::string_view relative_path = normalized_path;
    if (base::StartsWith(relative_path, normalized_root)) {
      relative_path.remove_prefix(normalized_root.size());
    }

    for (const std::string& canary : canaries) {
      if (relative_path.find(canary) != std::string_view::npos) {
        ADD_FAILURE() << "Found file name: " << relative_path << " containing "
                      << canary;
      }
    }

    if (enumerator.GetInfo().IsDirectory()) {
      continue;
    }

    // Ignore LevelDB LOCK files in strict checking mode; they hold no data and
    // may be locked on Windows.
    if (strict_checking &&
        path.BaseName().value() == FILE_PATH_LITERAL("LOCK")) {
      continue;
    }

    std::string content;
    if (base::ReadFileToString(path, &content)) {
      CheckContentForCanaries("file content", relative_path, content, canaries);
    } else if (strict_checking) {
      ADD_FAILURE() << "Could not read: " << relative_path;
    }

    if (check_leveldb_files &&
        ShouldDumpLevelDbFile(path, enumerator.GetInfo().GetSize())) {
      std::string dumped;
      StringWritableFile writable_file(&dumped);
      // Pass `/`-normalized `normalized_path` because `leveldb::DumpFile`'s
      // `GuessType` splits paths exclusively on `'/'`.
      leveldb::Status status = leveldb::DumpFile(
          leveldb::Env::Default(), normalized_path, &writable_file);
      if (status.ok()) {
        CheckContentForCanaries("leveldb dump", relative_path, dumped,
                                canaries);
      } else if (strict_checking) {
        ADD_FAILURE() << "Could not dump leveldb file: " << relative_path
                      << " - " << status.ToString();
      }
    }
  }
}

}  // namespace

HttpsRequestHandler::HttpsRequestHandler() = default;

HttpsRequestHandler::~HttpsRequestHandler() = default;

// static
std::string HttpsRequestHandler::GetHeaderValue(
    const net::test_server::HttpRequest& request,
    std::string_view header_name) {
  auto it = request.headers.find(header_name);
  if (it == request.headers.end()) {
    return std::string();
  }
  return std::string(base::TrimWhitespaceASCII(it->second, base::TRIM_ALL));
}

IsolatedModeBrowsingDataBrowserTestBase::
    IsolatedModeBrowsingDataBrowserTestBase() {
  feature_list_.InitWithFeatures(
      {kEnableEnterpriseIsolatedMode, kEnterpriseIsolatedModeMilestone2}, {});
}

IsolatedModeBrowsingDataBrowserTestBase::
    ~IsolatedModeBrowsingDataBrowserTestBase() = default;

void IsolatedModeBrowsingDataBrowserTestBase::SetUp() {
  std::vector<std::string> cert_hostnames = GetHttpsCertHostnames();
  if (!cert_hostnames.empty()) {
    https_server_.SetCertHostnames(std::move(cert_hostnames));
  }
  net::test_server::RegisterDefaultHandlers(&https_server_);
  request_handler_ = CreateHttpsRequestHandler();
  if (request_handler_) {
    // Safe because `request_handler_` is never reset and outlives
    // `https_server_`, whose destructor shuts down and joins its IO thread
    // first.
    https_server_.RegisterRequestHandler(
        base::BindRepeating(&HttpsRequestHandler::HandleRequest,
                            base::Unretained(request_handler_.get())));
  }
  ASSERT_TRUE(https_server_.InitializeAndListen());

  InProcessBrowserTest::SetUp();
}

void IsolatedModeBrowsingDataBrowserTestBase::SetUpOnMainThread() {
  InProcessBrowserTest::SetUpOnMainThread();

  base::ScopedAllowBlockingForTesting allow_blocking;
  ASSERT_TRUE(
      base::PathService::Get(chrome::DIR_DEFAULT_DOWNLOADS, &downloads_dir_));
  ASSERT_TRUE(isolated_temp_dir_.CreateUniqueTempDir());

  user_data_dir_ = g_browser_process->profile_manager()->user_data_dir();

  // Redirect browser-process `PathService::Get(base::DIR_TEMP, ...)` lookups
  // after browser startup into `isolated_temp_dir_` so they can be forensically
  // inspected independently of `user_data_dir_`. (Callers of
  // `base::GetTempDir()` / `base::CreateTemporaryFile()` and out-of-process
  // services read OS temp environment variables directly and are not covered by
  // this override.)
  temp_dir_override_ = std::make_unique<base::ScopedPathOverride>(
      base::DIR_TEMP, isolated_temp_dir_.GetPath(), /*is_absolute=*/true,
      /*create=*/false);

  ConfigureDownloadDirectory(browser()->GetProfile());

  base::FilePath test_data_dir;
  ASSERT_TRUE(base::PathService::Get(content::DIR_TEST_DATA, &test_data_dir));
  https_server_.ServeFilesFromDirectory(test_data_dir);

  host_resolver()->AddRule("*", "127.0.0.1");
  https_server_.StartAcceptingConnections();
}

void IsolatedModeBrowsingDataBrowserTestBase::TearDown() {
  if (https_server_.Started()) {
    EXPECT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
  }
  InProcessBrowserTest::TearDown();
  temp_dir_override_.reset();

  ScanForensicDirectories(post_shutdown_canaries_,
                          /*check_leveldb_files=*/true);
}

// static
content::WebContents*
IsolatedModeBrowsingDataBrowserTestBase::GetActiveWebContents(
    BrowserWindowInterface* browser) {
  CHECK(browser);
  return browser->GetTabStripModel()->GetActiveWebContents();
}

std::vector<std::string>
IsolatedModeBrowsingDataBrowserTestBase::GetHttpsCertHostnames() const {
  return {};
}

std::unique_ptr<HttpsRequestHandler>
IsolatedModeBrowsingDataBrowserTestBase::CreateHttpsRequestHandler() {
  return nullptr;
}

BrowserWindowInterface*
IsolatedModeBrowsingDataBrowserTestBase::CreateIsolatedModeBrowser() {
  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  CHECK(isolated_browser);
  Profile* isolated_profile = isolated_browser->GetProfile();
  CHECK(isolated_profile);
  EXPECT_TRUE(isolated_profile->IsOffTheRecord());
  EXPECT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());
  EXPECT_FALSE(isolated_profile->IsIncognitoProfile());
  ConfigureDownloadDirectory(isolated_profile);
  return isolated_browser;
}

void IsolatedModeBrowsingDataBrowserTestBase::CloseIsolatedBrowser(
    BrowserWindowInterface* isolated_browser) {
  ASSERT_NE(isolated_browser, nullptr);
  Profile* isolated_profile = isolated_browser->GetProfile();
  ASSERT_NE(isolated_profile, nullptr);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());
  base::WeakPtr<Profile> weak_isolated_profile = isolated_profile->GetWeakPtr();
  CloseBrowserSynchronously(isolated_browser);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !weak_isolated_profile; }));
}

void IsolatedModeBrowsingDataBrowserTestBase::
    CloseIsolatedBrowserAndVerifyClean(
        BrowserWindowInterface* isolated_browser,
        base::span<const std::string_view> canaries) {
  ASSERT_NE(isolated_browser, nullptr);
  const void* isolated_profile_address = isolated_browser->GetProfile();
  ASSERT_NE(isolated_profile_address, nullptr);

  Profile* regular_profile = browser()->GetProfile();
  ASSERT_NO_FATAL_FAILURE(CloseIsolatedBrowser(isolated_browser));

  // Verify complete OTR profile and renderer process teardown in memory.
  EXPECT_FALSE(regular_profile->HasAnyOffTheRecordProfile());
  for (content::RenderProcessHost::iterator iter(
           content::RenderProcessHost::AllHostsIterator());
       !iter.IsAtEnd(); iter.Advance()) {
    content::BrowserContext* browser_context =
        iter.GetCurrentValue()->GetBrowserContext();
    ASSERT_NE(browser_context, nullptr);
    ASSERT_NE(static_cast<const void*>(browser_context),
              isolated_profile_address);
    EXPECT_FALSE(Profile::FromBrowserContext(browser_context)
                     ->IsEnterpriseIsolatedModeProfile());
  }

  content::RunAllTasksUntilIdle();
  FlushDownloadTaskRunner();
  content::RunAllTasksUntilIdle();

  std::vector<std::string> current_canaries;
  current_canaries.reserve(canaries.size());
  for (std::string_view canary : canaries) {
    if (canary.empty()) {
      continue;
    }
    if (!std::ranges::contains(current_canaries, canary)) {
      current_canaries.emplace_back(canary);
    }
    if (!std::ranges::contains(post_shutdown_canaries_, canary)) {
      post_shutdown_canaries_.emplace_back(canary);
    }
  }
  ScanForensicDirectories(current_canaries, /*check_leveldb_files=*/false);
}

GURL IsolatedModeBrowsingDataBrowserTestBase::GetHttpsURL(
    std::string_view hostname,
    std::string_view relative_url) const {
  return https_server_.GetURL(hostname, relative_url);
}

void IsolatedModeBrowsingDataBrowserTestBase::ConfigureDownloadDirectory(
    Profile* profile) {
  DownloadPrefs::FromBrowserContext(profile)->SetDownloadPath(downloads_dir_);
  profile->GetPrefs()->SetBoolean(prefs::kPromptForDownload, false);
}

void IsolatedModeBrowsingDataBrowserTestBase::ScanForensicDirectories(
    base::span<const std::string> canaries,
    bool check_leveldb_files) const {
  if (canaries.empty()) {
    return;
  }

  base::ScopedAllowBlockingForTesting allow_blocking;

  // During live scans the regular profile is still actively reading and writing
  // files; even after `InProcessBrowserTest::TearDown()` finishes,
  // `ThreadPoolInstance::Shutdown()` does not join `CONTINUE_ON_SHUTDOWN` tasks
  // (and out-of-process helpers like `crashpad_handler` may still hold or clean
  // up files asynchronously). In `user_data_dir_`, regular-profile tasks can
  // hold non-`LOCK` files without read sharing on Windows or unlink transient
  // files mid-scan, so keep `strict_checking` disabled there.
  if (!user_data_dir_.empty()) {
    CheckDirectoryForCanaries(user_data_dir_, canaries, check_leveldb_files,
                              /*strict_checking=*/false);
  }
  if (!downloads_dir_.empty()) {
    CheckDirectoryForCanaries(downloads_dir_, canaries, check_leveldb_files,
                              /*strict_checking=*/true);
  }
  // `isolated_temp_dir_` overrides process-wide `base::DIR_TEMP` for the entire
  // browser process, so live or unjoined `CONTINUE_ON_SHUTDOWN` tasks may
  // similarly unlink transient temp files or leave non-regular entries (e.g.,
  // sockets) that `ReadFileToString()` cannot read.
  if (isolated_temp_dir_.IsValid()) {
    CheckDirectoryForCanaries(isolated_temp_dir_.GetPath(), canaries,
                              check_leveldb_files, /*strict_checking=*/false);
  }
}

}  // namespace enterprise_isolated_mode
