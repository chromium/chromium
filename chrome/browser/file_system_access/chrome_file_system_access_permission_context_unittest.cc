// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_system_access/chrome_file_system_access_permission_context.h"

#include <memory>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/task/current_thread.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/simple_test_clock.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/download/chrome_download_manager_delegate.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/file_system_access/file_system_access_features.h"
#include "chrome/browser/file_system_access/file_system_access_permission_request_manager.h"
#include "chrome/browser/permissions/permission_decision_auto_blocker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_decision_auto_blocker.h"
#include "components/permissions/permission_uma_util.h"
#include "components/permissions/permission_util.h"
#include "components/safe_browsing/buildflags.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/fullscreen_types.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/webui/webui_allowlist.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/apk_info.h"
#include "base/android/path_utils.h"
#else
#include "chrome/browser/permissions/one_time_permissions_tracker_observer.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#endif

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
// "nogncheck" is necessary here because GN doesn't properly handle the
// conditional statements in BUILD.gn files that import this file. See
// "gn help nogncheck" for more information.
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"  // nogncheck
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"  // nogncheck
#include "chrome/browser/policy/dm_token_utils.h"
#include "storage/browser/file_system/external_mount_points.h"
#endif

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "components/safe_browsing/content/common/file_type_policies/file_type_policies_test_util.h"
#endif

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
#include "chrome/browser/safe_browsing/download_protection/download_protection_service.h"
#include "chrome/browser/safe_browsing/services_delegate.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/test/base/testing_browser_process.h"
#include "content/public/browser/file_system_access_write_item.h"
#endif

using content::BrowserContext;
using content::PathInfo;
using content::PathType;
using content::WebContents;
using content::WebContentsTester;
using permissions::PermissionAction;
using PersistedGrantStatus =
    ChromeFileSystemAccessPermissionContext::PersistedGrantStatus;
using GrantType = ChromeFileSystemAccessPermissionContext::GrantType;
using HandleType = ChromeFileSystemAccessPermissionContext::HandleType;
using PersistedGrantType =
    ChromeFileSystemAccessPermissionContext::PersistedGrantType;
using AccessTrigger = ChromeFileSystemAccessPermissionContext::AccessTrigger;
using PermissionRequestOutcome =
    content::FileSystemAccessPermissionGrant::PermissionRequestOutcome;
using PermissionStatus =
    content::FileSystemAccessPermissionGrant::PermissionStatus;
using RestorePermissionPromptOutcome =
    ChromeFileSystemAccessPermissionContext::RestorePermissionPromptOutcome;
using SensitiveDirectoryResult =
    ChromeFileSystemAccessPermissionContext::SensitiveEntryResult;
using UserActivationState =
    content::FileSystemAccessPermissionGrant::UserActivationState;

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
using ContentAnalysisDelegate = enterprise_connectors::ContentAnalysisDelegate;
using FakeContentAnalysisDelegate =
    enterprise_connectors::test::FakeContentAnalysisDelegate;
using ContentAnalysisResponse = enterprise_connectors::ContentAnalysisResponse;
#endif

namespace {

enum class CreateSymbolicLinkResult {
  // The symbolic link creation failed because the platform does not support it.
  // On Windows, that may be due to the lack of the required privilege.
  kUnsupported = -1,

  // The symbolic link creation failed.
  kFailed,

  // The symbolic link was created successfully.
  kSucceeded,
};

// Observes `grant`'s permission status and destroys itself when it changes.
class SelfDestructingPermissionGrantObserver
    : content::FileSystemAccessPermissionGrant::Observer {
 public:
  static base::WeakPtr<SelfDestructingPermissionGrantObserver> Create(
      scoped_refptr<content::FileSystemAccessPermissionGrant> grant) {
    SelfDestructingPermissionGrantObserver* observer =
        new SelfDestructingPermissionGrantObserver(std::move(grant));
    return observer->weak_factory_.GetWeakPtr();
  }

  ~SelfDestructingPermissionGrantObserver() override {
    grant_->RemoveObserver(this);
  }

  scoped_refptr<content::FileSystemAccessPermissionGrant>& grant() {
    return grant_;
  }

 private:
  explicit SelfDestructingPermissionGrantObserver(
      scoped_refptr<content::FileSystemAccessPermissionGrant> grant)
      : grant_(std::move(grant)) {
    grant_->AddObserver(this);
  }

  // FileSystemAccessPermissionGrant::Observer override.
  void OnPermissionStatusChanged() override { self.reset(); }

  std::unique_ptr<SelfDestructingPermissionGrantObserver> self{this};
  scoped_refptr<content::FileSystemAccessPermissionGrant> grant_;

  base::WeakPtrFactory<SelfDestructingPermissionGrantObserver> weak_factory_{
      this};
};

// Observes `grant`'s permission status and runs `callback` the first time it
// changes.
class CallbackPermissionGrantObserver
    : public content::FileSystemAccessPermissionGrant::Observer {
 public:
  CallbackPermissionGrantObserver(
      scoped_refptr<content::FileSystemAccessPermissionGrant> grant,
      base::OnceClosure callback)
      : grant_(std::move(grant)), callback_(std::move(callback)) {
    grant_->AddObserver(this);
  }

  ~CallbackPermissionGrantObserver() override { grant_->RemoveObserver(this); }

 private:
  // FileSystemAccessPermissionGrant::Observer override.
  void OnPermissionStatusChanged() override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

  scoped_refptr<content::FileSystemAccessPermissionGrant> grant_;
  base::OnceClosure callback_;
};

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
constexpr char kDummyDmToken[] = "dm_token";

void EnableEnterpriseAnalysis(Profile* profile, bool fail_closed = false) {
  std::string policy_value = base::StrCat({
      R"(
    {
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["dlp"]
          }
        ],
        "block_until_verdict": 1)",
      fail_closed ? R"(, "default_action": "block")" : "",
      R"(
    })"});
  enterprise_connectors::test::SetAnalysisConnector(
      profile->GetPrefs(), enterprise_connectors::FILE_ATTACHED, policy_value);
  enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();
  policy::SetDMTokenForTesting(
      policy::DMToken::CreateValidToken(kDummyDmToken));
}

bool CreateNonEmptyFile(const base::FilePath& path) {
  return base::WriteFile(path, "data");
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

#if BUILDFLAG(IS_WIN)
CreateSymbolicLinkResult CreateWinSymbolicLink(const base::FilePath& target,
                                               const base::FilePath& symlink,
                                               bool is_directory) {
  // Creating symbolic links on Windows requires Administrator privileges.
  // However, recent versions of Windows introduced the
  // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE flag, which allows the
  // creation of symbolic links by processes with lower privileges, provided
  // that Developer Mode is enabled.
  DWORD flags = is_directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;

  if (!::CreateSymbolicLink(
          symlink.value().c_str(), target.value().c_str(),
          flags | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
    // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE works only if Developer Mode
    // is enabled.
    if (::GetLastError() == ERROR_PRIVILEGE_NOT_HELD) {
      return CreateSymbolicLinkResult::kUnsupported;
    }
    return CreateSymbolicLinkResult::kFailed;
  }

  return CreateSymbolicLinkResult::kSucceeded;
}
#endif  // BUILDFLAG(IS_WIN)

CreateSymbolicLinkResult CreateSymbolicLinkForTesting(
    const base::FilePath& target,
    const base::FilePath& symlink) {
#if BUILDFLAG(IS_WIN)
  return CreateWinSymbolicLink(target, symlink, /*is_directory=*/true);
#else
  if (!base::CreateSymbolicLink(target, symlink)) {
    return CreateSymbolicLinkResult::kFailed;
  }
  return CreateSymbolicLinkResult::kSucceeded;
#endif  // BUILDFLAG(IS_WIN)
}

}  // namespace

class TestFileSystemAccessPermissionContext
    : public ChromeFileSystemAccessPermissionContext {
 public:
  explicit TestFileSystemAccessPermissionContext(
      content::BrowserContext* context,
      const base::Clock* clock)
      : ChromeFileSystemAccessPermissionContext(context, clock) {}
  ~TestFileSystemAccessPermissionContext() override = default;

 private:
  base::WeakPtrFactory<TestFileSystemAccessPermissionContext> weak_factory_{
      this};
};

class ChromeFileSystemAccessPermissionContextTest : public testing::Test {
 public:
  class ScopedHomeDirOverride {
   public:
    explicit ScopedHomeDirOverride(
        base::AutoReset<std::optional<base::FilePath>> profile_path_override)
        : profile_path_override_(std::move(profile_path_override)) {}

    explicit ScopedHomeDirOverride(base::FilePath home_dir,
                                   bool should_skip_check = false) {
      if (should_skip_check) {
        home_dir_override_.emplace(base::DIR_HOME, std::move(home_dir),
                                   /*should_skip_check=*/true);
      } else {
        home_dir_override_.emplace(base::DIR_HOME, std::move(home_dir),
                                   /*is_absolute=*/true,
                                   /*create=*/true);
      }
    }

   private:
    std::optional<base::AutoReset<std::optional<base::FilePath>>>
        profile_path_override_;
    std::optional<base::ScopedPathOverride> home_dir_override_;
  };

  ChromeFileSystemAccessPermissionContextTest() {
// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if BUILDFLAG(IS_ANDROID)
    scoped_feature_list_.InitWithFeatures(
        {}, {features::kFileSystemAccessPersistentPermissions});
#else
    scoped_feature_list_.InitWithFeatures(
        {features::kFileSystemAccessPersistentPermissions}, {});
#endif
  }
  void SetUp() override {
    // Create a scoped directory under %TEMP% instead of using
    // `base::ScopedTempDir::CreateUniqueTempDir`.
    // `base::ScopedTempDir::CreateUniqueTempDir` creates a path under
    // %ProgramFiles% on Windows when running as Admin, which is a blocked path
    // (`kBlockedPaths`). This can fail some of the tests.
    ASSERT_TRUE(
        temp_dir_.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));

    // Normalize the file path since the blocklist checks normalizes file paths
    // before running its checks.
    base::FilePath normalized_temp_dir;
    base::NormalizeFilePath(temp_dir_.Take(), &normalized_temp_dir);
    ASSERT_TRUE(temp_dir_.Set(normalized_temp_dir));

    // We create a custom user data directory and place the the testing profile
    // directory inside of it. This simulates a non-default --user-data-dir.
    // Without this step, the testing profile directory is placed directly in
    // the test's temp dir, but we need it to be nested one more level from
    // there to simulate a real environment.
    base::FilePath user_data_dir =
        base::CreateUniqueTempDirectoryScopedToTest();
    base::FilePath profile_dir;
    base::CreateTemporaryDirInDir(user_data_dir, {}, &profile_dir);
    profile_ = TestingProfile::Builder().SetPath(profile_dir).Build();

    DownloadCoreServiceFactory::GetForBrowserContext(profile())
        ->SetDownloadManagerDelegateForTesting(
            std::make_unique<ChromeDownloadManagerDelegate>(profile()));

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab_);
    ON_CALL(tab_, GetContents()).WillByDefault(testing::Return(web_contents()));
    permission_request_manager_ =
        std::make_unique<FileSystemAccessPermissionRequestManager>(tab_);
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(kTestOrigin.GetURL());

    FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
        ->set_auto_response_for_test(PermissionAction::DISMISSED);
    permission_context_ =
        std::make_unique<TestFileSystemAccessPermissionContext>(
            browser_context(), task_environment_.GetMockClock());
#if !BUILDFLAG(IS_ANDROID)
    web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());
#endif
  }

  void TearDown() override {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
    enterprise_connectors::test::ClearAnalysisConnector(
        profile()->GetPrefs(), enterprise_connectors::FILE_ATTACHED);
#endif
    task_environment_.RunUntilIdle();
    ASSERT_TRUE(temp_dir_.Delete());
    permission_request_manager_.reset();
    web_contents_.reset();
  }

  SensitiveDirectoryResult ConfirmSensitiveEntryAccessSync(
      ChromeFileSystemAccessPermissionContext* context,
      const PathInfo& path_info,
      HandleType handle_type,
      AccessTrigger access_trigger) {
    base::test::TestFuture<
        ChromeFileSystemAccessPermissionContext::SensitiveEntryResult>
        future;
    permission_context_->ConfirmSensitiveEntryAccess(
        kTestOrigin, path_info, handle_type, access_trigger,
        content::GlobalRenderFrameHostId(), future.GetCallback());
    return future.Get();
  }

  // Shorthand for `ConfirmSensitiveEntryAccessSync()` with some common
  // arguments.
  SensitiveDirectoryResult GetOpenResult(const base::FilePath& path,
                                         HandleType handle_type) {
    base::test::TestFuture<
        ChromeFileSystemAccessPermissionContext::SensitiveEntryResult>
        future;
    permission_context_->ConfirmSensitiveEntryAccess(
        kTestOrigin, PathInfo(path), handle_type, AccessTrigger::kOpen,
        content::GlobalRenderFrameHostId(), future.GetCallback());
    return future.Get();
  }

  bool IsOpenAllowed(const base::FilePath& path, HandleType handle_type) {
    return GetOpenResult(path, handle_type) ==
           SensitiveDirectoryResult::kAllowed;
  }

  bool IsOpenAbort(const base::FilePath& path, HandleType handle_type) {
    return GetOpenResult(path, handle_type) == SensitiveDirectoryResult::kAbort;
  }

  void SetDefaultContentSettingValue(ContentSettingsType type,
                                     ContentSetting value) {
    HostContentSettingsMap* content_settings =
        HostContentSettingsMapFactory::GetForProfile(profile_.get());
    content_settings->SetDefaultContentSetting(type, value);
  }

  void SetContentSettingValueForOrigin(url::Origin origin,
                                       ContentSettingsType type,
                                       ContentSetting value) {
    HostContentSettingsMap* content_settings =
        HostContentSettingsMapFactory::GetForProfile(profile_.get());
    content_settings->SetContentSettingDefaultScope(
        origin.GetURL(), origin.GetURL(), type, value);
  }

  // Triggers the Restore permission prompt from two dormant grants
  // (`kTestPathInfo` and `kTestPathInfo2`). Note that the scoped references to
  // active grants are gone after this call, and the active grants may not exist
  // in permission context.
  PermissionRequestOutcome TriggerRestorePermissionPromptAfterBeingBackgrounded(
      const url::Origin& origin) {
    base::HistogramTester histograms;
    auto grant1 = permission_context()->GetReadPermissionGrant(
        kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
    auto grant2 = permission_context()->GetReadPermissionGrant(
        kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kOpen);
    EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
    EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

    // Dormant grants exist after tabs are backgrounded for the amount of time
    // specified by the extended permissions policy, and the corresponding
    // histogram is recorded.
    permission_context()->OnAllTabsInBackgroundTimerExpired(
        kTestOrigin,
        OneTimePermissionsTrackerObserver::BackgroundExpiryType::kLongTimeout);
    histograms.ExpectBucketCount(
        permissions::PermissionUmaUtil::GetOneTimePermissionEventHistogram(
            ContentSettingsType::FILE_SYSTEM_WRITE_GUARD),
        static_cast<base::HistogramBase::Sample32>(
            permissions::OneTimePermissionEvent::EXPIRED_IN_BACKGROUND),
        1);
    EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);
    EXPECT_EQ(grant2->GetStatus(), PermissionStatus::ASK);

    // The Restore Permission prompt is triggered by calling
    // `requestPermission()` on the handle of an existing dormant grant.
    base::test::TestFuture<PermissionRequestOutcome> future;
    grant1->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                              future.GetCallback());
    auto result = future.Get();
    if (result == PermissionRequestOutcome::kGrantedByRestorePrompt) {
      histograms.ExpectBucketCount(
          "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
          RestorePermissionPromptOutcome::kAllowed, 1);
      EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
      EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);
#if BUILDFLAG(IS_ANDROID)
    } else if (result == PermissionRequestOutcome::kUserGranted) {
      // Android does not support persistent permissions and requests again.
      // TODO(crbug.com/40101963): Remove when android persisted permissions are
      // implemented.
      EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
      EXPECT_EQ(grant2->GetStatus(), PermissionStatus::ASK);
#endif
    } else {
      EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);
      EXPECT_EQ(grant2->GetStatus(), PermissionStatus::ASK);
    }
    return result;
  }

  ChromeFileSystemAccessPermissionContext* permission_context() {
    return permission_context_.get();
  }

  BrowserContext* browser_context() { return profile_.get(); }
  TestingProfile* profile() { return profile_.get(); }
  WebContents* web_contents() { return web_contents_.get(); }

  int process_id() {
    return web_contents()
        ->GetPrimaryMainFrame()
        ->GetProcess()
        ->GetDeprecatedID();
  }

  content::GlobalRenderFrameHostId frame_id() {
    return content::GlobalRenderFrameHostId(
        process_id(), web_contents()->GetPrimaryMainFrame()->GetRoutingID());
  }

  base::Time Now() const { return task_environment_.GetMockClock()->Now(); }
  void Advance(base::TimeDelta delta) { task_environment_.AdvanceClock(delta); }

  // Overrides the home directory. Prefer to use this over a
  // `base::ScopedPathOverride` of base::DIR_HOME.
  ScopedHomeDirOverride OverrideHomeDir(const base::FilePath& home_dir,
                                        bool should_skip_check = false) {
#if BUILDFLAG(IS_CHROMEOS)
    // ChromeOS has special logic to handle the base::DIR_HOME path key.
    return ScopedHomeDirOverride(
        permission_context_->OverrideProfilePathForTesting(home_dir));
#else
    return ScopedHomeDirOverride(home_dir, should_skip_check);
#endif
  }

 protected:
  static constexpr char kPermissionIsDirectoryKey[] = "is-directory";
  static constexpr char kPermissionWritableKey[] = "writable";
  static constexpr char kPermissionReadableKey[] = "readable";
  static constexpr char kDeprecatedPermissionLastUsedTimeKey[] = "time";
  const url::Origin kTestOrigin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin kTestOrigin2 =
      url::Origin::Create(GURL("https://test.com"));
  const url::Origin kPdfOrigin = url::Origin::Create(
      GURL("chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/index.html"));
  const std::string kTestStartingDirectoryId = "test_id";
  const PathInfo kTestPathInfo = PathInfo(FILE_PATH_LITERAL("/foo/bar"));
  const PathInfo kTestPathInfo2 = PathInfo(FILE_PATH_LITERAL("/baz/"));
  const url::Origin kChromeOrigin = url::Origin::Create(GURL("chrome://test"));

  // Resets the block path rules and waits for the initialization to complete.
  void ResetBlockPath() {
    permission_context_->ResetBlockPathsForTesting();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return permission_context_->GetBlockPathRulesStatusForTesting() ==
             ChromeFileSystemAccessPermissionContext::BlockPathRulesStatus::
                 kInitialized;
    }));
  }

  std::unique_ptr<content::WebContents> CreateGuestWebContents(
      const GURL& url) {
    const content::StoragePartitionConfig kGuestConfig =
        content::StoragePartitionConfig::Create(
            profile(), "test_partition", "guest_partition", /*in_memory=*/true);
    scoped_refptr<content::SiteInstance> guest_instance =
        content::SiteInstance::CreateForGuest(profile(), kGuestConfig);
    std::unique_ptr<content::WebContents> guest_contents =
        content::WebContentsTester::CreateTestWebContents(profile(),
                                                          guest_instance);
    content::WebContentsTester::For(guest_contents.get())
        ->NavigateAndCommit(url);
    return guest_contents;
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir temp_dir_;
  base::ScopedTempDir profile_dir_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<WebContents> web_contents_;
  tabs::MockTabInterface tab_;
  std::unique_ptr<FileSystemAccessPermissionRequestManager>
      permission_request_manager_;
  // `permission_context_` must be declared after `profile_` (and
  // `web_contents_`) so that it is destroyed BEFORE them. The base class
  // `ObjectPermissionContextBase` holds a raw pointer to
  // `HostContentSettingsMap` (owned by `profile_`) and accesses it during
  // destruction, so the profile must outlive the context.
  std::unique_ptr<ChromeFileSystemAccessPermissionContext> permission_context_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ChromeFileSystemAccessPermissionContextNoPersistenceTest
    : public ChromeFileSystemAccessPermissionContextTest {
 public:
  ChromeFileSystemAccessPermissionContextNoPersistenceTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kFileSystemAccessPersistentPermissions);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest
    : public ChromeFileSystemAccessPermissionContextTest {
 public:
  ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kFileSystemAccessSymbolicLinkCheck);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest
    : public ChromeFileSystemAccessPermissionContextTest {
 public:
  ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kFileSystemAccessSymbolicLinkCheck);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CanShowFilePicker_BlocksGuestViews) {
  // 1. Test HTTPS Guest (should be blocked)
  {
    std::unique_ptr<content::WebContents> guest =
        CreateGuestWebContents(GURL("https://example.com/"));
    EXPECT_FALSE(permission_context()
                     ->CanShowFilePicker(guest->GetPrimaryMainFrame())
                     .has_value());
  }

  // 2. Test about:blank Guest (should be blocked)
  {
    std::unique_ptr<content::WebContents> guest =
        CreateGuestWebContents(GURL("about:blank"));
    EXPECT_FALSE(permission_context()
                     ->CanShowFilePicker(guest->GetPrimaryMainFrame())
                     .has_value());
  }
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_NoSpecialPath) {
  const PathInfo kTestPathInfo(FILE_PATH_LITERAL(
#if defined(FILE_PATH_USES_DRIVE_LETTERS)
      "c:\\foo\\bar"
#else
      "/foo/bar"
#endif
      ));

  // Paths outside of any special directories should be allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(permission_context(), kTestPathInfo,
                                      HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(), kTestPathInfo,
                                            HandleType::kDirectory,
                                            AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  // External (relative) paths should also be allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(PathType::kExternal,
                         base::FilePath(FILE_PATH_LITERAL("foo/bar"))),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  // Paths outside of any special directories with no user action should be
  // allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(), kTestPathInfo,
                                            HandleType::kDirectory,
                                            AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(), kTestPathInfo,
                                            HandleType::kDirectory,
                                            AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAllowed);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_DontBlockAllChildren) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // The Home directory itself should not be allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // The parent of the Home directory should also not be allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(temp_dir_.GetPath()),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // Paths inside of the Home directory should be allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII("foo")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII("foo")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_BlockAllChildren) {
  base::FilePath app_dir = temp_dir_.GetPath().AppendASCII("app");
  base::ScopedPathOverride app_override(base::DIR_EXE, app_dir, true, true);

  // The App directory itself should not be allowed.
  EXPECT_TRUE(IsOpenAbort(app_dir, HandleType::kDirectory));
  // The parent of App directory should also not be allowed.
  EXPECT_TRUE(IsOpenAbort(temp_dir_.GetPath(), HandleType::kDirectory));
  // Paths inside of the App directory should also not be allowed.
  EXPECT_TRUE(IsOpenAbort(app_dir.AppendASCII("foo"), HandleType::kFile));
  EXPECT_TRUE(IsOpenAbort(app_dir.AppendASCII("foo"), HandleType::kDirectory));

#if BUILDFLAG(IS_ANDROID)
  base::FilePath app_data_dir = temp_dir_.GetPath().AppendASCII("app_data");
  base::ScopedPathOverride app_data_override(base::DIR_ANDROID_APP_DATA,
                                             app_data_dir, true, true);
  ResetBlockPath();

  // The android app data directory, its parent and paths inside should not be
  // allowed.
  EXPECT_TRUE(IsOpenAbort(app_data_dir, HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(temp_dir_.GetPath(), HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(app_data_dir.AppendASCII("foo"), HandleType::kFile));
  EXPECT_TRUE(
      IsOpenAbort(app_data_dir.AppendASCII("foo"), HandleType::kDirectory));
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  base::FilePath cache_dir = temp_dir_.GetPath().AppendASCII("cache");
  base::ScopedPathOverride cache_override(base::DIR_CACHE, cache_dir, true,
                                          true);
  ResetBlockPath();
  // The cache directory, its parent and paths inside should not be
  // allowed.
  EXPECT_TRUE(IsOpenAbort(cache_dir, HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(temp_dir_.GetPath(), HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(cache_dir.AppendASCII("foo"), HandleType::kFile));
  EXPECT_TRUE(
      IsOpenAbort(cache_dir.AppendASCII("foo"), HandleType::kDirectory));
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_ANDROID)
}

// ~/.cache should be blocked on all platforms even when base::DIR_CACHE points
// elsewhere (macOS NSCachesDirectory, custom $XDG_CACHE_HOME on Linux/ChromeOS,
// Android app cache) or does not exist (Windows).
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_HomeCacheBlockedOnAllPlatforms) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  base::FilePath xdg_cache_dir = temp_dir_.GetPath().AppendASCII("xdg_cache");
  base::ScopedPathOverride cache_override(base::DIR_CACHE, xdg_cache_dir, true,
                                          true);
#endif
  ResetBlockPath();

  base::FilePath home_cache_dir = home_dir.AppendASCII(".cache");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_cache_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_cache_dir),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_cache_dir.AppendASCII("pre-commit")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_cache_dir.AppendASCII("pre-commit")
                             .AppendASCII("sitecustomize.py")),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  // Custom $XDG_CACHE_HOME / Android cache directory remains blocked too.
  EXPECT_TRUE(IsOpenAbort(xdg_cache_dir, HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(xdg_cache_dir.AppendASCII("foo"), HandleType::kFile));
#endif

  // Sibling directories inside DIR_HOME remain allowed.
  EXPECT_TRUE(
      IsOpenAllowed(home_dir.AppendASCII("allowed"), HandleType::kDirectory));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_BlockChildrenNested) {
  base::FilePath user_data_dir = temp_dir_.GetPath().AppendASCII("user");
  base::ScopedPathOverride user_data_override(chrome::DIR_USER_DATA,
                                              user_data_dir, true, true);
  {
    base::FilePath download_dir = user_data_dir.AppendASCII("downloads");
    base::ScopedPathOverride download_override(chrome::DIR_DEFAULT_DOWNLOADS,
                                               download_dir, true, true);
    ResetBlockPath();

    // The User Data directory itself should not be allowed.
    EXPECT_FALSE(IsOpenAllowed(user_data_dir, HandleType::kDirectory));
    // The parent of the User Data directory should also not be allowed.
    EXPECT_FALSE(IsOpenAllowed(temp_dir_.GetPath(), HandleType::kDirectory));
    // The nested Download directory itself should not be allowed.
    EXPECT_FALSE(IsOpenAllowed(download_dir, HandleType::kDirectory));
    // The paths inside of the nested Download directory should be allowed.
    EXPECT_TRUE(
        IsOpenAllowed(download_dir.AppendASCII("foo"), HandleType::kFile));
    EXPECT_TRUE(
        IsOpenAllowed(download_dir.AppendASCII("foo"), HandleType::kDirectory));
  }

  // The profile directory is the home directory on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  // The profile directory, its children, and its direct parent should all be
  // blocked. Note that this may not match USER_DATA_DIR if the --user-data-dir
  // override is used.
  {
    base::FilePath profile_path;
    base::NormalizeFilePath(profile()->GetPath(), &profile_path);
    base::FilePath download_dir = profile_path.AppendASCII("downloads");
    base::ScopedPathOverride download_override(chrome::DIR_DEFAULT_DOWNLOADS,
                                               download_dir, true, true);
    ResetBlockPath();

    EXPECT_FALSE(IsOpenAllowed(profile_path, HandleType::kDirectory));
    EXPECT_FALSE(
        IsOpenAllowed(profile_path.AppendASCII("foo"), HandleType::kFile));
    EXPECT_FALSE(IsOpenAllowed(profile_path.DirName(), HandleType::kDirectory));
    // The paths inside of the nested Download directory should be allowed.
    EXPECT_TRUE(
        IsOpenAllowed(download_dir.AppendASCII("foo"), HandleType::kFile));
    EXPECT_TRUE(
        IsOpenAllowed(download_dir.AppendASCII("foo"), HandleType::kDirectory));
  }
#endif

#if BUILDFLAG(IS_WIN)
  // `DIR_IE_INTERNET_CACHE` is an example of a directory where nested
  // directories are blocked, but nested files should be allowed.
  base::FilePath internet_cache = user_data_dir.AppendASCII("INetCache");
  base::ScopedPathOverride internet_cache_override(base::DIR_IE_INTERNET_CACHE,
                                                   internet_cache, true, true);
  ResetBlockPath();

  // The nested INetCache directory itself should not be allowed.
  EXPECT_FALSE(IsOpenAllowed(internet_cache, HandleType::kDirectory));
  // Files inside of the nested INetCache directory should be allowed.
  EXPECT_TRUE(
      IsOpenAllowed(internet_cache.AppendASCII("foo"), HandleType::kFile));
  // The directories should be blocked.
  EXPECT_FALSE(
      IsOpenAllowed(internet_cache.AppendASCII("foo"), HandleType::kDirectory));
#endif
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_UseProfilePathAsDirHome) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");

  // Setting `temp_dir_` as DIR_EXE will block all children by default in
  // `temp_dir_` unless another rule is specifies otherwise for a child.
  base::ScopedPathOverride app_override(base::DIR_EXE, temp_dir_.GetPath(),
                                        true, true);
  base::ScopedPathOverride home_override(base::DIR_HOME, home_dir, true, true);

  // `base::DIR_HOME` and paths inside of it should not be allowed.
  EXPECT_FALSE(IsOpenAllowed(home_dir, HandleType::kDirectory));
  EXPECT_FALSE(
      IsOpenAllowed(home_dir.AppendASCII("foo"), HandleType::kDirectory));
  EXPECT_FALSE(IsOpenAllowed(home_dir.AppendASCII("foo"), HandleType::kFile));

  base::FilePath profile_path;
  base::NormalizeFilePath(profile()->GetPath(), &profile_path);

  // On ChromeOs, the profile directory should act as the home directory where
  // it is blocked but not its children.
  EXPECT_FALSE(IsOpenAllowed(profile_path, HandleType::kDirectory));
  EXPECT_TRUE(
      IsOpenAllowed(profile_path.AppendASCII("foo"), HandleType::kDirectory));
  EXPECT_TRUE(
      IsOpenAllowed(profile_path.AppendASCII("foo"), HandleType::kFile));
}
#endif

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_RelativePathBlock) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // ~/.ssh should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".ssh")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // And anything inside ~/.ssh should also be blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII(".ssh/id_rsa")),
          HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
}

// Tests that Vim startup directories and files under `base::DIR_HOME` are
// blocked across access triggers, while unrelated children of `base::DIR_HOME`
// remain allowed.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_VimStartupPathsBlocked) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  for (const char* dir_name : {".vim", "vimfiles"}) {
    base::FilePath vim_dir = home_dir.AppendASCII(dir_name);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vim_dir),
                  HandleType::kDirectory, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vim_dir),
                  HandleType::kDirectory, AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vim_dir),
                  HandleType::kDirectory, AccessTrigger::kDragAndDrop),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vim_dir),
                  HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vim_dir),
                  HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);

    // Descendants such as vimrc, gvimrc, and plugin scripts inside ~/.vim or
    // ~/vimfiles must also be blocked across read and write triggers.
    for (const base::FilePath& child_file :
         {vim_dir.AppendASCII("vimrc"), vim_dir.AppendASCII("gvimrc"),
          vim_dir.AppendASCII("plugin").AppendASCII("init.vim")}) {
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAbort);
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kSave),
                SensitiveDirectoryResult::kAbort);
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kProgrammaticRead),
                SensitiveDirectoryResult::kAbort);
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kProgrammaticWrite),
                SensitiveDirectoryResult::kAbort);
    }
  }

  // Top-level Vim startup files in `base::DIR_HOME` must be blocked across
  // triggers.
  for (const char* file_name :
       {".vimrc", "_vimrc", ".gvimrc", "_gvimrc", ".exrc", "_exrc"}) {
    base::FilePath startup_file = home_dir.AppendASCII(file_name);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(startup_file),
                  HandleType::kFile, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(startup_file),
                  HandleType::kFile, AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(startup_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(startup_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
  }

  // Unrelated children of `base::DIR_HOME` remain allowed.
  base::FilePath project_dir = home_dir.AppendASCII("project");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(project_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(project_dir),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(project_dir.AppendASCII("notes.txt")),
          HandleType::kFile, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(project_dir.AppendASCII("vimrc")),
          HandleType::kFile, AccessTrigger::kProgrammaticWrite),
      SensitiveDirectoryResult::kAllowed);
}

// Tests that sensitive-path blocklist matching handles case-variant file and
// directory names (e.g., `_VIMRC` or `VIMFILES` on case-insensitive
// filesystems).
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_CaseInsensitivePathBlock) {
  base::FilePath parent_dir = temp_dir_.GetPath().AppendASCII("parent");
  base::FilePath home_dir = parent_dir.AppendASCII("home");
  ScopedHomeDirOverride home_override =
      OverrideHomeDir(home_dir, /*should_skip_check=*/true);

  // Case-variant top-level Vim startup files under `base::DIR_HOME` must be
  // blocked across triggers.
  base::FilePath upper_vimrc = home_dir.AppendASCII("_VIMRC");
  for (AccessTrigger trigger :
       {AccessTrigger::kOpen, AccessTrigger::kSave,
        AccessTrigger::kProgrammaticRead, AccessTrigger::kProgrammaticWrite}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(upper_vimrc),
                  HandleType::kFile, trigger),
              SensitiveDirectoryResult::kAbort);
  }
  for (const char* file_name : {"_Vimrc", "_GVIMRC", "_EXRC"}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(home_dir.AppendASCII(file_name)), HandleType::kFile,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
  }

  // Case-variant blocked directories under `base::DIR_HOME` and their
  // descendants must also be blocked.
  for (const char* dir_name : {"VIMFILES", "VimFiles"}) {
    base::FilePath blocked_dir = home_dir.AppendASCII(dir_name);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(blocked_dir),
                  HandleType::kDirectory, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(
        ConfirmSensitiveEntryAccessSync(
            permission_context(),
            PathInfo(blocked_dir.AppendASCII("plugin").AppendASCII("init.vim")),
            HandleType::kFile, AccessTrigger::kSave),
        SensitiveDirectoryResult::kAbort);
  }

  // A strict parent of a blocked path accessed with different casing must
  // also be blocked.
  base::FilePath upper_parent_dir = temp_dir_.GetPath().AppendASCII("PARENT");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(upper_parent_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Case-variant `base::DIR_HOME` ancestor components must preserve
  // `kDontBlockChildren` on `base::DIR_HOME`, `kBlockAllChildren` on its
  // blocked children/dotfiles, and `kBlockWrite` on nested suffix rules.
  base::FilePath upper_home_dir = parent_dir.AppendASCII("HOME");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(upper_home_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(upper_home_dir.AppendASCII("_vimrc")),
          HandleType::kFile, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(upper_home_dir.AppendASCII(".claude").AppendASCII(
                    "settings.json")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  base::FilePath git_hook_in_upper_home =
      upper_home_dir.AppendASCII("project")
          .AppendASCII(".git")
          .AppendASCII("hooks")
          .AppendASCII("pre-commit");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_hook_in_upper_home),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_hook_in_upper_home),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(upper_home_dir.AppendASCII("project").AppendASCII(
                    "notes.txt")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAllowed);
}

// Tests that hidden dot-files and dot-directories directly under
// `base::DIR_HOME` (and their descendants) are blocked across access triggers,
// while dotfiles inside non-dot subdirectories of `base::DIR_HOME` remain
// allowed.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_HomeDotFilesBlocked) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // Hidden dot-directories under `base::DIR_HOME` (including AI coding agent
  // config directories and unlisted dot-directories) and their descendants must
  // be blocked across all triggers.
  for (const char* dir_name :
       {".aws", ".cargo", ".claude", ".codeium", ".codex", ".continue",
        ".copilot", ".cursor", ".emacs.d", ".gemini", ".kube", ".local"}) {
    base::FilePath dot_dir = home_dir.AppendASCII(dir_name);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_dir),
                  HandleType::kDirectory, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_dir),
                  HandleType::kDirectory, AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_dir),
                  HandleType::kDirectory, AccessTrigger::kDragAndDrop),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_dir),
                  HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_dir),
                  HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);

    base::FilePath nested_file =
        dot_dir.AppendASCII("subdir").AppendASCII("settings.json");
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(nested_file),
                  HandleType::kFile, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(nested_file),
                  HandleType::kFile, AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(nested_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(nested_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
  }

  // Hidden dot-files directly under `base::DIR_HOME` must be blocked.
  for (const char* file_name :
       {".aider.conf.yml", ".claude.json", ".emacs", ".gdbinit", ".lldbinit",
        ".netrc", ".tmux.conf"}) {
    base::FilePath dot_file = home_dir.AppendASCII(file_name);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_file), HandleType::kFile,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_file), HandleType::kFile,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_file), HandleType::kFile,
                  AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dot_file), HandleType::kFile,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
  }

  // Non-dot subdirectories under `base::DIR_HOME` and project-level dotfiles
  // inside them remain allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("notes.txt")),
          HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);
  base::FilePath project_dir = home_dir.AppendASCII("project");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(project_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  for (const char* project_dotfile :
       {".clang-format", ".eslintrc.json", ".gitignore"}) {
    base::FilePath file_path = project_dir.AppendASCII(project_dotfile);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(file_path), HandleType::kFile,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(file_path), HandleType::kFile,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(file_path), HandleType::kFile,
                  AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(file_path), HandleType::kFile,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAllowed);
  }
  base::FilePath project_dot_dir = project_dir.AppendASCII(".claude");
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(project_dot_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(project_dot_dir.AppendASCII("settings.json")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAllowed);
}

// Tests that disabling `features::kFileSystemAccessBlockHomeDotFiles` falls
// back to the explicit `kBlockPaths` rules under `base::DIR_HOME`.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_HomeDotFilesFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kFileSystemAccessBlockHomeDotFiles);

  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // Explicitly blocklisted paths under `base::DIR_HOME` remain blocked,
  // including case-variant names and descendants.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".ssh")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_dir.AppendASCII(".SSH").AppendASCII("id_rsa")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".bashrc")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".BASHRC")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".vim")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".VIMRC")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII(".fontconfig")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII(".fonts")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
#endif

  // Unlisted dot-entries under `base::DIR_HOME` are allowed when the feature is
  // disabled.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_dir.AppendASCII(".unlisted_dotfile")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_dir.AppendASCII(".unlisted_dotdir")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(
              home_dir.AppendASCII(".unlisted_dotdir").AppendASCII("file.txt")),
          HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_ExplicitPathBlock) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_MAC)
  // /dev should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(FILE_PATH_LITERAL("/dev")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // As well as children of /dev.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(FILE_PATH_LITERAL("/dev/foo")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(FILE_PATH_LITERAL("/dev/foo")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // Even if the user action is none, a blocklisted path should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(FILE_PATH_LITERAL("/dev")),
                HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(FILE_PATH_LITERAL("/dev")),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  // /run and its children should be blocked across access triggers.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(FILE_PATH_LITERAL("/run")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(FILE_PATH_LITERAL("/run/user/1000")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(FILE_PATH_LITERAL("/run/user/1000")),
          HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(temp_dir_.GetPath().AppendASCII("run")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_ANDROID)
#elif BUILDFLAG(IS_WIN)
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("c:\\Program Files")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
#endif
}

#if BUILDFLAG(IS_MAC)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_DontBlockAllChildren_Overlapping) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // The Home directory itself should not be allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // $HOME/Library should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(home_dir.AppendASCII("Library")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // $HOME/Library/Mobile Documents should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_dir.AppendASCII("Library/Mobile Documents")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  // Paths within $HOME/Library/Mobile Documents should not be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_dir.AppendASCII("Library/Mobile Documents/foo")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  // Except for $HOME/Library/Mobile Documents/com~apple~CloudDocs, which should
  // be blocked.
  EXPECT_EQ(

      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(home_dir.AppendASCII(
              "Library/Mobile Documents/com~apple~CloudDocs")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  // Paths within $HOME/Library/Mobile Documents/com~apple~CloudDocs should not
  // be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_dir.AppendASCII(
                    "Library/Mobile Documents/com~apple~CloudDocs/foo")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_BlockAllChildren_RootApplicationsDir) {
  // Root Applications directory should be blocked.
  base::FilePath root_applications_dir(FILE_PATH_LITERAL("/Applications"));
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(root_applications_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Paths within /Applications should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root_applications_dir.AppendASCII("foo")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_BlockAllChildren_UserApplicationsDir) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // User's Applications directory should be blocked.
  base::FilePath user_applications_dir(home_dir.AppendASCII("Applications"));
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(user_applications_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Paths within $HOME/Applications should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(user_applications_dir.AppendASCII("foo")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_BlockAllChildren_OuterBundlePath) {
  // OuterBundlePath should be blocked.
  base::FilePath outer_bundle_path = temp_dir_.GetPath();
  ASSERT_FALSE(outer_bundle_path.empty());
  base::ScopedPathOverride bundle_override(chrome::DIR_OUTER_BUNDLE,
                                           outer_bundle_path, true, true);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(outer_bundle_path),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Paths within the current application bundle should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(outer_bundle_path.AppendASCII("test_folder")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that sensitive directories and system paths accessed through APFS
// firmlink aliases under `/System/Volumes/Data` or internal system volumes
// under `/System/Volumes` are blocked.
//
// On macOS 10.15+, user home folders, `/Applications`, and `/Library` reside on
// the read-write Data volume mounted at `/System/Volumes/Data`. This test
// verifies that referencing sensitive targets through the
// `/System/Volumes/Data` alias spelling fails sensitive entry access checks and
// returns `kAbort`.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_BlockFirmlinkedSystemAndUserPaths) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);
  ResetBlockPath();

  const base::FilePath kDataVolumePrefix(
      FILE_PATH_LITERAL("/System/Volumes/Data"));

  // Verify that `~/.ssh` and its private keys are blocked when accessed via the
  // data volume alias.
  base::FilePath ssh_under_data(FILE_PATH_LITERAL("/System/Volumes/Data") +
                                home_dir.AppendASCII(".ssh").value());
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(ssh_under_data),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(ssh_under_data.AppendASCII("id_rsa")),
          HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);

  // Verify that `~/Library` and Chrome user data directories are blocked when
  // accessed via the data volume alias.
  base::FilePath library_under_data(FILE_PATH_LITERAL("/System/Volumes/Data") +
                                    home_dir.AppendASCII("Library").value());
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(library_under_data),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Verify that the `/System/Volumes/Data` mount point root itself is blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(kDataVolumePrefix),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Verify that internal system volumes located under `/System/Volumes` such as
  // the dynamic virtual memory swap volume and preboot volume are blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(FILE_PATH_LITERAL("/System/Volumes")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("/System/Volumes/VM")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("/System/Volumes/Preboot")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that allowed subdirectories within user home folders (such as
// `~/Downloads`, `~/Library/CloudStorage`, and `~/Library/Containers`) remain
// accessible when referenced through `/System/Volumes/Data`.
//
// Normalization must preserve descendant exceptions defined under
// `kDontBlockChildren` so legitimate user workflows succeed regardless of
// whether the path is referenced via `/` or `/System/Volumes/Data`.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_AllowFirmlinkedUserSubdirectories) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);
  ResetBlockPath();

  // Child files and subdirectories inside `~/Downloads` should be permitted.
  base::FilePath data_downloads(FILE_PATH_LITERAL("/System/Volumes/Data") +
                                home_dir.AppendASCII("Downloads").value());
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(data_downloads.AppendASCII("report.pdf")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(data_downloads.AppendASCII("subfolder")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  // External drives mounted under `/Volumes` should remain accessible.
  base::FilePath external_volume(
      FILE_PATH_LITERAL("/Volumes/ExternalUSB/Projects/my_code"));
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(external_volume),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(external_volume.AppendASCII("main.rs")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
}
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_UNCPath) {
  // The synthetic UNC paths tested here do not exist on disk/network;
  // attempting to normalize them triggers slow Windows network/SMB timeouts on
  // non-existent hosts before returning the original path unmodified. Testing
  // with `features::kFileSystemAccessSymbolicLinkCheck` disabled allows
  // testing the UNC syntax and admin share parsing logic directly in memory
  // without timeouts. Symbolic link resolution itself is tested separately in
  // `ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest`.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\share\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server-a\\share\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server_a\\share\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\share$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server~a\\share\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(FILE_PATH_LITERAL("c:\\\\foo\\bar")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\localhost\\c$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\LOCALHOST\\c$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\127.0.0.1\\c$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\.\\c:\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\?\\c:\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\;LanmanRedirector\\localhost\\c$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(FILE_PATH_LITERAL("\\\\.\\UNC\\LOCALHOST\\c:\\foo\\bar")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\myhostname\\c$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Drive admin shares should be blocked on any server
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\C$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\d$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // Named admin shares should be blocked on any server
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\ADMIN$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\PRINT$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\IPC$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\FAX$\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that Windows Subsystem for Linux (WSL) Universal Naming Convention
// (UNC) paths are rejected by sensitive entry access checks.
//
// WSL exposes Linux distribution filesystems through the \\wsl.localhost and
// legacy \\wsl$ UNC namespaces. Because these paths alias local system files
// and shell configuration dotfiles without using DOS drive letters, they must
// Verifies that Windows Subsystem for Linux (WSL) Universal Naming Convention
// (UNC) distribution root paths are rejected by sensitive entry access checks.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_WSL_DistroRoot) {
  // Distribution root paths should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that WSL system configuration directories and files are blocked.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_WSL_SystemPaths) {
  // Distribution system configuration directories should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\etc")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\etc\\shadow")),
          HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\root")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that WSL user home directories, .ssh, and shell init dotfiles
// (.bashrc) are blocked across picker open, save, and non-prompted resolution
// (kProgrammaticRead).
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_WSL_UserPaths) {
  // User home directories and shell configuration files should be blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.ssh")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.ssh")),
                HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.ssh")),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that WSL UNC paths with case variations, trailing dot FQDN syntax,
// and forward slash separators are blocked.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_WSL_PathVariations) {
  // Case variations should be blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(FILE_PATH_LITERAL("\\\\WSL.LOCALHOST\\Ubuntu\\home\\user")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\Wsl.LocalHost\\Ubuntu\\etc")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\WSL.LOCALHOST\\UBUNTU\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\WSL.LOCALHOST\\UBUNTU\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\WSL.LOCALHOST\\UBUNTU\\home\\user\\.bashrc")),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);

  // Fully qualified domain name syntax with trailing dot should be blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(FILE_PATH_LITERAL("\\\\wsl.localhost.\\Ubuntu\\home\\user")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);

  // Forward slash path separators should be blocked.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("//wsl.localhost/Ubuntu/home/user")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that legacy \\wsl$ redirector paths are rejected.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_WSL_LegacyRedirector) {
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(FILE_PATH_LITERAL("\\\\wsl$\\Ubuntu")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\wsl$\\Ubuntu\\home\\user")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(),
          PathInfo(FILE_PATH_LITERAL("\\\\WSL$\\Ubuntu\\home\\user\\.ssh")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
}

// Verifies that only subfolders of a WSL home directory are allowed, except its
// dot entries and bin, see crbug.com/573422635.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_WSL_HomeSubfolders) {
  static constexpr const base::FilePath::CharType* kAllowedPaths[] = {
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\projects"),
      FILE_PATH_LITERAL("\\\\WSL.LOCALHOST\\Ubuntu\\home\\user\\src\\app"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\src\\.vscode"),
      FILE_PATH_LITERAL(
          "\\\\wsl.localhost\\Ubuntu\\home\\user\\src\\.git\\hooks"),
      FILE_PATH_LITERAL("//wsl.localhost/Ubuntu/home/user/projects"),
  };
  static constexpr const base::FilePath::CharType* kBlockedPaths[] = {
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\.config\\app"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\bin"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\mnt\\c\\Users\\user\\src"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\root\\projects"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\HOME\\user\\projects"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\.\\home\\user\\projects"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\.\\user"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\ \\user"),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\."),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\ ."),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\ "),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\projects."),
      FILE_PATH_LITERAL("\\\\wsl.localhost\\Ubuntu\\home\\user\\a\\..\\.ssh"),
      FILE_PATH_LITERAL("\\\\wsl$\\Ubuntu\\home\\user\\projects"),
  };
  for (const auto* path : kAllowedPaths) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(path), HandleType::kDirectory,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAllowed)
        << path;
  }
  for (const auto* path : kBlockedPaths) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(path), HandleType::kDirectory,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort)
        << path;
  }
  // The regular rules still apply, such as the write block on .git/hooks.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL(
                    "\\\\wsl.localhost\\Ubuntu\\home\\user\\src\\.git\\hooks")),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
}

// Verifies that legitimate remote UNC shares remain allowed.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_RemoteUNC_Allowed) {
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\server\\share\\foo\\bar")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\remote-nas\\projects\\my-app")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(FILE_PATH_LITERAL("\\\\corp.domain.com\\dfs\\team")),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
}

// Verifies that hypervisor host-share UNC paths (Parallels, VMware, VirtualBox)
// are blocked by `MaybeIsLocalUNCPath()`.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_HypervisorHostShareUNC) {
  static constexpr const base::FilePath::CharType* kBlockedPaths[] = {
      FILE_PATH_LITERAL("\\\\Mac\\Home"),
      FILE_PATH_LITERAL("\\\\MAC\\home"),
      FILE_PATH_LITERAL("\\\\Mac.\\Home"),
      FILE_PATH_LITERAL("\\\\Mac\\AllFiles"),
      FILE_PATH_LITERAL("\\\\Mac\\Home\\.ssh\\id_rsa"),
      FILE_PATH_LITERAL("\\\\Mac\\Home\\.zshenv"),
      FILE_PATH_LITERAL("\\\\psf\\Home"),
      FILE_PATH_LITERAL("\\\\psf.\\Home"),
      FILE_PATH_LITERAL("\\\\vmware-host\\Shared Folders"),
      FILE_PATH_LITERAL("\\\\vmware-host.\\Shared Folders"),
      FILE_PATH_LITERAL("\\\\.host\\Shared Folders"),
      FILE_PATH_LITERAL("\\\\.host.\\Shared Folders"),
      FILE_PATH_LITERAL("\\\\vboxsvr\\share"),
      FILE_PATH_LITERAL("\\\\vboxsvr.\\share"),
      FILE_PATH_LITERAL("\\\\vboxsrv\\share"),
  };
  for (const auto* path : kBlockedPaths) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(path), HandleType::kDirectory,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort)
        << "Expected blocked path: " << path;
  }
}

// Verifies that remote-desktop client-drive UNC paths (RDP/Horizon `\\tsclient`
// and Citrix HDX `\\Client`) are blocked across handle types and triggers,
// while multi-label remote FQDNs remain allowed.
TEST_F(ChromeFileSystemAccessPermissionContextNoSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_RemoteDesktopClientUNC) {
  static constexpr const base::FilePath::CharType* kBlockedDirPaths[] = {
      FILE_PATH_LITERAL("\\\\tsclient"),
      FILE_PATH_LITERAL("\\\\tsclient\\C\\Users\\user"),
      FILE_PATH_LITERAL("\\\\TSCLIENT\\C\\Users\\user"),
      FILE_PATH_LITERAL("\\\\TsClient\\home\\user"),
      FILE_PATH_LITERAL("\\\\tsclient.\\C\\Users\\user"),
      FILE_PATH_LITERAL("//tsclient/home/user/.ssh"),
      FILE_PATH_LITERAL("\\\\Client"),
      FILE_PATH_LITERAL("\\\\Client\\C\\Users\\user"),
      FILE_PATH_LITERAL("\\\\client\\home\\user"),
      FILE_PATH_LITERAL("\\\\CLIENT\\C\\Users\\user"),
      FILE_PATH_LITERAL("\\\\Client.\\C\\Users\\user"),
      FILE_PATH_LITERAL("\\\\client.\\home\\user"),
      FILE_PATH_LITERAL("//Client/C/Users/user/.ssh"),
  };
  for (const auto* path : kBlockedDirPaths) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(path), HandleType::kDirectory,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort)
        << "Expected blocked directory path: " << path;
  }

  static constexpr const base::FilePath::CharType* kBlockedFilePaths[] = {
      FILE_PATH_LITERAL("\\\\tsclient\\C\\Users\\user\\.ssh\\id_rsa"),
      FILE_PATH_LITERAL("\\\\tsclient\\home\\user\\.bashrc"),
      FILE_PATH_LITERAL("\\\\TSCLIENT.\\home\\user\\.bashrc"),
      FILE_PATH_LITERAL("//tsclient/home/user/.bashrc"),
      FILE_PATH_LITERAL("\\\\Client\\C\\Users\\user\\.ssh\\id_rsa"),
      FILE_PATH_LITERAL("\\\\client\\home\\user\\.bashrc"),
      FILE_PATH_LITERAL("\\\\Client.\\home\\user\\.bashrc"),
  };
  for (const auto* path : kBlockedFilePaths) {
    for (AccessTrigger trigger : {AccessTrigger::kOpen, AccessTrigger::kSave,
                                  AccessTrigger::kProgrammaticRead,
                                  AccessTrigger::kProgrammaticWrite}) {
      EXPECT_EQ(
          ConfirmSensitiveEntryAccessSync(permission_context(), PathInfo(path),
                                          HandleType::kFile, trigger),
          SensitiveDirectoryResult::kAbort)
          << "Expected blocked file path: " << path;
    }
  }

  // Multi-label FQDNs and distinct server names must remain allowed.
  static constexpr const base::FilePath::CharType* kAllowedPaths[] = {
      FILE_PATH_LITERAL("\\\\client.corp.domain.com\\share\\foo"),
      FILE_PATH_LITERAL("\\\\tsclient.corp.domain.com\\share\\foo"),
      FILE_PATH_LITERAL("\\\\tsclient-prod\\share\\foo"),
      FILE_PATH_LITERAL("\\\\myclient\\share\\foo"),
  };
  for (const auto* path : kAllowedPaths) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(path), HandleType::kDirectory,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAllowed)
        << "Expected allowed remote UNC path: " << path;
  }
}

#endif  // BUILDFLAG(IS_WIN)

// Testing that writes to */.git and non-allowlisted descendants are blocked,
// while reads stay allowed.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_SuffixWriteBlock) {
#if defined(FILE_PATH_USES_DRIVE_LETTERS)
  base::FilePath root(FILE_PATH_LITERAL("c:\\"));
#else
  base::FilePath root(FILE_PATH_LITERAL("/"));
#endif
  // Parent folder is not blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(root.Append(FILE_PATH_LITERAL("a"))),
          HandleType::kDirectory, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(root.Append(FILE_PATH_LITERAL("a"))),
          HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
      SensitiveDirectoryResult::kAllowed);
  // .git itself (as a directory or file) is blocked for save and programmatic
  // write, and allowed for open and programmatic read.
  for (HandleType handle_type : {HandleType::kDirectory, HandleType::kFile}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(root.Append(FILE_PATH_LITERAL(".git"))), handle_type,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(root.Append(FILE_PATH_LITERAL(".git"))), handle_type,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(root.Append(FILE_PATH_LITERAL(".git"))), handle_type,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(root.Append(FILE_PATH_LITERAL(".git"))), handle_type,
                  AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAllowed);
  }
  // .git/hooks is blocked for save.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  // .git/hooks is blocked for programmatic write (kProgrammaticWrite).
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  // .git/hooks is not blocked for read.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  // .git/hooks is not blocked for programmatic read (kProgrammaticRead).
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  // A file under .git/hooks is blocked for kProgrammaticWrite, allowed for
  // kProgrammaticRead.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))
                             .Append(FILE_PATH_LITERAL("pre-commit"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))
                             .Append(FILE_PATH_LITERAL("pre-commit"))),
                HandleType::kFile, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  // .git/hooks inside another folder is blocked for save and programmatic
  // write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  // The subfolder under .git/hooks folder is blocked for save and programmatic
  // write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))
                             .Append(FILE_PATH_LITERAL("b"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))
                             .Append(FILE_PATH_LITERAL("b"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hooks"))
                             .Append(FILE_PATH_LITERAL("b"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  // Case variations of .git and .git/hooks are blocked for save and
  // programmatic write.
  for (HandleType handle_type : {HandleType::kDirectory, HandleType::kFile}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(root.Append(FILE_PATH_LITERAL(".GIT"))), handle_type,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(),
                  PathInfo(root.Append(FILE_PATH_LITERAL(".Git"))), handle_type,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
  }
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".GIT"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".GIT"))
                             .Append(FILE_PATH_LITERAL("hooks"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("HOOKS"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("HOOKS"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".Git"))
                             .Append(FILE_PATH_LITERAL("Hooks"))
                             .Append(FILE_PATH_LITERAL("b"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".Git"))
                             .Append(FILE_PATH_LITERAL("Hooks"))
                             .Append(FILE_PATH_LITERAL("b"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  // Arbitrary children under .git are also blocked for write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hook"))),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("hook"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  // Other suffixes outside .git are allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(root.Append(FILE_PATH_LITERAL(".gi"))),
          HandleType::kDirectory, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(root.Append(FILE_PATH_LITERAL(".gi"))),
          HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL(".github"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".gitignore"))),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".gitignore"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAllowed);
}

// Testing that writes to */.git itself and sensitive/indirection paths under
// .git (such as config, modules, commondir, worktrees, info, and objects/info)
// are blocked, while reads and non-.git files stay allowed.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_GitConfigAndModulesWriteBlock) {
#if defined(FILE_PATH_USES_DRIVE_LETTERS)
  base::FilePath root(FILE_PATH_LITERAL("c:\\"));
#else
  base::FilePath root(FILE_PATH_LITERAL("/"));
#endif
  const base::FilePath git_dir =
      root.Append(FILE_PATH_LITERAL("a")).Append(FILE_PATH_LITERAL(".git"));
  const base::FilePath git_config = git_dir.Append(FILE_PATH_LITERAL("config"));
  const base::FilePath git_modules =
      git_dir.Append(FILE_PATH_LITERAL("modules"));
  const base::FilePath submodule_dir =
      git_modules.Append(FILE_PATH_LITERAL("sub"));

  // .git/config is blocked for save and programmatic write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_config), HandleType::kFile,
                AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_config), HandleType::kFile,
                AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  // .git/config is not blocked for read.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_config), HandleType::kFile,
                AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_config), HandleType::kFile,
                AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  // Case variations of .git/config are blocked for programmatic write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".GIT"))
                             .Append(FILE_PATH_LITERAL("CONFIG"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  // Other configuration, indirection, and filter metadata under .git (such as
  // config.bak, config.worktree, commondir, worktrees, info/attributes,
  // objects/info/alternates, and remotes), as well as other non-allowlisted
  // repository state (such as description, info/exclude, lfs, and rebase and
  // sequencer state), are blocked for write and allowed for read, while files
  // named config outside of .git remain allowed for write.
  for (const base::FilePath& blocked_file : {
           git_dir.Append(FILE_PATH_LITERAL("config.bak")),
           git_dir.Append(FILE_PATH_LITERAL("config.lock")),
           git_dir.Append(FILE_PATH_LITERAL("config.worktree")),
           git_dir.Append(FILE_PATH_LITERAL("commondir")),
           git_dir.Append(FILE_PATH_LITERAL("gitdir")),
           git_dir.Append(FILE_PATH_LITERAL("worktrees"))
               .Append(FILE_PATH_LITERAL("wt"))
               .Append(FILE_PATH_LITERAL("commondir")),
           git_dir.Append(FILE_PATH_LITERAL("info"))
               .Append(FILE_PATH_LITERAL("attributes")),
           git_dir.Append(FILE_PATH_LITERAL("objects"))
               .Append(FILE_PATH_LITERAL("info"))
               .Append(FILE_PATH_LITERAL("alternates")),
           git_dir.Append(FILE_PATH_LITERAL("objects"))
               .Append(FILE_PATH_LITERAL("."))
               .Append(FILE_PATH_LITERAL("info"))
               .Append(FILE_PATH_LITERAL("alternates")),
           git_dir.Append(FILE_PATH_LITERAL("remotes"))
               .Append(FILE_PATH_LITERAL("origin")),
           git_dir.Append(FILE_PATH_LITERAL("description")),
           git_dir.Append(FILE_PATH_LITERAL("info"))
               .Append(FILE_PATH_LITERAL("exclude")),
           git_dir.Append(FILE_PATH_LITERAL("lfs"))
               .Append(FILE_PATH_LITERAL("objects"))
               .Append(FILE_PATH_LITERAL("ab"))
               .Append(FILE_PATH_LITERAL("cd"))
               .Append(FILE_PATH_LITERAL("abcd1234")),
           git_dir.Append(FILE_PATH_LITERAL("rebase-merge"))
               .Append(FILE_PATH_LITERAL("git-rebase-todo")),
           git_dir.Append(FILE_PATH_LITERAL("sequencer"))
               .Append(FILE_PATH_LITERAL("todo")),
       }) {
    SCOPED_TRACE(blocked_file.value());
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(blocked_file),
                  HandleType::kFile, AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(blocked_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(blocked_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAllowed);
  }
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("objects"))
                             .Append(FILE_PATH_LITERAL("info"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL(".GIT"))
                             .Append(FILE_PATH_LITERAL("OBJECTS"))
                             .Append(FILE_PATH_LITERAL("INFO"))
                             .Append(FILE_PATH_LITERAL("alternates"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(root.Append(FILE_PATH_LITERAL("a"))
                             .Append(FILE_PATH_LITERAL("config"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAllowed);

  // .git/modules and everything inside it (including HEAD/refs/objects of a
  // submodule gitdir) is blocked for save and programmatic write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_modules),
                HandleType::kDirectory, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_modules),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(submodule_dir.Append(FILE_PATH_LITERAL("hooks"))
                             .Append(FILE_PATH_LITERAL("pre-commit"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(submodule_dir.Append(FILE_PATH_LITERAL("config"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(submodule_dir.Append(FILE_PATH_LITERAL("HEAD"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  // .git/modules is not blocked for read.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(git_modules),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(submodule_dir.Append(FILE_PATH_LITERAL("config"))),
                HandleType::kFile, AccessTrigger::kProgrammaticRead),
            SensitiveDirectoryResult::kAllowed);
  // The .git entry itself (as a directory or gitfile pointer, including an
  // un-normalized trailing `.` component) is blocked for save and programmatic
  // write, and allowed for open and programmatic read.
  for (const base::FilePath& target :
       {git_dir, git_dir.Append(FILE_PATH_LITERAL("."))}) {
    SCOPED_TRACE(target.value());
    for (HandleType handle_type : {HandleType::kDirectory, HandleType::kFile}) {
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(),
                                                PathInfo(target), handle_type,
                                                AccessTrigger::kSave),
                SensitiveDirectoryResult::kAbort);
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(target), handle_type,
                    AccessTrigger::kProgrammaticWrite),
                SensitiveDirectoryResult::kAbort);
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(),
                                                PathInfo(target), handle_type,
                                                AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAllowed);
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(target), handle_type,
                    AccessTrigger::kProgrammaticRead),
                SensitiveDirectoryResult::kAllowed);
    }
  }
}

// Testing that allowlisted repository data, ref, and index paths under an
// existing */.git directory remain writable for web-based Git clients, without
// weakening stricter ancestor rules or nested .git blocks.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_GitSafeDataPathsWriteAllowed) {
#if defined(FILE_PATH_USES_DRIVE_LETTERS)
  base::FilePath root(FILE_PATH_LITERAL("c:\\"));
#else
  base::FilePath root(FILE_PATH_LITERAL("/"));
#endif
  const base::FilePath git_dir =
      root.Append(FILE_PATH_LITERAL("a")).Append(FILE_PATH_LITERAL(".git"));

  const base::FilePath kAllowedDirs[] = {
      git_dir.Append(FILE_PATH_LITERAL("objects")),
      git_dir.Append(FILE_PATH_LITERAL("objects"))
          .Append(FILE_PATH_LITERAL("ab")),
      git_dir.Append(FILE_PATH_LITERAL("objects"))
          .Append(FILE_PATH_LITERAL("pack")),
      git_dir.Append(FILE_PATH_LITERAL("refs")),
      git_dir.Append(FILE_PATH_LITERAL("refs"))
          .Append(FILE_PATH_LITERAL("heads")),
      git_dir.Append(FILE_PATH_LITERAL("reftable")),
      git_dir.Append(FILE_PATH_LITERAL("logs")),
  };
  for (const base::FilePath& dir : kAllowedDirs) {
    SCOPED_TRACE(dir.value());
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dir), HandleType::kDirectory,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(dir), HandleType::kDirectory,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAllowed);
  }

  const base::FilePath kAllowedFiles[] = {
      git_dir.Append(FILE_PATH_LITERAL("objects"))
          .Append(FILE_PATH_LITERAL("ab"))
          .Append(FILE_PATH_LITERAL("cd1234")),
      git_dir.Append(FILE_PATH_LITERAL("objects"))
          .Append(FILE_PATH_LITERAL("pack"))
          .Append(FILE_PATH_LITERAL("pack-1234.pack")),
      git_dir.Append(FILE_PATH_LITERAL("refs"))
          .Append(FILE_PATH_LITERAL("heads"))
          .Append(FILE_PATH_LITERAL("main")),
      git_dir.Append(FILE_PATH_LITERAL("refs"))
          .Append(FILE_PATH_LITERAL("heads"))
          .Append(FILE_PATH_LITERAL("main.lock")),
      git_dir.Append(FILE_PATH_LITERAL("reftable"))
          .Append(FILE_PATH_LITERAL("tables.list")),
      git_dir.Append(FILE_PATH_LITERAL("logs"))
          .Append(FILE_PATH_LITERAL("HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("index")),
      git_dir.Append(FILE_PATH_LITERAL("index.lock")),
      git_dir.Append(FILE_PATH_LITERAL("packed-refs")),
      git_dir.Append(FILE_PATH_LITERAL("packed-refs.lock")),
      git_dir.Append(FILE_PATH_LITERAL("packed-refs.new")),
      git_dir.Append(FILE_PATH_LITERAL("shallow")),
      git_dir.Append(FILE_PATH_LITERAL("shallow.lock")),
      git_dir.Append(FILE_PATH_LITERAL("HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("HEAD.lock")),
      git_dir.Append(FILE_PATH_LITERAL("ORIG_HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("ORIG_HEAD.lock")),
      git_dir.Append(FILE_PATH_LITERAL("FETCH_HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("MERGE_HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("MERGE_MSG")),
      git_dir.Append(FILE_PATH_LITERAL("MERGE_MODE")),
      git_dir.Append(FILE_PATH_LITERAL("CHERRY_PICK_HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("REVERT_HEAD")),
      git_dir.Append(FILE_PATH_LITERAL("COMMIT_EDITMSG")),
      // Case-insensitive suffix matching applies to allowlisted paths too.
      root.Append(FILE_PATH_LITERAL("a"))
          .Append(FILE_PATH_LITERAL(".Git"))
          .Append(FILE_PATH_LITERAL("Refs"))
          .Append(FILE_PATH_LITERAL("heads"))
          .Append(FILE_PATH_LITERAL("main")),
      root.Append(FILE_PATH_LITERAL("a"))
          .Append(FILE_PATH_LITERAL(".GIT"))
          .Append(FILE_PATH_LITERAL("HEAD")),
  };
  for (const base::FilePath& file : kAllowedFiles) {
    SCOPED_TRACE(file.value());
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(),
                                              PathInfo(file), HandleType::kFile,
                                              AccessTrigger::kSave),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(file), HandleType::kFile,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAllowed);
  }

  // Type mismatches on allowlisted paths (e.g., creating `HEAD` as a directory
  // or `objects`/`refs` as a regular file) stay blocked for write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("HEAD"))),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("HEAD"))
                             .Append(FILE_PATH_LITERAL("config"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("objects"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("refs"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);

  // Nested .git entries inside `.git` (including under `.git/modules` or
  // `.git/refs`) stay blocked for write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("modules"))
                             .Append(FILE_PATH_LITERAL("sub"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("HEAD"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("refs"))
                             .Append(FILE_PATH_LITERAL("evil"))
                             .Append(FILE_PATH_LITERAL(".git"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("refs"))
                             .Append(FILE_PATH_LITERAL("evil"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("HEAD"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(git_dir.Append(FILE_PATH_LITERAL("refs"))
                             .Append(FILE_PATH_LITERAL("evil"))
                             .Append(FILE_PATH_LITERAL(".git"))
                             .Append(FILE_PATH_LITERAL("config"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);

  // `ShouldBlockAccessToGitPath()` must never unblock paths inside a
  // `kBlockAllChildren` ancestor (such as `~/.ssh` or `DIR_EXE`).
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);
  ResetBlockPath();

  const base::FilePath ssh_git_head =
      home_dir.AppendASCII(".ssh").AppendASCII(".git").AppendASCII("HEAD");
  for (AccessTrigger trigger :
       {AccessTrigger::kOpen, AccessTrigger::kSave,
        AccessTrigger::kProgrammaticRead, AccessTrigger::kProgrammaticWrite}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(),
                                              PathInfo(ssh_git_head),
                                              HandleType::kFile, trigger),
              SensitiveDirectoryResult::kAbort);
  }
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_GitWritePathMetrics) {
  using GitWritePath = ChromeFileSystemAccessPermissionContext::GitWritePath;
  constexpr char kHistogramName[] = "Storage.FileSystemAccess.GitWritePath";

#if defined(FILE_PATH_USES_DRIVE_LETTERS)
  base::FilePath root(FILE_PATH_LITERAL("c:\\"));
#else
  base::FilePath root(FILE_PATH_LITERAL("/"));
#endif
  const base::FilePath git_dir = root.AppendASCII("repo").AppendASCII(".git");

  struct TestCase {
    // Target path to check against the sensitive-entry blocklist.
    base::FilePath path;
    // Handle type passed to `ConfirmSensitiveEntryAccess`.
    HandleType handle_type;
    // Expected result for write triggers (`kSave` and `kProgrammaticWrite`).
    SensitiveDirectoryResult expected_result;
    // Expected histogram bucket recorded for write triggers.
    GitWritePath expected_bucket;
  };
  const TestCase kCases[] = {
      {git_dir.AppendASCII("objects"), HandleType::kDirectory,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kObjects},
      {git_dir.AppendASCII("objects").AppendASCII("ab").AppendASCII("cd1234"),
       HandleType::kFile, SensitiveDirectoryResult::kAllowed,
       GitWritePath::kObjects},
      {git_dir.AppendASCII("refs").AppendASCII("heads").AppendASCII("main"),
       HandleType::kFile, SensitiveDirectoryResult::kAllowed,
       GitWritePath::kRefs},
      {git_dir.AppendASCII("reftable").AppendASCII("tables.list"),
       HandleType::kFile, SensitiveDirectoryResult::kAllowed,
       GitWritePath::kReftable},
      {git_dir.AppendASCII("logs").AppendASCII("HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kLogs},
      {git_dir.AppendASCII("index"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kIndex},
      {git_dir.AppendASCII("index.lock"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kIndex},
      {git_dir.AppendASCII("packed-refs"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kPackedRefs},
      {git_dir.AppendASCII("packed-refs.lock"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kPackedRefs},
      {git_dir.AppendASCII("packed-refs.new"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kPackedRefs},
      {git_dir.AppendASCII("shallow"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kShallow},
      {git_dir.AppendASCII("shallow.lock"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kShallow},
      {git_dir.AppendASCII("HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kHead},
      {git_dir.AppendASCII("HEAD.lock"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kHead},
      {git_dir.AppendASCII("ORIG_HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kOrigHead},
      {git_dir.AppendASCII("ORIG_HEAD.lock"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kOrigHead},
      {git_dir.AppendASCII("FETCH_HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kFetchHead},
      {git_dir.AppendASCII("MERGE_HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kMergeHead},
      {git_dir.AppendASCII("CHERRY_PICK_HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kCherryPickHead},
      {git_dir.AppendASCII("REVERT_HEAD"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kRevertHead},
      {git_dir.AppendASCII("MERGE_MSG"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kMergeMsg},
      {git_dir.AppendASCII("MERGE_MODE"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kMergeMode},
      {git_dir.AppendASCII("COMMIT_EDITMSG"), HandleType::kFile,
       SensitiveDirectoryResult::kAllowed, GitWritePath::kCommitEditmsg},
      {git_dir, HandleType::kDirectory, SensitiveDirectoryResult::kAbort,
       GitWritePath::kOtherBlocked},
      {git_dir.AppendASCII("config"), HandleType::kFile,
       SensitiveDirectoryResult::kAbort, GitWritePath::kOtherBlocked},
      {git_dir.AppendASCII("hooks").AppendASCII("pre-commit"),
       HandleType::kFile, SensitiveDirectoryResult::kAbort,
       GitWritePath::kOtherBlocked},
      {git_dir.AppendASCII("objects").AppendASCII("info").AppendASCII(
           "alternates"),
       HandleType::kFile, SensitiveDirectoryResult::kAbort,
       GitWritePath::kOtherBlocked},
      // Nested `.git` under an allowlisted subtree is blocked by the outer
      // `.git` rule and short-circuits before evaluating the inner `.git`,
      // emitting a single `kOtherBlocked` sample.
      {git_dir.AppendASCII("refs")
           .AppendASCII("evil")
           .AppendASCII(".git")
           .AppendASCII("HEAD"),
       HandleType::kFile, SensitiveDirectoryResult::kAbort,
       GitWritePath::kOtherBlocked},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.path.value());
    for (AccessTrigger write_trigger :
         {AccessTrigger::kSave, AccessTrigger::kProgrammaticWrite}) {
      base::HistogramTester histograms;
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(test_case.path),
                    test_case.handle_type, write_trigger),
                test_case.expected_result);
      histograms.ExpectUniqueSample(kHistogramName, test_case.expected_bucket,
                                    1);
    }
    for (AccessTrigger read_trigger :
         {AccessTrigger::kOpen, AccessTrigger::kProgrammaticRead}) {
      base::HistogramTester histograms;
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(test_case.path),
                    test_case.handle_type, read_trigger),
                SensitiveDirectoryResult::kAllowed);
      histograms.ExpectTotalCount(kHistogramName, 0);
    }
  }

  // Non-`.git` writes do not emit any samples.
  const base::FilePath non_git_file =
      root.AppendASCII("repo").AppendASCII("file.txt");
  for (AccessTrigger write_trigger :
       {AccessTrigger::kSave, AccessTrigger::kProgrammaticWrite}) {
    base::HistogramTester histograms;
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(permission_context(),
                                              PathInfo(non_git_file),
                                              HandleType::kFile, write_trigger),
              SensitiveDirectoryResult::kAllowed);
    histograms.ExpectTotalCount(kHistogramName, 0);
  }
}

// Testing that writes to */.hg (Mercurial) and */.jj (Jujutsu) and their
// descendants are blocked, while reads and non-matching workspace paths stay
// allowed.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_HgAndJjWriteBlock) {
#if defined(FILE_PATH_USES_DRIVE_LETTERS)
  base::FilePath root(FILE_PATH_LITERAL("c:\\"));
#else
  base::FilePath root(FILE_PATH_LITERAL("/"));
#endif
  const base::FilePath workspace_dir = root.Append(FILE_PATH_LITERAL("a"));

  // Mercurial (.hg) paths.
  const base::FilePath hg_dir = workspace_dir.Append(FILE_PATH_LITERAL(".hg"));
  const base::FilePath hgrc = hg_dir.Append(FILE_PATH_LITERAL("hgrc"));
  const base::FilePath hg_store_data =
      hg_dir.Append(FILE_PATH_LITERAL("store")).Append(FILE_PATH_LITERAL("d"));

  // Jujutsu (.jj) paths.
  const base::FilePath jj_dir = workspace_dir.Append(FILE_PATH_LITERAL(".jj"));
  const base::FilePath jj_repo_config =
      jj_dir.Append(FILE_PATH_LITERAL("repo"))
          .Append(FILE_PATH_LITERAL("config.toml"));
  const base::FilePath jj_workspace_config =
      jj_dir.Append(FILE_PATH_LITERAL("workspace-config.toml"));
  const base::FilePath jj_git_config = jj_dir.Append(FILE_PATH_LITERAL("repo"))
                                           .Append(FILE_PATH_LITERAL("store"))
                                           .Append(FILE_PATH_LITERAL("git"))
                                           .Append(FILE_PATH_LITERAL("config"));

  // Both .hg and .jj directories are blocked for save and programmatic write,
  // but allowed for read.
  for (const base::FilePath& vcs_dir : {hg_dir, jj_dir}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_dir),
                  HandleType::kDirectory, AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_dir),
                  HandleType::kDirectory, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_dir),
                  HandleType::kDirectory, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_dir),
                  HandleType::kDirectory, AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAllowed);
  }

  // All descendants inside .hg and .jj (including data files, configs, and
  // non-colocated .jj/repo/store/git/config) are blocked for write, but
  // allowed for read.
  for (const base::FilePath& vcs_file : {hgrc, hg_store_data, jj_repo_config,
                                         jj_workspace_config, jj_git_config}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_file), HandleType::kFile,
                  AccessTrigger::kSave),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_file), HandleType::kFile,
                  AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAbort);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_file), HandleType::kFile,
                  AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAllowed);
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(vcs_file), HandleType::kFile,
                  AccessTrigger::kProgrammaticRead),
              SensitiveDirectoryResult::kAllowed);
  }

  // Case variations are also blocked for write.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(workspace_dir.Append(FILE_PATH_LITERAL(".HG"))
                             .Append(FILE_PATH_LITERAL("HGRC"))),
                HandleType::kFile, AccessTrigger::kProgrammaticWrite),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(workspace_dir.Append(FILE_PATH_LITERAL(".Jj"))
                             .Append(FILE_PATH_LITERAL("Repo"))
                             .Append(FILE_PATH_LITERAL("Config.toml"))),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);

  // Parent workspace directory, .hgignore, and non-matching prefixes remain
  // allowed for write.
  for (const base::FilePath& allowed_file :
       {workspace_dir.Append(FILE_PATH_LITERAL(".hgignore")),
        workspace_dir.Append(FILE_PATH_LITERAL("hgrc")),
        workspace_dir.Append(FILE_PATH_LITERAL(".hg2"))
            .Append(FILE_PATH_LITERAL("hgrc")),
        workspace_dir.Append(FILE_PATH_LITERAL(".jj2"))
            .Append(FILE_PATH_LITERAL("config.toml"))}) {
    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(allowed_file),
                  HandleType::kFile, AccessTrigger::kProgrammaticWrite),
              SensitiveDirectoryResult::kAllowed);
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_ContentUri) {
  // Content-URI with an authority which matches the package name should fail.
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(
          base::StrCat({"content://", base::android::apk_info::package_name(),
                        ".fileprovider/cache/dir"})),
      HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(
          base::StrCat({"content://", base::android::apk_info::package_name(),
                        ".fileprovider/cache/file"})),
      HandleType::kFile));

  // Percent-encoded authority should also fail.
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(
          base::StrCat({"content://", base::android::apk_info::package_name(),
                        "%2Efileprovider/cache/dir"})),
      HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(
          base::StrCat({"content://", base::android::apk_info::package_name(),
                        "%2efileprovider/cache/file"})),
      HandleType::kFile));

  // Authority exactly matching package name (no dot) should fail.
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(
          base::StrCat({"content://", base::android::apk_info::package_name(),
                        "/cache/dir"})),
      HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(
          base::StrCat({"content://", base::android::apk_info::package_name(),
                        "/cache/file"})),
      HandleType::kFile));

  // Userinfo bypass should also fail.
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(base::StrCat({"content://user@",
                                   base::android::apk_info::package_name(),
                                   ".fileprovider/cache/dir"})),
      HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAbort(
      base::FilePath(base::StrCat({"content://user@",
                                   base::android::apk_info::package_name(),
                                   "/cache/file"})),
      HandleType::kFile));

  EXPECT_TRUE(IsOpenAllowed(base::FilePath("content://authority/dir"),
                            HandleType::kDirectory));
  EXPECT_TRUE(IsOpenAllowed(base::FilePath("content://authority/file"),
                            HandleType::kFile));
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_ResolveSymbolicLink) {
  base::FilePath symlink1 = temp_dir_.GetPath().AppendASCII("symlink1");

  base::FilePath app_dir = temp_dir_.GetPath().AppendASCII("app");
  ASSERT_TRUE(base::CreateDirectory(app_dir));

  base::ScopedPathOverride app_override(base::DIR_EXE, app_dir, true, true);

  CreateSymbolicLinkResult result =
      CreateSymbolicLinkForTesting(app_dir, symlink1);
  if (result == CreateSymbolicLinkResult::kUnsupported) {
    GTEST_SKIP();
  }
  ASSERT_EQ(result, CreateSymbolicLinkResult::kSucceeded);

  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(permission_context(), PathInfo(symlink1),
                                      HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);

  base::FilePath symlink2 = temp_dir_.GetPath().AppendASCII("symlink2");

  base::FilePath allowed_file = temp_dir_.GetPath().AppendASCII("foo");
  ASSERT_TRUE(base::CreateDirectory(allowed_file));

  result = CreateSymbolicLinkForTesting(allowed_file, symlink2);
  if (result == CreateSymbolicLinkResult::kUnsupported) {
    GTEST_SKIP();
  }
  ASSERT_EQ(result, CreateSymbolicLinkResult::kSucceeded);

  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(permission_context(), PathInfo(symlink2),
                                      HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);
}

TEST_F(ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_ResolveBlockPathSymbolicLink) {
  base::FilePath symlink1 = temp_dir_.GetPath().AppendASCII("symlink1");

  base::FilePath app_dir = temp_dir_.GetPath().AppendASCII("app");
  ASSERT_TRUE(base::CreateDirectory(app_dir));

  CreateSymbolicLinkResult result =
      CreateSymbolicLinkForTesting(app_dir, symlink1);
  if (result == CreateSymbolicLinkResult::kUnsupported) {
    GTEST_SKIP();
  }
  ASSERT_EQ(result, CreateSymbolicLinkResult::kSucceeded);

  // Set the blocked path to a symbolic link.
  base::ScopedPathOverride app_override(base::DIR_EXE, symlink1, true, true);
  // The target of the blocked symbolic link should be blocked.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(permission_context(), PathInfo(app_dir),
                                      HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAbort);
}

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_ResolveSymbolicLinkToLocalUNC) {
  base::FilePath symlink = temp_dir_.GetPath().AppendASCII("symlink_to_unc");
  base::FilePath target(FILE_PATH_LITERAL("\\\\localhost\\c$\\Windows"));

  CreateSymbolicLinkResult result =
      CreateSymbolicLinkForTesting(target, symlink);
  if (result == CreateSymbolicLinkResult::kUnsupported) {
    GTEST_SKIP();
  }
  ASSERT_EQ(result, CreateSymbolicLinkResult::kSucceeded);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(symlink), HandleType::kDirectory,
                AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(symlink.AppendASCII("nonexistent.txt")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(target.AppendASCII("nonexistent.txt")),
          HandleType::kFile, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAbort);
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
// Verifies that symbolic links resolving into sensitive paths on the data
// volume (`/System/Volumes/Data`) are caught and blocked by symlink checks.
TEST_F(ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_ResolveSymbolicLinkToDataVolume) {
  // Create a real ~/.ssh directory in the temporary home folder.
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  base::FilePath ssh_dir = home_dir.AppendASCII(".ssh");
  ASSERT_TRUE(base::CreateDirectory(ssh_dir));

  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);
  ResetBlockPath();

  // On macOS, `temp_dir_` (/private/var/...) physically resides on the Data
  // volume mounted at `/System/Volumes/Data`.
  base::FilePath absolute_ssh_dir = base::MakeAbsoluteFilePath(ssh_dir);
  ASSERT_FALSE(absolute_ssh_dir.empty());

  base::FilePath target_data_ssh(FILE_PATH_LITERAL("/System/Volumes/Data") +
                                 absolute_ssh_dir.value());
  ASSERT_TRUE(base::PathExists(target_data_ssh));

  base::FilePath symlink_path =
      temp_dir_.GetPath().AppendASCII("symlink_to_data_ssh");
  ASSERT_EQ(CreateSymbolicLinkForTesting(target_data_ssh, symlink_path),
            CreateSymbolicLinkResult::kSucceeded);

  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(symlink_path),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
}
#endif  // BUILDFLAG(IS_MAC)

TEST_F(ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_ResolveAncestorAndPreSymlinkPaths) {
  const base::FilePath root = temp_dir_.GetPath();
  const base::FilePath blocked_dir = root.AppendASCII("blocked_target");
  const base::FilePath allowed_dir = root.AppendASCII("allowed_target");
  const base::FilePath desktop_dir = root.AppendASCII("Desktop");
  const base::FilePath link_dir = root.AppendASCII("link_dir");
  const base::FilePath allowed_link = root.AppendASCII("allowed_link");
  const base::FilePath dotfiles_claude = root.AppendASCII("dotfiles/claude");
  const base::FilePath desktop_claude = desktop_dir.AppendASCII("claude");
  const base::FilePath shared_hooks = root.AppendASCII("shared-hooks");
  const base::FilePath repo_git = root.AppendASCII("repo/.git");
  for (const auto& dir :
       {blocked_dir, allowed_dir, desktop_dir, dotfiles_claude, desktop_claude,
        shared_hooks, repo_git}) {
    ASSERT_TRUE(base::CreateDirectory(dir));
  }

  base::ScopedPathOverride app_override(base::DIR_EXE, blocked_dir, true, true);
  base::ScopedPathOverride desktop_override(base::DIR_USER_DESKTOP, desktop_dir,
                                            true, true);
  ScopedHomeDirOverride home_override = OverrideHomeDir(root);
  ResetBlockPath();

  CreateSymbolicLinkResult result =
      CreateSymbolicLinkForTesting(blocked_dir, link_dir);
  if (result == CreateSymbolicLinkResult::kUnsupported) {
    GTEST_SKIP();
  }
  ASSERT_EQ(result, CreateSymbolicLinkResult::kSucceeded);
  const base::FilePath home_claude = root.AppendASCII(".claude");
  const base::FilePath home_claude_desktop =
      root.AppendASCII(".claude_desktop");
  const base::FilePath git_hooks = repo_git.AppendASCII("hooks");
  ASSERT_EQ(CreateSymbolicLinkForTesting(allowed_dir, allowed_link),
            CreateSymbolicLinkResult::kSucceeded);
  ASSERT_EQ(CreateSymbolicLinkForTesting(dotfiles_claude, home_claude),
            CreateSymbolicLinkResult::kSucceeded);
  ASSERT_EQ(CreateSymbolicLinkForTesting(desktop_claude, home_claude_desktop),
            CreateSymbolicLinkResult::kSucceeded);
  ASSERT_EQ(CreateSymbolicLinkForTesting(shared_hooks, git_hooks),
            CreateSymbolicLinkResult::kSucceeded);

  const struct {
    base::FilePath path;
    HandleType handle_type;
    AccessTrigger trigger;
    SensitiveDirectoryResult expected;
  } test_cases[] = {
      {link_dir.AppendASCII("new_file.txt"), HandleType::kFile,
       AccessTrigger::kProgrammaticWrite, SensitiveDirectoryResult::kAbort},
      {link_dir.AppendASCII("new_subdir/nested.txt"), HandleType::kFile,
       AccessTrigger::kSave, SensitiveDirectoryResult::kAbort},
      {link_dir.AppendASCII("new_subdir").AsEndingWithSeparator(),
       HandleType::kDirectory, AccessTrigger::kSave,
       SensitiveDirectoryResult::kAbort},
      {allowed_link.AppendASCII("new_subdir/nested.txt"), HandleType::kFile,
       AccessTrigger::kSave, SensitiveDirectoryResult::kAllowed},
      {allowed_link.AppendASCII("missing/../other.txt"), HandleType::kFile,
       AccessTrigger::kSave, SensitiveDirectoryResult::kAbort},
      {desktop_dir.AppendASCII("new_file.txt"), HandleType::kFile,
       AccessTrigger::kSave, SensitiveDirectoryResult::kAllowed},
      {root.AppendASCII(".ssh/new_key"), HandleType::kFile,
       AccessTrigger::kSave, SensitiveDirectoryResult::kAbort},
      {home_claude.AppendASCII("settings.json"), HandleType::kFile,
       AccessTrigger::kOpen, SensitiveDirectoryResult::kAbort},
      {home_claude_desktop.AppendASCII("settings.json"), HandleType::kFile,
       AccessTrigger::kOpen, SensitiveDirectoryResult::kAbort},
      {git_hooks.AppendASCII("pre-commit"), HandleType::kFile,
       AccessTrigger::kSave, SensitiveDirectoryResult::kAbort},
      {git_hooks.AppendASCII("pre-commit"), HandleType::kFile,
       AccessTrigger::kOpen, SensitiveDirectoryResult::kAllowed},
  };
  for (const auto& tc : test_cases) {
    SCOPED_TRACE(tc.path.value());
    EXPECT_EQ(
        ConfirmSensitiveEntryAccessSync(permission_context(), PathInfo(tc.path),
                                        tc.handle_type, tc.trigger),
        tc.expected);
  }

#if BUILDFLAG(IS_POSIX)
  const base::FilePath dangling_blocked = root.AppendASCII("dangling_blocked");
  const base::FilePath dangling_allowed = root.AppendASCII("dangling_allowed");
  const base::FilePath loop_a = root.AppendASCII("loop_a");
  const base::FilePath loop_b = root.AppendASCII("loop_b");
  const base::FilePath home_sub = root.AppendASCII("sub");
  const base::FilePath sub_link = allowed_dir.AppendASCII("sub_link");
  ASSERT_TRUE(base::CreateDirectory(home_sub));
  ASSERT_TRUE(base::CreateSymbolicLink(
      blocked_dir.AppendASCII("nonexistent_subdir"), dangling_blocked));
  ASSERT_TRUE(base::CreateSymbolicLink(allowed_dir.AppendASCII("missing"),
                                       dangling_allowed));
  ASSERT_TRUE(base::CreateSymbolicLink(loop_b, loop_a));
  ASSERT_TRUE(base::CreateSymbolicLink(loop_a, loop_b));
  ASSERT_TRUE(base::CreateSymbolicLink(home_sub, sub_link));
  ASSERT_TRUE(base::CreateSymbolicLink(
      base::FilePath(FILE_PATH_LITERAL("../.ssh/missing")),
      home_sub.AppendASCII("rel_dangling")));
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(dangling_blocked.AppendASCII("file.txt")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(dangling_allowed.AppendASCII("file.txt")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(loop_a.AppendASCII("new.txt")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(sub_link.AppendASCII("rel_dangling/id_rsa")),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);

  const base::FilePath blocked_sub = blocked_dir.AppendASCII("sub");
  const base::FilePath allowed_sub = allowed_dir.AppendASCII("sub");
  ASSERT_TRUE(base::CreateDirectory(blocked_sub));
  ASSERT_TRUE(base::CreateDirectory(allowed_sub));
  ASSERT_TRUE(
      base::CreateSymbolicLink(blocked_sub, allowed_dir.AppendASCII("x_blk")));
  ASSERT_TRUE(
      base::CreateSymbolicLink(allowed_sub, allowed_dir.AppendASCII("x_ok")));
  const base::FilePath dangling_parent_blocked =
      allowed_dir.AppendASCII("out_blk");
  const base::FilePath dangling_parent_allowed =
      allowed_dir.AppendASCII("out_ok");
  ASSERT_TRUE(base::CreateSymbolicLink(
      base::FilePath(FILE_PATH_LITERAL("x_blk/../new")),
      dangling_parent_blocked));
  ASSERT_TRUE(
      base::CreateSymbolicLink(base::FilePath(FILE_PATH_LITERAL("x_ok/../new")),
                               dangling_parent_allowed));
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(dangling_parent_blocked),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(dangling_parent_allowed),
                HandleType::kFile, AccessTrigger::kSave),
            SensitiveDirectoryResult::kAllowed);

  const base::FilePath real_home = root.AppendASCII("real_home");
  const base::FilePath home_link = root.AppendASCII("home_link");
  ASSERT_TRUE(base::CreateDirectory(real_home));
  ASSERT_TRUE(base::CreateSymbolicLink(real_home, home_link));
  ASSERT_TRUE(
      base::CreateSymbolicLink(allowed_dir, real_home.AppendASCII(".claude")));
  ScopedHomeDirOverride symlink_home_override = OverrideHomeDir(home_link);
  ResetBlockPath();
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(),
                PathInfo(home_link.AppendASCII(".claude/settings.json")),
                HandleType::kFile, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);
#endif  // BUILDFLAG(IS_POSIX)
}

TEST_F(ChromeFileSystemAccessPermissionContextSymbolicLinkCheckTest,
       ConfirmSensitiveEntryAccess_GitWritePathMetricsSymlink) {
  using GitWritePath = ChromeFileSystemAccessPermissionContext::GitWritePath;
  constexpr char kHistogramName[] = "Storage.FileSystemAccess.GitWritePath";

  const base::FilePath root = temp_dir_.GetPath();
  const base::FilePath repo_dir = root.AppendASCII("repo");
  const base::FilePath repo_git = repo_dir.AppendASCII(".git");
  const base::FilePath repo_objects = repo_git.AppendASCII("objects");
  const base::FilePath shared_hooks = root.AppendASCII("shared-hooks");
  ASSERT_TRUE(base::CreateDirectory(repo_objects));
  ASSERT_TRUE(base::CreateDirectory(shared_hooks));

  ScopedHomeDirOverride home_override = OverrideHomeDir(root);
  ResetBlockPath();

  const base::FilePath repo_link = root.AppendASCII("repo_link");
  CreateSymbolicLinkResult result =
      CreateSymbolicLinkForTesting(repo_dir, repo_link);
  if (result == CreateSymbolicLinkResult::kUnsupported) {
    GTEST_SKIP();
  }
  ASSERT_EQ(result, CreateSymbolicLinkResult::kSucceeded);
  const base::FilePath git_hooks = repo_git.AppendASCII("hooks");
  const base::FilePath git_info = repo_git.AppendASCII("info");
  ASSERT_EQ(CreateSymbolicLinkForTesting(shared_hooks, git_hooks),
            CreateSymbolicLinkResult::kSucceeded);
  ASSERT_EQ(CreateSymbolicLinkForTesting(repo_objects, git_info),
            CreateSymbolicLinkResult::kSucceeded);

  struct TestCase {
    // Target path to check against the sensitive-entry blocklist.
    base::FilePath path;
    // Expected result for write triggers (`kSave` and `kProgrammaticWrite`).
    SensitiveDirectoryResult expected_result;
    // Expected single histogram bucket recorded for write triggers.
    GitWritePath expected_bucket;
  };
  const TestCase kCases[] = {
      // Both normalized and pre-symlink paths match `*/.git` and are
      // allowlisted; emit only one sample.
      {repo_link.AppendASCII(".git").AppendASCII("HEAD"),
       SensitiveDirectoryResult::kAllowed, GitWritePath::kHead},
      // Blocked on the normalized path; emit one `kOtherBlocked` sample.
      {repo_link.AppendASCII(".git").AppendASCII("config"),
       SensitiveDirectoryResult::kAbort, GitWritePath::kOtherBlocked},
      // Normalized path escapes `.git`, but pre-symlink path is blocked.
      {git_hooks.AppendASCII("pre-commit"), SensitiveDirectoryResult::kAbort,
       GitWritePath::kOtherBlocked},
      // Normalized path resolves to allowlisted `objects/`, while pre-symlink
      // path is blocked `info/`; prefer the blocking bucket once.
      {git_info.AppendASCII("ab"), SensitiveDirectoryResult::kAbort,
       GitWritePath::kOtherBlocked},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.path.value());
    for (AccessTrigger write_trigger :
         {AccessTrigger::kSave, AccessTrigger::kProgrammaticWrite}) {
      base::HistogramTester histograms;
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(test_case.path),
                    HandleType::kFile, write_trigger),
                test_case.expected_result);
      histograms.ExpectUniqueSample(kHistogramName, test_case.expected_bucket,
                                    1);
    }
  }
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_DangerousFile) {
  base::FilePath home_dir = temp_dir_.GetPath().AppendASCII("home");
  ScopedHomeDirOverride home_override = OverrideHomeDir(home_dir);

  // Saving files with a harmless extension should be allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.txt")),
          HandleType::kFile, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAllowed);
  // Saving files with a dangerous extension should show a prompt.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.swf")),
          HandleType::kFile, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAbort);
  // Files with a dangerous extension from no user action should be allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.swf")),
          HandleType::kFile, AccessTrigger::kProgrammaticRead),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.swf")),
          HandleType::kFile, AccessTrigger::kProgrammaticWrite),
      SensitiveDirectoryResult::kAllowed);
  // Opening files with a dangerous extension should be allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.swf")),
          HandleType::kFile, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);
  // Opening files with a dangerous compound extension should show a prompt.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.txt.swf")),
          HandleType::kFile, AccessTrigger::kSave),
      SensitiveDirectoryResult::kAbort);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.txt.swf")),
          HandleType::kFile, AccessTrigger::kProgrammaticRead),
      SensitiveDirectoryResult::kAllowed);
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(home_dir.AppendASCII("test.txt.swf")),
          HandleType::kFile, AccessTrigger::kProgrammaticWrite),
      SensitiveDirectoryResult::kAllowed);
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/465668234): This test is disabled on Android because
// `NormalizeFilePath` fails for non-existent paths on Android (where
// `/data/user/0` is a symlink to `/data/data`), causing a mismatch between the
// normalized rule and the un-normalized checked path.
// We add this test as a protection in case the big refactoring in
// http://crrev.com/c/7665590 breaks the `ConfirmSensitiveEntryAccess()` logic.
// Even without Android, it serves the purpose.
#define MAYBE_ConfirmSensitiveEntryAccess_AllPlatformBlockedPaths \
  DISABLED_ConfirmSensitiveEntryAccess_AllPlatformBlockedPaths
#else
#define MAYBE_ConfirmSensitiveEntryAccess_AllPlatformBlockedPaths \
  ConfirmSensitiveEntryAccess_AllPlatformBlockedPaths
#endif
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       MAYBE_ConfirmSensitiveEntryAccess_AllPlatformBlockedPaths) {
  struct TestCase {
    int base_path_key;
    const base::FilePath::CharType* path;
    bool block_all_children;
    bool block_nested_directories;
  };

  constexpr const int kNoBasePathKey = -1;

  static const TestCase kTestCases[] = {
      // Common
      {base::DIR_HOME, nullptr, false, false},
      {base::DIR_USER_DESKTOP, nullptr, false, false},
      {chrome::DIR_USER_DOCUMENTS, nullptr, false, false},
      {chrome::DIR_DEFAULT_DOWNLOADS, nullptr, false, false},
      {chrome::DIR_DEFAULT_DOWNLOADS_SAFE, nullptr, false, false},
      {base::DIR_EXE, nullptr, true, false},
      {base::DIR_MODULE, nullptr, true, false},
      {base::DIR_ASSETS, nullptr, true, false},
      {chrome::DIR_USER_DATA, nullptr, true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".ssh"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".gnupg"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".config"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".cache"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".bash_profile"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".bash_login"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".bashrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".profile"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".zshenv"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".zprofile"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".zshrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".zlogin"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("bin"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".vim"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("vimfiles"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".vimrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("_vimrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".gvimrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("_gvimrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".exrc"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("_exrc"), true, false},

#if BUILDFLAG(IS_WIN)
      {base::DIR_PROGRAM_FILES, nullptr, true, false},
      {base::DIR_PROGRAM_FILESX86, nullptr, true, false},
      {base::DIR_PROGRAM_FILES6432, nullptr, true, false},
      {base::DIR_WINDOWS, nullptr, true, false},
      {base::DIR_ROAMING_APP_DATA, nullptr, true, false},
      {base::DIR_LOCAL_APP_DATA, nullptr, true, false},
      {base::DIR_COMMON_APP_DATA, nullptr, true, false},
      {base::DIR_IE_INTERNET_CACHE, nullptr, false, true},
      {chrome::DIR_USER_DOCUMENTS, FILE_PATH_LITERAL("WindowsPowerShell"), true,
       false},
      {chrome::DIR_USER_DOCUMENTS, FILE_PATH_LITERAL("PowerShell"), true,
       false},
#endif

#if BUILDFLAG(IS_MAC)
      {kNoBasePathKey, FILE_PATH_LITERAL("/dev"), true, false},
      {base::DIR_APP_DATA, nullptr, true, false},
      {chrome::DIR_OUTER_BUNDLE, nullptr, true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("Applications"), true, false},
      {kNoBasePathKey, FILE_PATH_LITERAL("/Applications"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("Library"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("Library/CloudStorage"), false, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("Library/Containers"), false, false},
      {base::DIR_HOME, FILE_PATH_LITERAL("Library/Mobile Documents"), false,
       false},
      {base::DIR_HOME,
       FILE_PATH_LITERAL("Library/Mobile Documents/com~apple~CloudDocs"), false,
       false},
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
      {kNoBasePathKey, FILE_PATH_LITERAL("/dev"), true, false},
      {kNoBasePathKey, FILE_PATH_LITERAL("/proc"), true, false},
      {kNoBasePathKey, FILE_PATH_LITERAL("/sys"), true, false},
      {kNoBasePathKey, FILE_PATH_LITERAL("/boot"), true, false},
      {kNoBasePathKey, FILE_PATH_LITERAL("/etc"), true, false},
      {kNoBasePathKey, FILE_PATH_LITERAL("/run"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".dbus"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".local/share"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".fonts.conf"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".fonts.conf.d"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".fontconfig"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".fonts"), true, false},
      {base::DIR_HOME, FILE_PATH_LITERAL(".pki"), true, false},
      {base::DIR_CACHE, nullptr, true, false},
#endif

#if BUILDFLAG(IS_ANDROID)
      {base::DIR_ANDROID_APP_DATA, nullptr, true, false},
#endif
  };

  for (const auto& test_case : kTestCases) {
    base::FilePath base_path;
    base::ScopedTempDir case_temp_dir;
    std::unique_ptr<base::ScopedPathOverride> path_override;
    std::unique_ptr<ScopedHomeDirOverride> home_override_ptr;

    if (test_case.base_path_key != kNoBasePathKey) {
      ASSERT_TRUE(case_temp_dir.CreateUniqueTempDir());
      base_path = case_temp_dir.GetPath();
      if (test_case.base_path_key == base::DIR_HOME) {
        home_override_ptr.reset(
            new ScopedHomeDirOverride(OverrideHomeDir(base_path)));
      } else {
        path_override = std::make_unique<base::ScopedPathOverride>(
            test_case.base_path_key, base_path, true, true);
      }
    } else {
      base_path = base::FilePath(test_case.path);
    }
    ResetBlockPath();

    base::FilePath path_to_check = base_path;
    if (test_case.base_path_key != kNoBasePathKey && test_case.path) {
      path_to_check = base_path.Append(test_case.path);
    }

    EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                  permission_context(), PathInfo(path_to_check),
                  HandleType::kDirectory, AccessTrigger::kOpen),
              SensitiveDirectoryResult::kAbort)
        << "Failed for " << path_to_check.value();

    base::FilePath child_file = path_to_check.AppendASCII("child_file");
    base::FilePath child_dir = path_to_check.AppendASCII("child_dir");

    if (test_case.block_all_children) {
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAbort)
          << "Failed for " << child_file.value();
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_dir),
                    HandleType::kDirectory, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAbort)
          << "Failed for " << child_dir.value();
    } else if (test_case.block_nested_directories) {
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAllowed)
          << "Failed for " << child_file.value();
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_dir),
                    HandleType::kDirectory, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAbort)
          << "Failed for " << child_dir.value();
    } else {
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_file),
                    HandleType::kFile, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAllowed)
          << "Failed for " << child_file.value();
      EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                    permission_context(), PathInfo(child_dir),
                    HandleType::kDirectory, AccessTrigger::kOpen),
                SensitiveDirectoryResult::kAllowed)
          << "Failed for " << child_dir.value();
    }
  }
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CanObtainWritePermission_ContentSettingAsk) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_ASK);
  EXPECT_TRUE(permission_context()->CanObtainWritePermission(kTestOrigin));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CanObtainWritePermission_ContentSettingsBlock) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(permission_context()->CanObtainWritePermission(kTestOrigin));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CanObtainWritePermission_ContentSettingAllow) {
  // chrome:// scheme is whitelisted, but we can't set the default content
  // setting here because `ALLOW` is not an acceptable option.
  EXPECT_TRUE(permission_context()->CanObtainWritePermission(kChromeOrigin));
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
TEST_F(ChromeFileSystemAccessPermissionContextTest, IsFileTypeDangerous) {
  safe_browsing::FileTypePoliciesTestOverlay scoped_dangerous =
      safe_browsing::ScopedMarkAllFilesDangerousForTesting();

  const base::FilePath kPath(FILE_PATH_LITERAL("/foo/bar.dll"));
  EXPECT_TRUE(permission_context()->IsFileTypeDangerous(kPath));
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

TEST_F(ChromeFileSystemAccessPermissionContextTest, PolicyReadGuardPermission) {
  auto* prefs = profile()->GetTestingPrefService();
  prefs->SetManagedPref(prefs::kManagedDefaultFileSystemReadGuardSetting,
                        std::make_unique<base::Value>(CONTENT_SETTING_BLOCK));

  EXPECT_FALSE(permission_context()->CanObtainReadPermission(kTestOrigin));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       PolicyWriteGuardPermission) {
  auto* prefs = profile()->GetTestingPrefService();
  prefs->SetManagedPref(prefs::kManagedDefaultFileSystemWriteGuardSetting,
                        std::make_unique<base::Value>(CONTENT_SETTING_BLOCK));

  EXPECT_FALSE(permission_context()->CanObtainWritePermission(kTestOrigin));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, PolicyReadAskForUrls) {
  // Set the default to `BLOCK` so that the policy being tested overrides it.
  auto* prefs = profile()->GetTestingPrefService();
  prefs->SetManagedPref(prefs::kManagedDefaultFileSystemReadGuardSetting,
                        std::make_unique<base::Value>(CONTENT_SETTING_BLOCK));
  prefs->SetManagedPref(
      prefs::kManagedFileSystemReadAskForUrls,
      base::test::ParseJsonList("[\"" + kTestOrigin.Serialize() + "\"]"));

  EXPECT_TRUE(permission_context()->CanObtainReadPermission(kTestOrigin));
  EXPECT_FALSE(permission_context()->CanObtainReadPermission(kTestOrigin2));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, PolicyReadBlockedForUrls) {
  auto* prefs = profile()->GetTestingPrefService();
  prefs->SetManagedPref(
      prefs::kManagedFileSystemReadBlockedForUrls,
      base::test::ParseJsonList("[\"" + kTestOrigin.Serialize() + "\"]"));

  EXPECT_FALSE(permission_context()->CanObtainReadPermission(kTestOrigin));
  EXPECT_TRUE(permission_context()->CanObtainReadPermission(kTestOrigin2));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, PolicyWriteAskForUrls) {
  // Set the default to `BLOCK` so that the policy being tested overrides it.
  auto* prefs = profile()->GetTestingPrefService();
  prefs->SetManagedPref(prefs::kManagedDefaultFileSystemWriteGuardSetting,
                        std::make_unique<base::Value>(CONTENT_SETTING_BLOCK));
  prefs->SetManagedPref(
      prefs::kManagedFileSystemWriteAskForUrls,
      base::test::ParseJsonList("[\"" + kTestOrigin.Serialize() + "\"]"));

  EXPECT_TRUE(permission_context()->CanObtainWritePermission(kTestOrigin));
  EXPECT_FALSE(permission_context()->CanObtainWritePermission(kTestOrigin2));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, PolicyWriteBlockedForUrls) {
  auto* prefs = profile()->GetTestingPrefService();
  prefs->SetManagedPref(
      prefs::kManagedFileSystemWriteBlockedForUrls,
      base::test::ParseJsonList("[\"" + kTestOrigin.Serialize() + "\"]"));

  EXPECT_FALSE(permission_context()->CanObtainWritePermission(kTestOrigin));
  EXPECT_TRUE(permission_context()->CanObtainWritePermission(kTestOrigin2));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, GetLastPickedDirectory) {
  auto file_info = permission_context()->GetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId);
  EXPECT_EQ(file_info.path, base::FilePath());
  EXPECT_EQ(file_info.type, PathType::kLocal);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, SetLastPickedDirectory) {
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            base::FilePath());

  permission_context()->SetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId, kTestPathInfo);
  auto path_info = permission_context()->GetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId);
  EXPECT_EQ(path_info, kTestPathInfo);

  PathInfo updated(PathType::kExternal, path_info.path.AppendASCII("baz"));
  permission_context()->SetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId, updated);
  auto new_path_info = permission_context()->GetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId);
  EXPECT_EQ(new_path_info, updated);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       SetLastPickedDirectory_DefaultId) {
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            base::FilePath());

  // Call `SetLastPickedDirectory` with `kTestStartingDirectoryId`.
  permission_context()->SetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId, kTestPathInfo);
  auto path_info = permission_context()->GetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId);
  EXPECT_EQ(path_info, kTestPathInfo);

  // Call `SetLastPickedDirectory` with an empty (default) ID.
  auto new_id = std::string();
  PathInfo updated(PathType::kExternal, path_info.path.AppendASCII("baz"));
  permission_context()->SetLastPickedDirectory(kTestOrigin, new_id, updated);
  auto new_path_info =
      permission_context()->GetLastPickedDirectory(kTestOrigin, new_id);
  EXPECT_EQ(new_path_info, updated);

  // Confirm that the original ID can still be retrieved as it was previously.
  auto old_path_info = permission_context()->GetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId);
  EXPECT_EQ(old_path_info, kTestPathInfo);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, LimitNumberOfIds) {
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            base::FilePath());

  permission_context()->SetMaxIdsPerOriginForTesting(3);

  // The default path should NOT be evicted.
  auto default_id = std::string();
  auto default_path = base::FilePath::FromUTF8Unsafe("default");

  std::string id1("1");
  auto path1 = base::FilePath::FromUTF8Unsafe("path1");
  std::string id2("2");
  auto path2 = base::FilePath::FromUTF8Unsafe("path2");
  std::string id3("3");
  auto path3 = base::FilePath::FromUTF8Unsafe("path3");
  std::string id4("4");
  auto path4 = base::FilePath::FromUTF8Unsafe("path4");

  // Set the path using the default ID. This should NOT be evicted.
  permission_context()->SetLastPickedDirectory(kTestOrigin, default_id,
                                               PathInfo(default_path));
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, default_id)
                .path,
            default_path);

  // Set the maximum number of IDs. Only set IDs should return non-empty paths.
  permission_context()->SetLastPickedDirectory(kTestOrigin, id1,
                                               PathInfo(path1));
  Advance(base::Minutes(1));
  permission_context()->SetLastPickedDirectory(kTestOrigin, id2,
                                               PathInfo(path2));
  Advance(base::Minutes(1));
  permission_context()->SetLastPickedDirectory(kTestOrigin, id3,
                                               PathInfo(path3));
  Advance(base::Minutes(1));
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id1).path,
            path1);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id2).path,
            path2);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id3).path,
            path3);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id4).path,
            base::FilePath());  // Unset.

  // Once the fourth id has been set, only `id1` should be evicted.
  permission_context()->SetLastPickedDirectory(kTestOrigin, id4,
                                               PathInfo(path4));
  Advance(base::Minutes(1));
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id1).path,
            base::FilePath());  // Unset.
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id2).path,
            path2);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id3).path,
            path3);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id4).path,
            path4);

  // Reset `id1`, evicting `id2`.
  permission_context()->SetLastPickedDirectory(kTestOrigin, id1,
                                               PathInfo(path1));
  Advance(base::Minutes(1));
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id1).path,
            path1);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id2).path,
            base::FilePath());  // Unset.
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id3).path,
            path3);
  EXPECT_EQ(permission_context()->GetLastPickedDirectory(kTestOrigin, id4).path,
            path4);

  // Ensure that the default path was not evicted.
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, default_id)
                .path,
            default_path);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       SetLastPickedDirectory_NewPermissionContext) {
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            base::FilePath());

  const base::FilePath path = base::FilePath(FILE_PATH_LITERAL("/baz/bar"));

  permission_context()->SetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId, PathInfo(path));
  ASSERT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            path);

  TestFileSystemAccessPermissionContext new_permission_context(
      browser_context(), task_environment_.GetMockClock());
  EXPECT_EQ(new_permission_context
                .GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            path);

  auto new_path = path.AppendASCII("foo");
  new_permission_context.SetLastPickedDirectory(
      kTestOrigin, kTestStartingDirectoryId, PathInfo(new_path));
  EXPECT_EQ(permission_context()
                ->GetLastPickedDirectory(kTestOrigin, kTestStartingDirectoryId)
                .path,
            new_path);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWellKnownDirectoryPath_Base_OK) {
  base::ScopedPathOverride user_desktop_override(
      base::DIR_USER_DESKTOP, temp_dir_.GetPath(), true, true);
  EXPECT_EQ(permission_context()->GetWellKnownDirectoryPath(
                blink::mojom::WellKnownDirectory::kDirDesktop, kTestOrigin),
            temp_dir_.GetPath());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWellKnownDirectoryPath_Chrome_OK) {
  base::ScopedPathOverride user_documents_override(
      chrome::DIR_USER_DOCUMENTS, temp_dir_.GetPath(), true, true);
  EXPECT_EQ(permission_context()->GetWellKnownDirectoryPath(
                blink::mojom::WellKnownDirectory::kDirDocuments, kTestOrigin),
            temp_dir_.GetPath());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWellKnownDirectoryPath_Pdf_Downloads) {
  base::FilePath expected_downloads = temp_dir_.GetPath();
  DownloadPrefs::FromBrowserContext(browser_context())
      ->SkipSanitizeDownloadTargetPathForTesting();
  DownloadPrefs::FromBrowserContext(browser_context())
      ->SetDownloadPath(temp_dir_.GetPath());

#if BUILDFLAG(IS_ANDROID)
  // Android always uses the system Download directory (/storage/emulated/...).
  ASSERT_TRUE(base::android::GetDownloadsDirectory(&expected_downloads));
#endif
  EXPECT_EQ(permission_context()->GetWellKnownDirectoryPath(
                blink::mojom::WellKnownDirectory::kDirDownloads, kPdfOrigin),
            expected_downloads);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InitialState_LoadFromStorage) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InitialState_Open_File) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));
}
#endif

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InitialState_Open_Directory) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InitialState_ProgrammaticRead) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InitialState_ProgrammaticWrite) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticWrite);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_LoadFromStorage) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_Open_File) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_Open_Directory) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_ProgrammaticRead) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_ProgrammaticWrite) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticWrite);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_ProgrammaticWrite_Directory) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kProgrammaticWrite);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_WritableImplicitState) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // The existing grant should not change if the permission is blocked globally.
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // Getting a grant for the same file again should also not change the grant,
  // even though asking for more permissions is blocked globally.
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_WriteGrantedChangesExistingGrant) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant1 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto grant3 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  // All grants should be equivalent, and should be granted and persisted.
  EXPECT_EQ(grant1, grant2);
  EXPECT_EQ(grant1, grant3);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    ChromeFileSystemAccessPermissionContextNoPersistenceTest,
    GetWritePermissionGrant_GrantIsRevokedWhenNoLongerUsed_NoPersistentPermissions) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  grant.reset();
  // After reset, the grant should go be cleared, and the new grant request is
  // in the `ASK` state.
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_GrantIsAutoGrantedViaPersistentPermissions) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  // A valid persisted permission should be created.
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);

  // Permission should be auto-granted here via the persisted permission.
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(),
            PermissionRequestOutcome::kGrantedByPersistentPermission);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       IsValidObject_GrantsWithDeprecatedTimestampKeyAreNotValidObjects) {
  // Create a placeholder grant for testing, containing a
  // 'kDeprecatedPermissionLastUsedTimeKey' key, which should render the
  // permission object invalid.
  base::DictValue grant;
  grant.Set(ChromeFileSystemAccessPermissionContext::kPermissionPathKey,
            FilePathToValue(kTestPathInfo.path));
  grant.Set(kPermissionIsDirectoryKey, true);
  grant.Set(kPermissionReadableKey, true);
  grant.Set(kDeprecatedPermissionLastUsedTimeKey,
            base::TimeToValue(base::Time::Min()));
  EXPECT_FALSE(permission_context()->IsValidObject(grant));
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    GetGrantedObjectsAndConvertObjectsToGrants_GrantsAreRetainedViaPersistedPermissions) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  PathInfo kTestPath2(kTestPathInfo.path.AppendASCII("baz"));
  auto file_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto file_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto file_read_only_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kSave);
  auto grants = permission_context()->ConvertObjectsToGrants(
      permission_context()->GetGrantedObjects(kTestOrigin));
  std::vector<PathInfo> expected_file_write_grants = {kTestPathInfo};
  std::vector<PathInfo> expected_file_read_grants = {kTestPathInfo2,
                                                     kTestPathInfo};
  EXPECT_EQ(grants.file_write_grants, expected_file_write_grants);
  EXPECT_EQ(grants.file_read_grants, expected_file_read_grants);

  auto granted_paths = permission_context()->GetGrantedPaths(kTestOrigin);
  ASSERT_THAT(granted_paths, testing::SizeIs(2));
  EXPECT_EQ(kTestPathInfo2.path, granted_paths[0]);
  EXPECT_EQ(kTestPathInfo.path, granted_paths[1]);

  // Persisted permissions are retained after resetting the active grants.
  file_write_grant.reset();
  file_read_grant.reset();
  file_read_only_grant.reset();
  grants = permission_context()->ConvertObjectsToGrants(
      permission_context()->GetGrantedObjects(kTestOrigin));
  EXPECT_EQ(grants.file_write_grants, expected_file_write_grants);
  EXPECT_EQ(grants.file_read_grants, expected_file_read_grants);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetExtendedPersistedObjects) {
  PathInfo kTestPath2(kTestPathInfo.path.AppendASCII("foo"));
  const url::Origin kTestOrigin2 =
      url::Origin::Create(GURL("https://www.c.com"));
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin2);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin2, kTestPathInfo2, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_THAT(
      permission_context()->GetExtendedPersistedObjectsForTesting(kTestOrigin),
      testing::SizeIs(1));
  ASSERT_THAT(
      permission_context()->GetExtendedPersistedObjectsForTesting(kTestOrigin2),
      testing::SizeIs(1));

  // Revoke the active grant, but not the persisted permission. The granted
  // object for the given origin is not revoked.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);
  ASSERT_THAT(
      permission_context()->GetExtendedPersistedObjectsForTesting(kTestOrigin),
      testing::SizeIs(1));

  // The granted objects are updated when all of its permissions are revoked.
  permission_context()->RevokeGrants(kTestOrigin);
  ASSERT_THAT(
      permission_context()->GetExtendedPersistedObjectsForTesting(kTestOrigin),
      testing::IsEmpty());

  // An empty vector is returned when an origin does not have extended
  // permissions.
  SetContentSettingValueForOrigin(kTestOrigin2,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
  auto granted_objects_no_persistent_permissions =
      permission_context()->GetExtendedPersistedObjectsForTesting(kTestOrigin2);
  EXPECT_TRUE(granted_objects_no_persistent_permissions.empty());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InitialState_OpenAction_GlobalGuardBlocked) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  grant.reset();

  SetContentSettingValueForOrigin(kTestOrigin,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_ASK);

  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    GetWritePermissionGrant_InitialState_WritableImplicitState_GlobalGuardBlocked) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  grant.reset();

  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  SetContentSettingValueForOrigin(kTestOrigin,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_ASK);

  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    GetWritePermissionGrant_WriteGrantedChangesExistingGrant_GlobalGuardBlocked) {
  SetContentSettingValueForOrigin(kTestOrigin,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_BLOCK);

  auto grant1 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto grant3 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  // All grants should be equivalent, and have a `DENIED` state.
  EXPECT_EQ(grant1, grant2);
  EXPECT_EQ(grant1, grant3);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    GetWritePermissionGrant_GrantIsRevokedWhenNoLongerUsed_GlobalGuardBlockedBeforeNewGrant) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  grant.reset();

  // After reset, the grant should go away and the new grant request should
  // have a `DENIED` state.
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextNoPersistenceTest,
       GetGrantedObjects_NoPersistentPermissions) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  // Only one permission grant object is recorded when a given origin has both
  // read and write access for a given resource.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));

  auto granted_paths = permission_context()->GetGrantedPaths(kTestOrigin);
  ASSERT_THAT(granted_paths, testing::SizeIs(1));
  EXPECT_EQ(kTestPathInfo.path, granted_paths[0]);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetOriginsWithGrants_ForGrantedActiveGrantsOnly) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_THAT(permission_context()->GetOriginsWithGrants(), testing::SizeIs(1));

  // After grants are revoked, `GetOriginsWithGrants()` only returns origins
  // with active grants with a `GRANTED` permission status.
  permission_context()->RevokeGrants(kTestOrigin);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  ASSERT_THAT(permission_context()->GetOriginsWithGrants(), testing::SizeIs(0));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_Triggered_AfterTabBackgrounded) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  auto result =
      TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
#if BUILDFLAG(IS_ANDROID)
  // Android does not support persistent permissions and requests again.
  // TODO(crbug.com/40101963): Remove when android persisted permissions are
  // implemented.
  EXPECT_EQ(result, PermissionRequestOutcome::kUserGranted);
#else
  EXPECT_EQ(result, PermissionRequestOutcome::kGrantedByRestorePrompt);
#endif
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_Triggered_HandleLoadedFromStorage) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  // Create dormant grants that are eligible to be restored.
  // Use a directory handle, which is not auto-granted, so that later it can be
  // demonstrated that a directory handle is not able to trigger the restore
  // prompt, and will instead trigger the single-file permission prompt.
  auto grant1 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> grant1_future;
  grant1->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                            grant1_future.GetCallback());
  EXPECT_EQ(grant1_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);

  auto grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kDirectory,
      AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> grant2_future;
  grant2->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                            grant2_future.GetCallback());
  EXPECT_EQ(grant2_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  // TODO(crbug.com/40101962): Update this test to navigate away from the page,
  // instead of manually resetting the grant.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);
  grant1.reset();
  grant2.reset();

  // Get the handles from the storage (i.e. IndexedDB).
  auto grant1_from_storage = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kLoadFromStorage);
  auto grant2_from_storage = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kDirectory,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(grant1_from_storage->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(grant2_from_storage->GetStatus(), PermissionStatus::ASK);

  // `requestPermission()` on a handle from IndxedDB triggers the Restore
  // Permission prompt.
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant1_from_storage->RequestPermission(
      frame_id(), UserActivationState::kNotRequired, future.GetCallback());
#if BUILDFLAG(IS_ANDROID)
  // Android does not support persistent permissions and requests again.
  // TODO(crbug.com/40101963): Remove when android persisted permissions are
  // implemented.
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant1_from_storage->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(grant2_from_storage->GetStatus(), PermissionStatus::ASK);
#else
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kGrantedByRestorePrompt);
  EXPECT_EQ(grant1_from_storage->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(grant2_from_storage->GetStatus(), PermissionStatus::GRANTED);
#endif
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_NotTriggered_HandleNotLoadedFromStorage) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  // Create dormant grants that are eligible to be restored.
  // Use a directory handle, which is not auto-granted, so that later it can be
  // demonstrated that a directory handle is not able to trigger the restore
  // prompt and can only trigger the single-file permission flow.
  auto grant1 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> grant1_future;
  grant1->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                            grant1_future.GetCallback());
  EXPECT_EQ(grant1_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);

  auto grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kDirectory,
      AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> grant2_future;
  grant2->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                            grant2_future.GetCallback());
  EXPECT_EQ(grant2_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  // TODO(crbug.com/40101962): Update this test to navigate away from the page,
  // instead of manually resetting the grant.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);
  grant1.reset();
  grant2.reset();

  // Get the handles from the directory picker.
  auto grant1_not_from_storage = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  auto grant2_not_from_storage = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kDirectory,
      AccessTrigger::kOpen);
  EXPECT_EQ(grant1_not_from_storage->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(grant2_not_from_storage->GetStatus(), PermissionStatus::ASK);

  // Calling `requestPermission()` on a handle not loaded from IndexedDB will
  // not trigger the restore permission prompt. Only the requested handle is
  // granted permission.
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant1_not_from_storage->RequestPermission(
      frame_id(), UserActivationState::kNotRequired, future.GetCallback());
  EXPECT_NE(future.Get(), PermissionRequestOutcome::kGrantedByRestorePrompt);
  EXPECT_EQ(grant1_not_from_storage->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(grant2_not_from_storage->GetStatus(), PermissionStatus::ASK);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_NotTriggered_WhenNoDormatGrants) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  // The origin only has active grants, and no dormant grants. Therefore, the
  // origin should not grant permission via the Restore Permission prompt.
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                           future.GetCallback());
  auto permission_request_outcome = future.Get();
  EXPECT_NE(permission_request_outcome,
            PermissionRequestOutcome::kGrantedByRestorePrompt);
}

TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    RestorePermissionPrompt_NotTriggered_WhenRequestingWriteAccessToReadGrant) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  // Dormant grants exist after tabs are backgrounded for the amount of time
  // specified by the extended permissions policy.
  permission_context()->OnAllTabsInBackgroundTimerExpired(
      kTestOrigin,
      OneTimePermissionsTrackerObserver::BackgroundExpiryType::kLongTimeout);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);

  // The origin is not eligible to request permission via the restore prompt if
  // requesting write access to a file which previously had read access.
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                           future.GetCallback());
  auto permission_request_outcome = future.Get();
  EXPECT_NE(permission_request_outcome,
            PermissionRequestOutcome::kGrantedByRestorePrompt);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_NotTriggered_WhenRequestAccessToNewFile) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  // Dormant grants exist after tabs are backgrounded for the amount of time
  // specified by the extended permissions policy.
  permission_context()->OnAllTabsInBackgroundTimerExpired(
      kTestOrigin,
      OneTimePermissionsTrackerObserver::BackgroundExpiryType::kLongTimeout);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);

  // The origin is not eligible to request permission via the restore prompt if
  // requesting access to a new file (`kTestPathInfo2`).
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant2->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                            future.GetCallback());
  auto permission_request_outcome = future.Get();
  EXPECT_NE(permission_request_outcome,
            PermissionRequestOutcome::kGrantedByRestorePrompt);
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_AllowEveryTime) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  auto result =
      TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  EXPECT_EQ(result, PermissionRequestOutcome::kGrantedByRestorePrompt);
  EXPECT_EQ(permission_context()->content_settings()->GetContentSetting(
                kTestOrigin.GetURL(), kTestOrigin.GetURL(),
                ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION),
            ContentSetting::CONTENT_SETTING_ALLOW);

  // The dormant grants are now extended grants, which can be returned from
  // `GetGrantedObjects()`.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(2));

  // TODO(crbug.com/40101962): Update this test to navigate away from the page,
  // instead of manually resetting the grants.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);

  // TODO(crbug.com/40101962): Update this test to navigate away from the page,
  // instead of manually resetting the grants.
  // The granted permission objects remain, even after navigating away from the
  // page.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(2));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_AllowOnce) {
  base::HistogramTester histograms;
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED_ONCE);
  auto grant1 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  // Dormant grants exist after tabs are backgrounded for the amount of time
  // specified by the extended permissions policy.
  permission_context()->OnAllTabsInBackgroundTimerExpired(
      kTestOrigin,
      OneTimePermissionsTrackerObserver::BackgroundExpiryType::kLongTimeout);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::ASK);

  // Restore Permission prompt is triggered by calling
  // `requestPermission()` on the handle of an existing dormant grant.
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant1->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                            future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kGrantedByRestorePrompt);
  histograms.ExpectBucketCount(
      "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
      RestorePermissionPromptOutcome::kAllowedOnce, 1);
  EXPECT_NE(permission_context()->content_settings()->GetContentSetting(
                kTestOrigin.GetURL(), kTestOrigin.GetURL(),
                ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION),
            ContentSetting::CONTENT_SETTING_ALLOW);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(2));

  // TODO(crbug.com/40101962): Update this test to navigate away from the page,
  // instead of manually resetting the grants.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);
  // The granted permissions are cleared after navigating away from the page.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_Denied) {
  base::HistogramTester histograms;
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::DENIED);
  EXPECT_EQ(TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin),
            PermissionRequestOutcome::kUserDenied);
  histograms.ExpectBucketCount(
      "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
      RestorePermissionPromptOutcome::kRejected, 1);

  // Persisted grants are cleared as a result of restore prompt rejection, when
  // Extended Permissions is not enabled.
  // The origin is not embargoed when the restore prompt is rejected one time.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
  auto origin_is_embargoed =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              kTestOrigin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  EXPECT_FALSE(origin_is_embargoed);

  //  Check that the origin is placed under embargo after being ignored
  // `kDefaultDismissalsBeforeBlock` times.
  EXPECT_EQ(TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin),
            PermissionRequestOutcome::kUserDenied);
  // The origin is not embargoed after being ignored two times, when the limit
  // set by `kDefaultDismissalsBeforeBlock` is three times.
  auto origin_is_embargoed_updated =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              kTestOrigin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  EXPECT_FALSE(origin_is_embargoed_updated);
  // The origin is embargoed, after reaching the ignore limit set by
  // `kDefaultDismissalsBeforeBlock`.
  EXPECT_EQ(TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin),
            PermissionRequestOutcome::kUserDenied);
  auto origin_is_embargoed_after_rejection_limit =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              kTestOrigin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  EXPECT_TRUE(origin_is_embargoed_after_rejection_limit);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/40101963): Enable when android webapps integration is done.
#if !BUILDFLAG(IS_ANDROID)

class ChromeFileSystemAccessPermissionContextTestWithWebApp
    : public ChromeFileSystemAccessPermissionContextTest {
 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration fake_os_integration_;
};

TEST_F(ChromeFileSystemAccessPermissionContextTestWithWebApp,
       OnWebAppInstalled) {
  // Create a persisted grant for `kTestOrigin`.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));

  // Install a web app for `kTestOrigin`.
  const GURL kTestOriginUrl = GURL("https://example.com");
  web_app::test::InstallDummyWebApp(profile(), "Test App", kTestOriginUrl);

  // When extended permissions is not enabled, the persistent grants are
  // revoked and the grant status is set to current.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
  EXPECT_EQ(
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin),
      PersistedGrantStatus::kCurrent);
}

TEST_F(ChromeFileSystemAccessPermissionContextTestWithWebApp,
       OnWebAppInstalled_WithCurrentGrants) {
  // Create current, persisted grants by triggering the restore prompt and
  // accepting it.
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(2));

  // Install a web app for `kTestOrigin`.
  const GURL kTestOriginUrl = GURL("https://example.com");
  web_app::test::InstallDummyWebApp(profile(), "Test App", kTestOriginUrl);

  // When extended permissions is not enabled and a web app is installed when
  // the grant status is current, the persisted grants are not revoked.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(2));
}

TEST_F(ChromeFileSystemAccessPermissionContextTestWithWebApp,
       OnWebAppInstalled_ExtendedPermissionsEnabled) {
  // Enable extended permissions.
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Create a persisted grant for `kTestOrigin`.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));

  // Install a web app for `kTestOrigin`.
  const GURL kTestOriginUrl = GURL("https://example.com");
  web_app::test::InstallDummyWebApp(profile(), "Test App", kTestOriginUrl);

  // When extended permissions is enabled, the persisted grants are not
  // revoked and the persisted grant type remains 'extended'.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));
  EXPECT_EQ(permission_context()->GetPersistedGrantTypeForTesting(kTestOrigin),
            PersistedGrantType::kExtended);
}

TEST_F(ChromeFileSystemAccessPermissionContextTestWithWebApp,
       OnWebAppUninstalled_WithPeristentAndActiveGrants) {
  const PathInfo kTestPathInfo2(FILE_PATH_LITERAL("/a/b"));
  // Install a web app for `kTestOrigin`.
  const GURL kTestOriginUrl = GURL("https://example.com");
  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Test App", kTestOriginUrl);

  // Create a grant, then revoke its active permissions.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);

  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);

  // Create another grant, with granted active permissions.
  auto read_grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(2));

  // Uninstall the web app for `kTestOrigin`.
  web_app::test::UninstallWebApp(profile(), app_id);

  // After the web app is uninstalled, persistent grants are cleared and
  // re-created off of the granted active grants set.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));
}

TEST_F(ChromeFileSystemAccessPermissionContextTestWithWebApp,
       OnWebAppUninstalled_NoGrantedActiveGrants) {
  // Install a web app for `kTestOrigin`.
  const GURL kTestOriginUrl = GURL("https://example.com");
  const webapps::AppId app_id =
      web_app::test::InstallDummyWebApp(profile(), "Test App", kTestOriginUrl);

  // Create a persistent grant, and revoke its active permissions.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));
  EXPECT_EQ(
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin),
      PersistedGrantStatus::kLoaded);

  // Uninstall the web app for `kTestOrigin`, while there are persistent grants
  // and no granted active grants.
  web_app::test::UninstallWebApp(profile(), app_id);

  // The grant status is set to current, and the persistent grants are revoked.
  // The persisted grants are not re-created because there were no granted
  // active grants at the time the web app was uninstalled.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
  EXPECT_EQ(
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin),
      PersistedGrantStatus::kCurrent);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ToggleExtendedPermissionByUser) {
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);

  EXPECT_FALSE(permission_context()->OriginHasExtendedPermission(kTestOrigin));
  EXPECT_EQ(
      PersistedGrantStatus::kLoaded,
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin));

  // The persisted grant status and content setting are updated after the user
  // opts into extended permissions.
  permission_context()->SetOriginExtendedPermissionByUser(kTestOrigin);
  EXPECT_TRUE(permission_context()->OriginHasExtendedPermission(kTestOrigin));
  EXPECT_EQ(
      PersistedGrantStatus::kCurrent,
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin));

  // Calling `SetOriginExtendedPermissionByUser` again results in the same
  // state.
  permission_context()->SetOriginExtendedPermissionByUser(kTestOrigin);
  EXPECT_TRUE(permission_context()->OriginHasExtendedPermission(kTestOrigin));
  EXPECT_EQ(
      PersistedGrantStatus::kCurrent,
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin));

  // Extended permissions are removed when the user opts out, and the
  // persisted grants remain current.
  permission_context()->RemoveOriginExtendedPermissionByUser(kTestOrigin);
  EXPECT_FALSE(permission_context()->OriginHasExtendedPermission(kTestOrigin));
  EXPECT_EQ(
      PersistedGrantStatus::kCurrent,
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin));

  // Calling `RemoveOriginExtendedPermissionByUser` again results in the same
  // state.
  permission_context()->RemoveOriginExtendedPermissionByUser(kTestOrigin);
  EXPECT_FALSE(permission_context()->OriginHasExtendedPermission(kTestOrigin));
  EXPECT_EQ(
      PersistedGrantStatus::kCurrent,
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RestorePermissionPrompt_Ignored) {
  base::HistogramTester histograms;
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::IGNORED);
  auto result =
      TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  histograms.ExpectBucketCount(
      "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
      RestorePermissionPromptOutcome::kIgnored, 1);
  EXPECT_EQ(result, PermissionRequestOutcome::kRequestAborted);

  // Persisted grants are cleared by ignoring the restore prompt.
  // The origin is not embargoed on first ignore.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
  auto origin_is_embargoed =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              kTestOrigin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  EXPECT_FALSE(origin_is_embargoed);

  // The origin is placed under embargo after being ignored
  // `kDefaultIgnoresBeforeBlock` times.
  result = TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  EXPECT_EQ(result, PermissionRequestOutcome::kRequestAborted);
  result = TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  EXPECT_EQ(result, PermissionRequestOutcome::kRequestAborted);
  // The origin is not embargoed after being ignored three times, when the
  // limit set by `kDefaultIgnoresBeforeBlock` is four times.
  auto origin_is_embargoed_updated =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              kTestOrigin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  EXPECT_FALSE(origin_is_embargoed_updated);

  // The origin is embargoed, after reaching the ignore limit set by
  // `kDefaultIgnoresBeforeBlock`.
  result = TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  EXPECT_EQ(result, PermissionRequestOutcome::kRequestAborted);
  auto origin_is_embargoed_after_ignore_limit =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              kTestOrigin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  EXPECT_TRUE(origin_is_embargoed_after_ignore_limit);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/40101962): Expand upon this test case to cover checking that
// dormant grants are not revoked, when backgrounded dormant grants exist.
// Currently, there is no method to retrieve dormant grants, for testing
// purposes.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       OnLastPageFromOriginClosed) {
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));
  // When the last tab for an origin is closed or navigated away from,
  // while there are loaded grants, both the active and persistent grants
  // are revoked.
  permission_context()->OnLastPageFromOriginClosed(kTestOrigin);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::ASK);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       OnLastPageFromOriginClosed_PersistedGrantStatusUpdated) {
  // Create a current grant by triggering the restore prompt, and accepting it.
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  EXPECT_EQ(
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin),
      PersistedGrantStatus::kCurrent);
  // The grant status is updated to loaded, as a result of the last tab being
  // navigated away from.
  permission_context()->OnLastPageFromOriginClosed(kTestOrigin);
  EXPECT_EQ(
      permission_context()->GetPersistedGrantStatusForTesting(kTestOrigin),
      PersistedGrantStatus::kLoaded);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       OnLastPageFromOriginClosed_HasExtendedPermissions) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  base::test::TestFuture<PermissionRequestOutcome> future;
  write_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                 future.GetCallback());
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));
  // When the last tab for an origin is closed or navigated away from, while
  // extended permissions is enabled, the grants are not cleared.
  permission_context()->OnLastPageFromOriginClosed(kTestOrigin);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::SizeIs(1));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    ChromeFileSystemAccessPermissionContextNoPersistenceTest,
    GetWritePermissionGrant_GrantIsRevokedWhenNoLongerUsed_GlobalGuardBlockedAfterNewGrant_NoPersistentPermissions) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  // Revoke the active and persisted permissions.
  permission_context()->RevokeGrants(kTestOrigin);
  grant.reset();
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // After resetting the grant, the granted object should not exist, and the
  // new grant request should be in the `ASK` state.
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());

  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  // After the guard is blocked, the permission status for the grant is
  // unchanged.
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    GetWritePermissionGrant_GrantIsRevokedWhenNoLongerUsed_GlobalGuardBlockedAfterNewGrant_HasPersistentPermissions) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  // Revoke active and persisted permissions.
  permission_context()->RevokeGrants(kTestOrigin);
  grant.reset();
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // After reset, the grant should be cleared and the new grant request should
  // be in the `ASK` state.
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);

  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  // After the guard is blocked, the permission status for the `grant` should
  // remain unchanged.
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InheritFromAncestor) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto dir_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future;
  dir_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));

  // A file in `dir_path`'s directory should have auto-granted permissions.
  PathInfo file_path(kTestPathInfo.path.AppendASCII("baz"));
  auto file_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_path, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path, HandleType::kFile, GrantType::kRead));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InheritFromAncestor) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto dir_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future;
  dir_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // A file in `dir_path`'s directory should be auto-granted permissions.
  PathInfo file_path(kTestPathInfo.path.AppendASCII("baz"));
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       DoNotInheritFromAncestorOfOppositeType) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto dir_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future;
  dir_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));

  // `dir_path` already has read permission while we're asking for write
  // permission, so the permission is not auto-granted.
  PathInfo file_path(kTestPathInfo.path.AppendASCII("baz"));
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_InheritFromPersistedAncestor) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto dir_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future;
  dir_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));

  // Remove the active grant, but not the persisted permission.
  dir_grant.reset();

  // A file in `dir_path`'s directory should not be granted permission until
  // permission is explicitly requested.
  PathInfo file_path(kTestPathInfo.path.AppendASCII("baz"));
  auto file_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_path, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future2;
  file_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                future2.GetCallback());
  EXPECT_EQ(future2.Get(),
            PermissionRequestOutcome::kGrantedByAncestorPersistentPermission);
  // Age should not be recorded if granted via an ancestor's permission.
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path, HandleType::kFile, GrantType::kRead));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_InheritFromPersistedAncestor) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto dir_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future;
  dir_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // Remove the active grant, but not the persisted permission.
  dir_grant.reset();

  // A file in `dir_path`'s directory should not be granted permission until
  // permission is explicitly requested.
  PathInfo file_path(kTestPathInfo.path.AppendASCII("baz"));
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future2;
  file_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                future2.GetCallback());
  EXPECT_EQ(future2.Get(),
            PermissionRequestOutcome::kGrantedByAncestorPersistentPermission);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       DoNotInheritFromPersistedAncestorOfOppositeType) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto dir_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future;
  dir_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));

  // Remove the active grant, but not the persisted permission.
  dir_grant.reset();

  // `dir_path` has read permission while we're asking for write permission,
  // so do not auto-grant the permission and do not grant via persisted
  // permission.
  PathInfo file_path(kTestPathInfo.path.AppendASCII("baz"));
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::ASK);
  base::test::TestFuture<PermissionRequestOutcome> future2;
  file_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                future2.GetCallback());
  EXPECT_EQ(future2.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path, HandleType::kFile, GrantType::kWrite));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       PersistedPermission_RevokeGrantByFilePath) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  permission_context()->RevokeGrant(kTestOrigin, kTestPathInfo.path);
  auto updated_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(updated_grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       PersistedPermission_NotAccessibleIfContentSettingBlock) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);

  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  // After the guard is blocked, the permission status for the `grant` should
  // remain unchanged and the persisted permission should not be accessible.
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       PersistedPermission_ReadWriteGrants) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Grant the write access.
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kSave);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // Deny the read access.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::DENIED);
  base::test::TestFuture<PermissionRequestOutcome> future;
  read_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserDenied);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));

  // Denying read access should not remove write access.
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_ClearOutdatedDormantGrants) {
  // If the restore permission prompt is not triggered when requesting
  // permission, dormant grants should be cleared such that old dormant grants
  // are not carried over to the next session.
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  // Create a persisted grant by granting a directory handle.
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  // Navigate away so that the persisted grant becomes dormant.
  // TODO(crbug.com/40101962): Update this test to navigate away from the page,
  // instead of manually resetting the grant.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);

  // On a revisit, requesting permission does not trigger the restore permission
  // prompt, as there is no dormant grant.
  base::test::TestFuture<PermissionRequestOutcome> future2;
  grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                           future2.GetCallback());
  EXPECT_NE(future2.Get(), PermissionRequestOutcome::kGrantedByRestorePrompt);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_Dismissed) {
  base::HistogramTester histograms;
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::DISMISSED);
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto result =
      TriggerRestorePermissionPromptAfterBeingBackgrounded(kTestOrigin);
  EXPECT_EQ(result, PermissionRequestOutcome::kUserDismissed);
  histograms.ExpectBucketCount(
      "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
      RestorePermissionPromptOutcome::kDismissed, 1);

  // The grant status should change as a result of dismissal.
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, RequestPermission_Granted) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest, RequestPermission_Denied) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::DENIED);
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserDenied);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

// `RequestPermissionForPickerAcceptedByDevTools()` requests the permissions
// that directly follow a directory picker answered by a DevTools client. It
// grants the permission where `RequestPermission()` would show the prompt.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermissionForPickerAcceptedByDevTools_Granted) {
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  ASSERT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);
  ASSERT_EQ(write_grant->GetStatus(), PermissionStatus::ASK);

  // A prompt is dismissed, see `SetUp()`.
  base::test::TestFuture<PermissionRequestOutcome> prompt_future;
  read_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                prompt_future.GetCallback());
  ASSERT_EQ(prompt_future.Get(), PermissionRequestOutcome::kUserDismissed);
  ASSERT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);

  base::test::TestFuture<PermissionRequestOutcome> read_future;
  read_grant->RequestPermissionForPickerAcceptedByDevTools(
      frame_id(), read_future.GetCallback());
  EXPECT_EQ(read_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::GRANTED);

  base::test::TestFuture<PermissionRequestOutcome> write_future;
  write_grant->RequestPermissionForPickerAcceptedByDevTools(
      frame_id(), write_future.GetCallback());
  EXPECT_EQ(write_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);
}

TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    RequestPermissionForPickerAcceptedByDevTools_WriteBlockedByContentSetting) {
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  ASSERT_EQ(write_grant->GetStatus(), PermissionStatus::ASK);
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  base::test::TestFuture<PermissionRequestOutcome> future;
  write_grant->RequestPermissionForPickerAcceptedByDevTools(
      frame_id(), future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kBlockedByContentSetting);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::DENIED);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermissionForPickerAcceptedByDevTools_ThirdPartyFrame) {
  content::RenderFrameHost* child_frame =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("child");
  child_frame = content::NavigationSimulator::NavigateAndCommitFromDocument(
      kTestOrigin2.GetURL(), child_frame);

  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin2, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kOpen);
  ASSERT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);

  base::test::TestFuture<PermissionRequestOutcome> future;
  read_grant->RequestPermissionForPickerAcceptedByDevTools(
      child_frame->GetGlobalId(), future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kThirdPartyContext);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermissionForPickerAcceptedByDevTools_NoRequestManager) {
  // A `WebContents` that is not in a tab has no request manager, so
  // `RequestPermission()` cannot show a prompt for it either.
  std::unique_ptr<content::WebContents> tabless_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContentsTester::For(tabless_contents.get())
      ->NavigateAndCommit(kTestOrigin.GetURL());
  ASSERT_FALSE(FileSystemAccessPermissionRequestManager::FromWebContents(
      tabless_contents.get()));

  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  ASSERT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);

  base::test::TestFuture<PermissionRequestOutcome> future;
  read_grant->RequestPermissionForPickerAcceptedByDevTools(
      tabless_contents->GetPrimaryMainFrame()->GetGlobalId(),
      future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kRequestAborted);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_NoUserActivation) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kNoUserActivation);
  // The status should not change when there is no user activation.
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_NoUserActivation_UserActivationNotRequired) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  // The status should not change when there is no user activation.
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

// A request that `RequestPermission()` would upgrade to the restore permission
// prompt is not upgraded. Accepting that prompt restores every earlier
// permission of the origin and makes them persistent, which is more than the
// DevTools client accepted. Only the picked entry is granted.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermissionForPickerAcceptedByDevTools_NoRestorePrompt) {
  // The restore prompt would be accepted.
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  // The same state as in
  // `TriggerRestorePermissionPromptAfterBeingBackgrounded()`.
  auto grant1 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kOpen);
  ASSERT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);
  permission_context()->OnAllTabsInBackgroundTimerExpired(
      kTestOrigin,
      OneTimePermissionsTrackerObserver::BackgroundExpiryType::kLongTimeout);
  ASSERT_EQ(grant1->GetStatus(), PermissionStatus::ASK);
  ASSERT_EQ(grant2->GetStatus(), PermissionStatus::ASK);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant1->RequestPermissionForPickerAcceptedByDevTools(frame_id(),
                                                       future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::ASK);
  EXPECT_NE(permission_context()->content_settings()->GetContentSetting(
                kTestOrigin.GetURL(), kTestOrigin.GetURL(),
                ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION),
            ContentSetting::CONTENT_SETTING_ALLOW);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_AlreadyGranted) {
  // If the permission has already been granted, a call to `RequestPermission`
  // should call the passed-in callback and return immediately without showing
  // a prompt.
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kRequestAborted);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}
// Simulates a delegate that performs custom actions, e.g. destroying
// WebContents, releasing permission grants, or navigating frames, synchronously
// when `ExitFullscreenModeForTab()` is invoked during
// `ForSecurityDropFullscreen()`.
class DropFullscreenDelegate : public content::WebContentsDelegate {
 public:
  explicit DropFullscreenDelegate(base::OnceClosure on_exit)
      : on_exit_(std::move(on_exit)) {}

  content::FullscreenState GetFullscreenState(
      const content::WebContents* web_contents) const override {
    content::FullscreenState state;
    state.target_mode = content::FullscreenMode::kContent;
    return state;
  }

  void ExitFullscreenModeForTab(content::WebContents* web_contents) override {
    if (on_exit_) {
      std::move(on_exit_).Run();
    }
  }

 private:
  base::OnceClosure on_exit_;
};

// Tests that `RequestPermission()` cleanly aborts without crashing if the
// associated `WebContents` is destroyed while dropping fullscreen.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_DropFullscreenExitDestroysWebContents) {
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  DropFullscreenDelegate delegate(
      base::BindLambdaForTesting([&]() { web_contents_.reset(); }));
  web_contents_->SetDelegate(&delegate);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kRequestAborted);
}

// Tests that `RequestPermission()` does not encounter a UAF if the caller drops
// its reference to the grant while exiting fullscreen.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_DropFullscreenReleasesGrantReference) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto* raw_grant = grant.get();

  // Dropping the grant here simulates the handle being destroyed (e.g. pipe
  // disconnection) while exiting fullscreen, releasing the last external
  // strong reference to the executing `PermissionGrantImpl`.
  DropFullscreenDelegate delegate(
      base::BindLambdaForTesting([&]() { grant.reset(); }));
  web_contents_->SetDelegate(&delegate);

  base::test::TestFuture<PermissionRequestOutcome> future;
  raw_grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                               future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  web_contents_->SetDelegate(nullptr);
}

// Tests that `RequestPermission()` safely detects frame navigation occurring
// during fullscreen drop and aborts with `kInvalidFrame`.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_DropFullscreenNavigatesFrame) {
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  const url::Origin other_origin =
      url::Origin::Create(GURL("https://other.com/"));
  DropFullscreenDelegate delegate(base::BindLambdaForTesting([&]() {
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(other_origin.GetURL());
  }));
  web_contents_->SetDelegate(&delegate);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kInvalidFrame);
  web_contents_->SetDelegate(nullptr);
}

// Tests that `RequestPermission()` aborts with `kRequestAborted` if the grant's
// active permission status transitions away from `ASK` (e.g. granted or denied
// by another tab or parallel operation) while exiting fullscreen.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_DropFullscreenPermissionStatusChanges) {
  content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  // Request a directory grant for the same path during the fullscreen drop
  // window to transition the existing file grant's status to DENIED.
  DropFullscreenDelegate delegate(base::BindLambdaForTesting([&]() {
    permission_context()->GetWritePermissionGrant(kTestOrigin, kTestPathInfo,
                                                  HandleType::kDirectory,
                                                  AccessTrigger::kOpen);
  }));
  web_contents_->SetDelegate(&delegate);

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kRequestAborted);
  web_contents_->SetDelegate(nullptr);
}

// Verifies that `RequestPermission()` requested from a cross-origin child
// iframe evaluates the embedding frame hierarchy and returns
// `PermissionRequestOutcome::kThirdPartyContext`, even when the grant holds an
// active `PermissionStatus::GRANTED` status.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_ThirdPartyIframe_AlreadyGranted_Blocked) {
  // Navigates the main frame to `kTestOrigin` to obtain an active write grant.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin.GetURL());
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  // Navigates the top-level main frame to `kTestOrigin2` and embeds
  // `kTestOrigin` inside a cross-origin child iframe.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin2.GetURL());
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("child_iframe");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      kTestOrigin.GetURL(), child_rfh);
  child_simulator->Commit();
  child_rfh = child_simulator->GetFinalRenderFrameHost();

  ASSERT_EQ(child_rfh->GetLastCommittedOrigin(), kTestOrigin);
  ASSERT_EQ(child_rfh->GetMainFrame()->GetLastCommittedOrigin(), kTestOrigin2);
  ASSERT_NE(child_rfh->GetLastCommittedOrigin(),
            child_rfh->GetMainFrame()->GetLastCommittedOrigin());

  // Simulates user activation and requests permission from the third-party
  // child frame.
  content::RenderFrameHostTester::For(child_rfh)->SimulateUserActivation();

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(child_rfh->GetGlobalId(),
                           UserActivationState::kRequired,
                           future.GetCallback());

  // In an unfixed state, `PermissionGrantImpl::RequestPermission()` checks
  // whether `GetActivePermissionStatus()` differs from `PermissionStatus::ASK`
  // before evaluating whether `embedding_origin` differs from `origin_`.
  // When the status is already `PermissionStatus::GRANTED`, it early-returns
  // `PermissionRequestOutcome::kRequestAborted`, bypassing the third-party
  // block.
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kThirdPartyContext);
}

// Verifies that `RequestPermission()` requested from a cross-origin child
// iframe evaluates the embedding frame hierarchy and returns
// `PermissionRequestOutcome::kThirdPartyContext`, even when the origin holds
// persistent permissions.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_ThirdPartyIframe_PersistentPermission_Blocked) {
  // Navigates the top-level main frame to `kTestOrigin2`.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin2.GetURL());

  // Creates a cross-origin child iframe and navigates it to `kTestOrigin`.
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("child_iframe");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      kTestOrigin.GetURL(), child_rfh);
  child_simulator->Commit();
  child_rfh = child_simulator->GetFinalRenderFrameHost();

  ASSERT_EQ(child_rfh->GetLastCommittedOrigin(), kTestOrigin);
  ASSERT_EQ(child_rfh->GetMainFrame()->GetLastCommittedOrigin(), kTestOrigin2);
  ASSERT_NE(child_rfh->GetLastCommittedOrigin(),
            child_rfh->GetMainFrame()->GetLastCommittedOrigin());

  // Configures persistent permissions for `kTestOrigin` and persists write
  // permission.
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);

  // Obtains a write grant with `AccessTrigger::kOpen` (simulating
  // deserialization from IndexedDB).
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  // Simulates user activation and requests permission from the third-party
  // child frame.
  content::RenderFrameHostTester::For(child_rfh)->SimulateUserActivation();

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(child_rfh->GetGlobalId(),
                           UserActivationState::kRequired,
                           future.GetCallback());

  // In an unfixed state, `PermissionGrantImpl::RequestPermission()` evaluates
  // `CanAutoGrantViaPersistentPermission()` before checking whether
  // `embedding_origin` differs from `origin_`. It early-returns
  // `PermissionRequestOutcome::kGrantedByPersistentPermission` and upgrades the
  // status to `PermissionStatus::GRANTED`, bypassing the third-party block.
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kThirdPartyContext);
}

// Verifies that `RequestPermission()` requested from a nested third-party
// iframe (A -> B -> A) evaluates the third-party context and returns
// `PermissionRequestOutcome::kThirdPartyContext`, even when the embedding
// top-level origin matches the iframe's origin.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_NestedThirdPartyIframe_Blocked) {
  // Navigates the top-level main frame to `kTestOrigin`.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin.GetURL());
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();

  // Appends a child iframe and navigates it to `kTestOrigin2`.
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("child_iframe");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      kTestOrigin2.GetURL(), child_rfh);
  child_simulator->Commit();
  child_rfh = child_simulator->GetFinalRenderFrameHost();

  // Appends a grandchild iframe and navigates it to `kTestOrigin`.
  content::RenderFrameHost* grandchild_rfh =
      content::RenderFrameHostTester::For(child_rfh)->AppendChild(
          "grandchild_iframe");
  auto grandchild_simulator =
      content::NavigationSimulator::CreateRendererInitiated(
          kTestOrigin.GetURL(), grandchild_rfh);
  grandchild_simulator->Commit();
  grandchild_rfh = grandchild_simulator->GetFinalRenderFrameHost();

  ASSERT_EQ(grandchild_rfh->GetLastCommittedOrigin(), kTestOrigin);
  ASSERT_EQ(grandchild_rfh->GetMainFrame()->GetLastCommittedOrigin(),
            kTestOrigin);
  EXPECT_TRUE(grandchild_rfh->GetStorageKey().IsThirdPartyContext());

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  // Simulates user activation and requests permission from the nested iframe.
  content::RenderFrameHostTester::For(grandchild_rfh)->SimulateUserActivation();

  base::test::TestFuture<PermissionRequestOutcome> future;
  grant->RequestPermission(grandchild_rfh->GetGlobalId(),
                           UserActivationState::kRequired,
                           future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kThirdPartyContext);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_GlobalGuardBlockedBeforeOpenGrant) {
  // If the guard content setting is blocked, a call to `RequestPermission`
  // should update the `PermissionStatus` to `DENIED`, call the passed-in
  // callback, and return immediately without showing a prompt.
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future1;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future1.GetCallback());
  EXPECT_EQ(future1.Get(), PermissionRequestOutcome::kRequestAborted);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // Align the main frame's committed origin with the grant so that the request
  // is evaluated as a first-party caller.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin2.GetURL());
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future2;
  grant2->RequestPermission(frame_id(), UserActivationState::kRequired,
                            future2.GetCallback());
  EXPECT_EQ(future2.Get(), PermissionRequestOutcome::kRequestAborted);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  grant2.reset();
  SetContentSettingValueForOrigin(kTestOrigin2,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_ASK);

  grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future3;
  grant2->RequestPermission(frame_id(), UserActivationState::kRequired,
                            future3.GetCallback());
  EXPECT_EQ(future3.Get(), PermissionRequestOutcome::kNoUserActivation);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RequestPermission_GlobalGuardBlockedAfterOpenGrant) {
  // If the guard content setting is blocked, a call to `RequestPermission`
  // should update the `PermissionStatus` to `DENIED`, call the passed-in
  // callback, and return immediately without showing a prompt.
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  base::test::TestFuture<PermissionRequestOutcome> future1;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future1.GetCallback());
  EXPECT_EQ(future1.Get(), PermissionRequestOutcome::kBlockedByContentSetting);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // Align the main frame's committed origin with `grant2` so that the request
  // is evaluated as a first-party caller.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin2.GetURL());
  base::test::TestFuture<PermissionRequestOutcome> future2;
  grant2->RequestPermission(frame_id(), UserActivationState::kRequired,
                            future2.GetCallback());
  EXPECT_EQ(future2.Get(), PermissionRequestOutcome::kBlockedByContentSetting);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  grant.reset();
  grant2.reset();

  SetContentSettingValueForOrigin(kTestOrigin,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_ASK);
  // Recommit `kTestOrigin` so that the main frame matches `grant`.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin.GetURL());
  grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);

  base::test::TestFuture<PermissionRequestOutcome> future3;
  grant->RequestPermission(frame_id(), UserActivationState::kRequired,
                           future3.GetCallback());
  EXPECT_EQ(future3.Get(), PermissionRequestOutcome::kNoUserActivation);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // Recommit `kTestOrigin2` so that the main frame matches `grant2`.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(kTestOrigin2.GetURL());
  base::test::TestFuture<PermissionRequestOutcome> future4;
  grant2->RequestPermission(frame_id(), UserActivationState::kRequired,
                            future4.GetCallback());
  EXPECT_EQ(future4.Get(), PermissionRequestOutcome::kRequestAborted);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin2, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_AllowlistedOrigin_InitialState) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  auto* allowlist = WebUIAllowlist::GetOrCreate(browser_context());
  allowlist->RegisterAutoGrantedPermission(
      kChromeOrigin, ContentSettingsType::FILE_SYSTEM_READ_GUARD);
  allowlist->RegisterAutoGrantedPermission(
      kChromeOrigin, ContentSettingsType::FILE_SYSTEM_WRITE_GUARD);

  // An allowlisted origin automatically gets write permission.
  auto grant1 = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
  // Permissions are not persisted for allowlisted origins.
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kChromeOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  auto grant2 = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kOpen);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);
  // Permissions are not persisted for allowlisted origins.
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kChromeOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // The other origin should be blocked.
  auto grant3 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant3->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  auto grant4 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(grant4->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_AllowlistedOrigin_ExistingGrant) {
  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  auto* allowlist = WebUIAllowlist::GetOrCreate(browser_context());
  allowlist->RegisterAutoGrantedPermission(
      kChromeOrigin, ContentSettingsType::FILE_SYSTEM_READ_GUARD);
  allowlist->RegisterAutoGrantedPermission(
      kChromeOrigin, ContentSettingsType::FILE_SYSTEM_WRITE_GUARD);

  // Initial grant (file).
  auto grant1 = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);
  // Permissions are not persisted for allowlisted origins.
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kChromeOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // Existing grant (file).
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  // Initial grant (directory).
  auto grant3 = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kOpen);
  EXPECT_EQ(grant3->GetStatus(), PermissionStatus::GRANTED);
  // Permissions are not persisted for allowlisted origins.
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kChromeOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // Existing grant (directory).
  auto grant4 = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kOpen);
  EXPECT_EQ(grant4->GetStatus(), PermissionStatus::GRANTED);
}

// TODO(crbug.com/40101963): Enable when android persisted permissions are
// implemented.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetReadPermissionGrant_FileBecomesDirectory) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto file_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));

  auto directory_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(directory_grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kRead));

  // Requesting a permission grant for a directory which was previously a file
  // revokes the original file permission.
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kRead));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GetWritePermissionGrant_FileBecomesDirectory) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  auto directory_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(directory_grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // Requesting a permission grant for a directory which was previously a file
  // revokes the original file permission.
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest, NotifyEntryMoved_File) {
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  const auto new_path =
      PathInfo(kTestPathInfo.path.DirName().AppendASCII("new_name.txt"));
  permission_context()->NotifyEntryMoved(kTestOrigin, kTestPathInfo, new_path);

  // Permissions to the old path are revoked.
  auto file_grant_at_old_path = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(file_grant_at_old_path->GetStatus(), PermissionStatus::ASK);
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kFile, GrantType::kWrite));

  // Permissions to the new path are updated.
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(file_grant->GetPath(), new_path.path);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, new_path, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_ChildFileObtainedLater) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  auto parent_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> future;
  parent_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                  future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(parent_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // The child file should inherit write permission from its parent.
  const auto old_file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("old_name.txt"));
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, old_file_path_info, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, old_file_path_info, HandleType::kFile, GrantType::kWrite));

  const auto new_path =
      PathInfo(old_file_path_info.path.DirName().AppendASCII("new_name.txt"));
  permission_context()->NotifyEntryMoved(kTestOrigin, old_file_path_info,
                                         new_path);

  // Permissions to the parent are not affected.
  auto parent_grant_copy = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(parent_grant_copy->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // Permissions to the old file path are not affected.
  auto file_grant_at_old_path = permission_context()->GetWritePermissionGrant(
      kTestOrigin, old_file_path_info, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(file_grant_at_old_path->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(file_grant_at_old_path->GetPath(), old_file_path_info.path);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, old_file_path_info, HandleType::kFile, GrantType::kWrite));

  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(file_grant->GetPath(), new_path.path);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, new_path, HandleType::kFile, GrantType::kWrite));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_ChildFileObtainedFirst) {
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  // Acquire permission to the child file's path.
  const auto old_file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("old_name.txt"));
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, old_file_path_info, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, old_file_path_info, HandleType::kFile, GrantType::kWrite));

  // Later, acquire permission to the child parent.
  auto parent_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> future;
  parent_grant->RequestPermission(frame_id(), UserActivationState::kNotRequired,
                                  future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(parent_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  const auto new_path =
      PathInfo(old_file_path_info.path.DirName().AppendASCII("new_name.txt"));
  permission_context()->NotifyEntryMoved(kTestOrigin, old_file_path_info,
                                         new_path);

  // Permissions to the parent are not affected.
  auto parent_grant_copy = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  EXPECT_EQ(parent_grant_copy->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, GrantType::kWrite));

  // Permissions to the old file path are not affected.
  auto file_grant_at_old_path = permission_context()->GetWritePermissionGrant(
      kTestOrigin, old_file_path_info, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(file_grant_at_old_path->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, old_file_path_info, HandleType::kFile, GrantType::kWrite));

  // Permission should still be granted at the new path.
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(file_grant->GetPath(), new_path.path);
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, new_path, HandleType::kFile, GrantType::kWrite));
}

// Tests that removing a file revokes the read permission grant for that file.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryRemovalAttempted_NotifyEntryModified_File) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  // Sets up a file path to be the test target.
  const auto file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file.txt"));

  // Grant read and write permission to the file path.
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                   HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);
  EXPECT_EQ(
      permission_context()
          ->GetWritePermissionGrant(kTestOrigin, file_path_info,
                                    HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);
  // Verify the origin has read & write extended permissions to the file path.
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kRead));
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kWrite));

  // 1. Revoke the read permission for the file path.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info);

  // Verify the read permission to the file path is revoked; while the write
  // permission is still granted.
  auto updated_file_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_path_info, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(updated_file_read_grant->GetStatus(), PermissionStatus::ASK);
  auto updated_file_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path_info, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(updated_file_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Verify the origin no longer has read extended permission to the file path.
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kRead));
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kWrite));

  // Verify the path is added to downgraded_read_paths.
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));

  // 2. Restore the read permission for the file.
  permission_context()->NotifyEntryModified(kTestOrigin, file_path_info);

  // Verify the read permission to the file path is restored.
  EXPECT_EQ(permission_context()
                ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                         HandleType::kFile,
                                         AccessTrigger::kProgrammaticRead)
                ->GetStatus(),
            PermissionStatus::GRANTED);

  // Verify the path is removed from downgraded_read_paths.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
}

// Tests that removing a file within a directory that has a read-write
// permission grant does not revoke the grants for the directory.
TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    NotifyEntryRemovalAttempted_NotifyEntryModified_FileInReadWriteDirectory) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Grant write permission to a directory.
  auto dir_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> write_future;
  dir_write_grant->RequestPermission(frame_id(),
                                     UserActivationState::kNotRequired,
                                     write_future.GetCallback());
  EXPECT_EQ(write_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Grant read permission to the same directory.
  auto dir_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kOpen);
  base::test::TestFuture<PermissionRequestOutcome> read_future;
  dir_read_grant->RequestPermission(
      frame_id(), UserActivationState::kNotRequired, read_future.GetCallback());
  EXPECT_EQ(read_future.Get(), PermissionRequestOutcome::kUserGranted);
  EXPECT_EQ(dir_read_grant->GetStatus(), PermissionStatus::GRANTED);

  // Sets up a file path to be the test target.
  const auto file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file.txt"));

  // The child file should inherit read/write permission from its parent.
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                   HandleType::kFile, AccessTrigger::kOpen)
          ->GetStatus(),
      PermissionStatus::GRANTED);
  EXPECT_EQ(
      permission_context()
          ->GetWritePermissionGrant(kTestOrigin, file_path_info,
                                    HandleType::kFile, AccessTrigger::kOpen)
          ->GetStatus(),
      PermissionStatus::GRANTED);
  // Verify the origin has read & write extended permissions to the child file.
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kRead));
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kWrite));

  // 1. Removing a file within a directory with read-write access should be a
  // no-op in terms of permissions.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info);

  // Permissions for the parent directory should be unchanged.
  EXPECT_EQ(dir_write_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(dir_read_grant->GetStatus(), PermissionStatus::GRANTED);

  // Permissions for the file path should also be unchanged, as they are
  // inherited. A new file can be created at the same path.
  EXPECT_EQ(permission_context()
                ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                         HandleType::kFile,
                                         AccessTrigger::kProgrammaticRead)
                ->GetStatus(),
            PermissionStatus::GRANTED);
  EXPECT_EQ(permission_context()
                ->GetWritePermissionGrant(kTestOrigin, file_path_info,
                                          HandleType::kFile,
                                          AccessTrigger::kProgrammaticRead)
                ->GetStatus(),
            PermissionStatus::GRANTED);
  // Verify the origin still has extended permissions to the child file.
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kRead));
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, file_path_info, HandleType::kFile, GrantType::kWrite));

  // Verify the path is NOT in the downgraded paths set.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));

  // 2. Restore the read permission for the child file.
  permission_context()->NotifyEntryModified(kTestOrigin, file_path_info);

  // Verify the read permission is still granted.
  EXPECT_EQ(permission_context()
                ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                         HandleType::kFile,
                                         AccessTrigger::kProgrammaticRead)
                ->GetStatus(),
            PermissionStatus::GRANTED);

  // Verify the path is still NOT in the downgraded paths set.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
}

// Tests that calling NotifyEntryRemovalAttempted with a directory path revokes
// read permission grants for all descendants of that directory.
// Regression test for crbug.com/501810874.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryRemovalAttempted_RecursiveDir_DescendantFileGrantDowngraded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  // Sets up a directory path and a child file path to be the test targets.
  const auto dir_info = kTestPathInfo;
  const auto file_info = PathInfo(dir_info.path.AppendASCII("config.json"));

  // Grant a standalone read permission for the child file.
  auto file_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_info, HandleType::kFile, AccessTrigger::kOpen);
  ASSERT_EQ(file_read_grant->GetStatus(), PermissionStatus::GRANTED);

  // Grant read and write permission to the directory.
  auto dir_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, dir_info, HandleType::kDirectory, AccessTrigger::kOpen);
  {
    base::test::TestFuture<PermissionRequestOutcome> f;
    dir_read_grant->RequestPermission(
        frame_id(), UserActivationState::kNotRequired, f.GetCallback());
    ASSERT_EQ(f.Get(), PermissionRequestOutcome::kUserGranted);
  }
  auto dir_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, dir_info, HandleType::kDirectory, AccessTrigger::kOpen);
  {
    base::test::TestFuture<PermissionRequestOutcome> f;
    dir_write_grant->RequestPermission(
        frame_id(), UserActivationState::kNotRequired, f.GetCallback());
    ASSERT_EQ(f.Get(), PermissionRequestOutcome::kUserGranted);
  }
  ASSERT_EQ(dir_read_grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_EQ(dir_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Revoke permissions for the directory. This represents a recursive removal
  // of the directory.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, dir_info);

  // Verify that the directory's own read permission is downgraded.
  EXPECT_EQ(dir_read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, dir_info.path));

  // Verify that the descendant file's read permission is also downgraded.
  EXPECT_EQ(file_read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_info.path));

  // Verify that a fresh lookup also sees the downgraded status while the grant
  // is still in memory.
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_info, HandleType::kFile,
                                   AccessTrigger::kProgrammaticRead)
          ->GetStatus(),
      PermissionStatus::DENIED);

  // Once the grant is no longer in memory, its status should revert to ASK.
  file_read_grant.reset();
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_info, HandleType::kFile,
                                   AccessTrigger::kProgrammaticRead)
          ->GetStatus(),
      PermissionStatus::ASK);
}

// Verifies that moving an entry with a downgraded read grant transfers the
// downgraded state to the destination path, and moving the entry back to its
// original path does not restore the read grant.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_DowngradedReadGrantFollowsMove) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  const auto file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file.txt"));
  const auto temp_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("temp_file.txt"));

  // Initialize read and write permissions for the target file path.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_path_info, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path_info, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Calling `NotifyEntryRemovalAttempted()` downgrades the read grant and
  // records the path in `downgraded_read_paths`.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));

  // Calling `NotifyEntryMoved()` transfers the downgraded read state to the
  // destination path.
  permission_context()->NotifyEntryMoved(kTestOrigin, file_path_info,
                                         temp_path_info);
  EXPECT_EQ(read_grant->GetPath(), temp_path_info.path);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, temp_path_info.path));

  // Moving the entry back to its original path retains the `DENIED` read grant
  // because the origin has not authored new content at the destination.
  permission_context()->NotifyEntryMoved(kTestOrigin, temp_path_info,
                                         file_path_info);
  EXPECT_EQ(read_grant->GetPath(), file_path_info.path);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, temp_path_info.path));

  // Calling `NotifyEntryModified()` at the original path restores the read
  // grant.
  permission_context()->NotifyEntryModified(kTestOrigin, file_path_info);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
}

// Verifies that moving a handle with a downgraded read grant successfully
// updates the grant path without triggering assertion failures.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_DowngradedReadGrantMigratesWithoutAssertionFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  const auto file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file.txt"));
  const auto temp_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("temp_file.txt"));

  // Initialize read and write grants.
  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_path_info, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, file_path_info, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Downgrade the read grant to `DENIED` via `NotifyEntryRemovalAttempted()`.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::DENIED);

  // Moving the handle invokes `PermissionGrantImpl::UpdateGrantPath()`.
  // This operation must successfully update the grant path for a `DENIED`
  // grant without triggering assertion failures in debug builds.
  permission_context()->NotifyEntryMoved(kTestOrigin, file_path_info,
                                         temp_path_info);
  EXPECT_EQ(read_grant->GetPath(), temp_path_info.path);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::DENIED);
}

// Tests that calling NotifyEntryRemovalAttempted with a directory path revokes
// read permission grants for descendants whose stored path differs only in
// case from the removed directory. Native file pickers on case-insensitive
// filesystems can return such case-variant paths for the same on-disk entry.
TEST_F(
    ChromeFileSystemAccessPermissionContextTest,
    NotifyEntryRemovalAttempted_RecursiveDir_CaseInsensitiveDescendantDowngraded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);

  // Set up a directory path and a child file path that differ only in the
  // case of one component.
  const auto dir_info = PathInfo(FILE_PATH_LITERAL("/foo/project"));
  const auto file_info =
      PathInfo(FILE_PATH_LITERAL("/foo/Project/config.json"));
  const auto sibling_info =
      PathInfo(FILE_PATH_LITERAL("/foo/projects/config.json"));

  // Grant a standalone read permission for the case-variant child file.
  auto file_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, file_info, HandleType::kFile, AccessTrigger::kOpen);
  ASSERT_EQ(file_read_grant->GetStatus(), PermissionStatus::GRANTED);

  // Grant a standalone read permission for an unrelated sibling whose path
  // shares a case-insensitive prefix string but is not actually a descendant.
  auto sibling_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, sibling_info, HandleType::kFile, AccessTrigger::kOpen);
  ASSERT_EQ(sibling_read_grant->GetStatus(), PermissionStatus::GRANTED);

  // Grant read and write permission to the directory.
  auto dir_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, dir_info, HandleType::kDirectory, AccessTrigger::kOpen);
  {
    base::test::TestFuture<PermissionRequestOutcome> f;
    dir_read_grant->RequestPermission(
        frame_id(), UserActivationState::kNotRequired, f.GetCallback());
    ASSERT_EQ(f.Get(), PermissionRequestOutcome::kUserGranted);
  }
  auto dir_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, dir_info, HandleType::kDirectory, AccessTrigger::kOpen);
  {
    base::test::TestFuture<PermissionRequestOutcome> f;
    dir_write_grant->RequestPermission(
        frame_id(), UserActivationState::kNotRequired, f.GetCallback());
    ASSERT_EQ(f.Get(), PermissionRequestOutcome::kUserGranted);
  }
  ASSERT_EQ(dir_read_grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_EQ(dir_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Revoke permissions for the directory. This represents a recursive removal
  // of the directory.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, dir_info);

  // Verify that the directory's own read permission is downgraded.
  EXPECT_EQ(dir_read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, dir_info.path));

  // Verify that the case-variant descendant file's read permission is also
  // downgraded.
  EXPECT_EQ(file_read_grant->GetStatus(), PermissionStatus::DENIED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_info.path));

  // Verify that the unrelated sibling is not affected.
  EXPECT_EQ(sibling_read_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, sibling_info.path));
}

// Tests that moving a file to a destination with a pre-existing permission
// grant works correctly.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_FileDestinationPermissionExists) {
  // Disable kFileSystemAccessRevokeReadOnRemove to ensure that a GRANTED
  // permission grant exists at the destination path after the original file is
  // removed. This is the core scenario this test targets.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kFileSystemAccessMoveWithOverwrite},
      /*disabled_features=*/{
          blink::features::kFileSystemAccessRevokeReadOnRemove});
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Create 2 files.
  base::FilePath file_path1 = temp_dir_.GetPath().AppendASCII("file1.txt");
  const auto path_info1 = PathInfo(file_path1);
  ASSERT_TRUE(base::WriteFile(file_path1, "file1 content"));
  base::FilePath file_path2 = temp_dir_.GetPath().AppendASCII("file2.txt");
  const auto path_info2 = PathInfo(file_path2);
  ASSERT_TRUE(base::WriteFile(file_path2, "file2 content"));

  // Grant readwrite permission to file1.
  auto file1_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_info1, HandleType::kFile, AccessTrigger::kSave);
  auto file1_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_info1, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_EQ(file1_read_grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_EQ(file1_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Grant readwrite permission to file2.
  auto file2_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_info2, HandleType::kFile, AccessTrigger::kSave);
  auto file2_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_info2, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_EQ(file2_read_grant->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_EQ(file2_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // Delete file1.
  ASSERT_TRUE(base::DeleteFile(file_path1));
  // Simulate moving from file2 to file1.
  permission_context()->NotifyEntryMoved(kTestOrigin, path_info2, path_info1);

  // The grants for file2 should now be associated with file_path1.
  EXPECT_EQ(file2_read_grant->GetPath(), file_path1);
  EXPECT_EQ(file2_write_grant->GetPath(), file_path1);
  EXPECT_EQ(file2_read_grant->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(file2_write_grant->GetStatus(), PermissionStatus::GRANTED);

  // The original grants for file1 should be gone: they are essentially grants
  // for file2.
  auto new_file1_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_info1, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  auto new_file1_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_info1, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(new_file1_read_grant, file2_read_grant);
  EXPECT_EQ(new_file1_write_grant, file2_write_grant);

  // Grants for the old path of file2 should be gone.
  auto old_file2_read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_info2, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  auto old_file2_write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_info2, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(old_file2_read_grant->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(old_file2_write_grant->GetStatus(), PermissionStatus::ASK);
}

// An overwrite must revoke every spelling of the destination, not just the
// spelling passed to move(). A revoked source must not regain read permission.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_RevokesCaseAliases) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kFileSystemAccessMoveWithOverwrite,
       features::kFileSystemAccessPersistentPermissions,
       blink::features::kFileSystemAccessRevokeReadOnRemove},
      {});
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("DECOY.TXT"));
  const PathInfo lower(kTestPathInfo.path.AppendASCII("decoy.txt"));
  const PathInfo mixed(kTestPathInfo.path.AppendASCII("Decoy.txt"));
  const PathInfo unrelated(kTestPathInfo.path.AppendASCII("decoy.txt.other"));
  auto source_read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
  auto source_write = permission_context()->GetWritePermissionGrant(
      kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, source);
  ASSERT_EQ(source_read->GetStatus(), PermissionStatus::DENIED);
  ASSERT_EQ(source_write->GetStatus(), PermissionStatus::GRANTED);

  std::vector<scoped_refptr<content::FileSystemAccessPermissionGrant>> aliases;
  for (const auto& path : {destination, lower, mixed}) {
    aliases.push_back(permission_context()->GetReadPermissionGrant(
        kTestOrigin, path, HandleType::kFile, AccessTrigger::kSave));
    aliases.push_back(permission_context()->GetWritePermissionGrant(
        kTestOrigin, path, HandleType::kFile, AccessTrigger::kSave));
  }
  for (const auto& grant : aliases) {
    ASSERT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  }
  auto unrelated_read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, unrelated, HandleType::kFile, AccessTrigger::kSave);
  auto unrelated_write = permission_context()->GetWritePermissionGrant(
      kTestOrigin, unrelated, HandleType::kFile, AccessTrigger::kSave);

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  for (const auto& grant : aliases) {
    EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  }
  EXPECT_EQ(source_read->GetPath(), destination.path);
  EXPECT_EQ(source_read->GetStatus(), PermissionStatus::DENIED);
  EXPECT_EQ(source_write->GetPath(), destination.path);
  EXPECT_EQ(source_write->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(unrelated_read->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(unrelated_write->GetStatus(), PermissionStatus::GRANTED);
  for (const auto& path : {lower, mixed}) {
    for (auto type : {GrantType::kRead, GrantType::kWrite}) {
      EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
          kTestOrigin, path, HandleType::kFile, type));
    }
  }
  EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, destination, HandleType::kFile, GrantType::kRead));
  EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
      kTestOrigin, destination, HandleType::kFile, GrantType::kWrite));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Overwriting an entry must discard its restoration bookkeeping and retain
// only the source entry's read state.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_ClearsDowngradedDestinationAliases) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kFileSystemAccessMoveWithOverwrite,
       features::kFileSystemAccessPersistentPermissions,
       blink::features::kFileSystemAccessRevokeReadOnRemove},
      {});
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  for (bool downgrade_source : {false, true}) {
    SCOPED_TRACE(downgrade_source);
    const auto directory = kTestPathInfo.path.AppendASCII(
        downgrade_source ? "revoked" : "readable");
    const PathInfo source(directory.AppendASCII("source.txt"));
    const PathInfo destination(directory.AppendASCII("DECOY.TXT"));
    const PathInfo alias(directory.AppendASCII("decoy.txt"));
    const PathInfo unrelated(directory.AppendASCII("decoy.txt.other"));
    auto source_read = permission_context()->GetReadPermissionGrant(
        kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
    auto source_write = permission_context()->GetWritePermissionGrant(
        kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
    auto destination_read = permission_context()->GetReadPermissionGrant(
        kTestOrigin, destination, HandleType::kFile, AccessTrigger::kSave);
    auto alias_read = permission_context()->GetReadPermissionGrant(
        kTestOrigin, alias, HandleType::kFile, AccessTrigger::kSave);
    permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, destination);
    permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, unrelated);
    if (downgrade_source) {
      permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, source);
    }
    for (const auto& path : {destination, alias, unrelated}) {
      ASSERT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
          kTestOrigin, path.path));
    }

    permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

    EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
        kTestOrigin, source.path));
    EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
        kTestOrigin, alias.path));
    EXPECT_EQ(permission_context()->IsPathInDowngradedReadPathsForTesting(
                  kTestOrigin, destination.path),
              downgrade_source);
    EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
        kTestOrigin, unrelated.path));
    EXPECT_EQ(source_read->GetStatus(), downgrade_source
                                            ? PermissionStatus::DENIED
                                            : PermissionStatus::GRANTED);
    EXPECT_EQ(destination_read->GetStatus(), PermissionStatus::DENIED);
    EXPECT_EQ(alias_read->GetStatus(), PermissionStatus::DENIED);
    // Persisted grants must migrate even with active read and write grants.
    for (auto type : {GrantType::kRead, GrantType::kWrite}) {
      EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
          kTestOrigin, source, HandleType::kFile, type));
    }
    EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, destination, HandleType::kFile, GrantType::kWrite));
    EXPECT_EQ(
        permission_context()->HasExtendedPermissionForTesting(
            kTestOrigin, destination, HandleType::kFile, GrantType::kRead),
        !downgrade_source);

    permission_context()->NotifyEntryModified(kTestOrigin, destination);
    EXPECT_EQ(source_read->GetStatus(), PermissionStatus::GRANTED);
    EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
        kTestOrigin, destination.path));
    EXPECT_EQ(alias_read->GetStatus(), PermissionStatus::DENIED);
  }
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_CaseOnlyRenamePreservesDowngradedSource) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kFileSystemAccessMoveWithOverwrite,
       blink::features::kFileSystemAccessRevokeReadOnRemove},
      {});
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("SOURCE.TXT"));
  const PathInfo alias(kTestPathInfo.path.AppendASCII("Source.txt"));
  auto source_read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
  auto alias_read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, alias, HandleType::kFile, AccessTrigger::kSave);
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, source);
  ASSERT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, alias.path));

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, source.path));
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, alias.path));
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, destination.path));
  EXPECT_EQ(source_read->GetStatus(), PermissionStatus::DENIED);
  permission_context()->NotifyEntryModified(kTestOrigin, destination);
  EXPECT_EQ(source_read->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(alias_read->GetStatus(), PermissionStatus::DENIED);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Destination invalidation must not depend on an explicit source grant: a
// source can inherit its permission from a directory grant.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_RevokesAliasesWithoutSourceGrant) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kFileSystemAccessMoveWithOverwrite);
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("DECOY.TXT"));
  const PathInfo alias(kTestPathInfo.path.AppendASCII("decoy.txt"));
  auto read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, alias, HandleType::kFile, AccessTrigger::kSave);
  auto write = permission_context()->GetWritePermissionGrant(
      kTestOrigin, alias, HandleType::kFile, AccessTrigger::kSave);
  ASSERT_EQ(read->GetStatus(), PermissionStatus::GRANTED);
  ASSERT_EQ(write->GetStatus(), PermissionStatus::GRANTED);

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  EXPECT_EQ(read->GetStatus(), PermissionStatus::DENIED);
  EXPECT_EQ(write->GetStatus(), PermissionStatus::DENIED);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_RevokesPersistedOnlyAliases) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kFileSystemAccessMoveWithOverwrite,
       features::kFileSystemAccessPersistentPermissions},
      {});
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("DECOY.TXT"));
  const PathInfo alias(kTestPathInfo.path.AppendASCII("decoy.txt"));
  {
    auto read = permission_context()->GetReadPermissionGrant(
        kTestOrigin, alias, HandleType::kFile, AccessTrigger::kSave);
    auto write = permission_context()->GetWritePermissionGrant(
        kTestOrigin, alias, HandleType::kFile, AccessTrigger::kSave);
    ASSERT_EQ(read->GetStatus(), PermissionStatus::GRANTED);
    ASSERT_EQ(write->GetStatus(), PermissionStatus::GRANTED);
  }
  for (auto type : {GrantType::kRead, GrantType::kWrite}) {
    ASSERT_TRUE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, alias, HandleType::kFile, type));
  }

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  for (auto type : {GrantType::kRead, GrantType::kWrite}) {
    EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, alias, HandleType::kFile, type));
  }
  auto read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, alias, HandleType::kFile, AccessTrigger::kProgrammaticRead);
  auto write = permission_context()->GetWritePermissionGrant(
      kTestOrigin, alias, HandleType::kFile, AccessTrigger::kProgrammaticWrite);
  EXPECT_EQ(read->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(write->GetStatus(), PermissionStatus::ASK);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_CaseOnlyRenamePreservesSource) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kFileSystemAccessMoveWithOverwrite,
       features::kFileSystemAccessPersistentPermissions},
      {});
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("SOURCE.TXT"));
  auto read = permission_context()->GetReadPermissionGrant(
      kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
  auto write = permission_context()->GetWritePermissionGrant(
      kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  EXPECT_EQ(read->GetPath(), destination.path);
  EXPECT_EQ(write->GetPath(), destination.path);
  EXPECT_EQ(read->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(write->GetStatus(), PermissionStatus::GRANTED);
  for (auto type : {GrantType::kRead, GrantType::kWrite}) {
    EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, source, HandleType::kFile, type));
    EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, destination, HandleType::kFile, type));
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_RevokesDormantDestinationGrants) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kFileSystemAccessMoveWithOverwrite,
       features::kFileSystemAccessPersistentPermissions},
      {});
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("DECOY.TXT"));
  const PathInfo alias(kTestPathInfo.path.AppendASCII("decoy.txt"));
  for (const auto& path : {source, destination, alias}) {
    auto read = permission_context()->GetReadPermissionGrant(
        kTestOrigin, path, HandleType::kFile, AccessTrigger::kSave);
    auto write = permission_context()->GetWritePermissionGrant(
        kTestOrigin, path, HandleType::kFile, AccessTrigger::kSave);
    ASSERT_EQ(read->GetStatus(), PermissionStatus::GRANTED);
    ASSERT_EQ(write->GetStatus(), PermissionStatus::GRANTED);
  }
  ASSERT_EQ(permission_context()->GetPersistedGrantTypeForTesting(kTestOrigin),
            PersistedGrantType::kDormant);
  // The UI-facing list excludes dormant grants. Check the backing store too.
  ASSERT_THAT(permission_context()->GetGrantedObjects(kTestOrigin),
              testing::IsEmpty());
  ASSERT_THAT(
      permission_context()->ObjectPermissionContextBase::GetGrantedObjects(
          kTestOrigin),
      testing::SizeIs(3));

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  EXPECT_THAT(
      permission_context()->ObjectPermissionContextBase::GetGrantedObjects(
          kTestOrigin),
      testing::SizeIs(1));
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  for (auto type : {GrantType::kRead, GrantType::kWrite}) {
    EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, source, HandleType::kFile, type));
    EXPECT_FALSE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, alias, HandleType::kFile, type));
    EXPECT_TRUE(permission_context()->HasExtendedPermissionForTesting(
        kTestOrigin, destination, HandleType::kFile, type));
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NotifyEntryMoved_CaseAliasObserversReleaseGrants) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kFileSystemAccessMoveWithOverwrite);
  const PathInfo source(kTestPathInfo.path.AppendASCII("source.txt"));
  const PathInfo destination(kTestPathInfo.path.AppendASCII("DECOY.TXT"));
  const PathInfo lower(kTestPathInfo.path.AppendASCII("decoy.txt"));
  const PathInfo mixed(kTestPathInfo.path.AppendASCII("Decoy.txt"));
  auto source_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, source, HandleType::kFile, AccessTrigger::kSave);
  auto lower_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, lower, HandleType::kFile, AccessTrigger::kSave);
  auto mixed_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, mixed, HandleType::kFile, AccessTrigger::kSave);
  auto source_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(source_grant));
  auto lower_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(lower_grant));
  auto mixed_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(mixed_grant));

  permission_context()->NotifyEntryMoved(kTestOrigin, source, destination);

  EXPECT_FALSE(source_observer);
  EXPECT_FALSE(lower_observer);
  EXPECT_FALSE(mixed_observer);
}

// Regression test for crbug.com/499078161.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RevokeActiveGrants_ClearsDowngradedReadPaths) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Sets up a file path to be the test target.
  const auto file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file.txt"));

  // Grant read and write permission to the file path.
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                   HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);
  EXPECT_EQ(
      permission_context()
          ->GetWritePermissionGrant(kTestOrigin, file_path_info,
                                    HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);

  // 1. Revoke the read permission for the file path by calling
  // NotifyEntryRemovalAttempted. This adds the path to downgraded_read_paths.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info);

  // Verify the path is added to downgraded_read_paths.
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));

  // 2. Revoke all active grants for the origin. This should clear
  // downgraded_read_paths.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin);

  // Verify the path is removed from downgraded_read_paths.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
}

// Regression test for crbug.com/499078161.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RevokeActiveGrants_SpecificPath_ClearsDowngradedReadPaths) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Sets up file paths to be the test targets.
  const auto file_path_info1 =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file1.txt"));
  const auto file_path_info2 =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file2.txt"));

  // Grant read and write permission to the file paths.
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_path_info1,
                                   HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_path_info2,
                                   HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);

  // 1. Revoke the read permission for the file paths by calling
  // NotifyEntryRemovalAttempted. This adds the paths to downgraded_read_paths.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info1);
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info2);

  // Verify the paths are added to downgraded_read_paths.
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info1.path));
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info2.path));

  // 2. Revoke active grant for a specific path.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     file_path_info1.path);

  // Verify file_path_info1 is removed from downgraded_read_paths.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info1.path));
  // Verify file_path_info2 is STILL in downgraded_read_paths.
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info2.path));
}

// Regression test for crbug.com/499078161.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       RevokeAllActiveGrants_ClearsDowngradedReadPaths) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  FileSystemAccessPermissionRequestManager::FromWebContents(web_contents())
      ->set_auto_response_for_test(PermissionAction::GRANTED);
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);

  // Sets up a file path to be the test target.
  const auto file_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("test_file.txt"));

  // Grant read and write permission to the file path.
  EXPECT_EQ(
      permission_context()
          ->GetReadPermissionGrant(kTestOrigin, file_path_info,
                                   HandleType::kFile, AccessTrigger::kSave)
          ->GetStatus(),
      PermissionStatus::GRANTED);

  // 1. Revoke the read permission for the file path by calling
  // NotifyEntryRemovalAttempted. This adds the path to downgraded_read_paths.
  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin,
                                                    file_path_info);

  // Verify the path is added to downgraded_read_paths.
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));

  // 2. Revoke all active grants. This should clear downgraded_read_paths for
  // all origins.
  permission_context()->RevokeAllActiveGrants();

  // Verify the path is removed from downgraded_read_paths.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, file_path_info.path));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ReadGrantDestroyedOnRevokeActiveGrants) {
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);
  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       WriteGrantDestroyedOnRevokeActiveGrants) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);
  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ReadGrantDestroyedOnRevokeAllActiveGrants) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  permission_context()->RevokeAllActiveGrants();
  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       WriteGrantDestroyedOnRevokeAllActiveGrants) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  permission_context()->RevokeAllActiveGrants();
  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       GrantDestroyedOnRequestingPermission) {
  auto grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);

  SetDefaultContentSettingValue(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                CONTENT_SETTING_BLOCK);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  base::test::TestFuture<PermissionRequestOutcome> future;
  observer->grant()->RequestPermission(
      frame_id(), UserActivationState::kNotRequired, future.GetCallback());
  EXPECT_EQ(future.Get(), PermissionRequestOutcome::kBlockedByContentSetting);
  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       WriteGrantDestroyedOnGrantingSecondWriteGrant) {
  auto grant1 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant1));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       WriteGrantDestroyedOnGrantingSecondWriteGrant_ProgrammaticWrite) {
  auto grant1 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticWrite);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant1));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ReadGrantDestroyedOnGrantingSecondReadGrant) {
  auto grant1 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticRead);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant1));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  auto grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ReadGrantDestroyedOnGrantingSecondReadGrant_ProgrammaticWrite) {
  auto grant1 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kProgrammaticWrite);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::ASK);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant1));

  // `observer` destroys itself when the permission status is changed.
  // `observer` is the only holder of `grant`, so `grant` is destroyed as well.
  // This should work without crashing.
  auto grant2 = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  EXPECT_FALSE(observer);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ReadGrantDestroyedOnHandleTypeChange) {
  auto file_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);

  auto file_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(file_grant));

  // Requesting a read grant for the same path with a different handle type
  // revokes the existing grant, causing `file_observer` to destroy itself and
  // drop the last reference to `file_grant`.
  auto dir_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kDragAndDrop);
  EXPECT_FALSE(file_observer);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);

  // Verify the newly created directory grant is tracked in the active grants
  // map by revoking active grants for the path.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);

  // Also verify the reverse transition (directory to file).
  dir_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory,
      AccessTrigger::kDragAndDrop);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);

  auto dir_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(dir_grant));
  auto new_file_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_FALSE(dir_observer);
  EXPECT_EQ(new_file_grant->GetStatus(), PermissionStatus::GRANTED);

  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);
  EXPECT_EQ(new_file_grant->GetStatus(), PermissionStatus::ASK);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       WriteGrantDestroyedOnHandleTypeChange) {
  auto file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(file_grant->GetStatus(), PermissionStatus::GRANTED);

  auto file_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(file_grant));

  // Requesting a write grant for the same path with a different handle type
  // revokes the existing grant, causing `file_observer` to destroy itself and
  // drop the last reference to `file_grant`.
  auto dir_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kSave);
  EXPECT_FALSE(file_observer);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);

  // Verify the newly created directory grant is tracked in the active grants
  // map by revoking active grants for the path.
  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::ASK);

  // Also verify the reverse transition (directory to file).
  dir_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kDirectory, AccessTrigger::kSave);
  EXPECT_EQ(dir_grant->GetStatus(), PermissionStatus::GRANTED);

  auto dir_observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(dir_grant));
  auto new_file_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_FALSE(dir_observer);
  EXPECT_EQ(new_file_grant->GetStatus(), PermissionStatus::GRANTED);

  permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                     kTestPathInfo.path);
  EXPECT_EQ(new_file_grant->GetStatus(), PermissionStatus::ASK);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ReadGrantDestroyedOnNotifyEntryRemovalAttempted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);

  const auto child_path_info =
      PathInfo(kTestPathInfo.path.AppendASCII("child.txt"));
  auto grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, child_path_info, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);

  auto observer =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant));

  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, kTestPathInfo);
  EXPECT_FALSE(observer);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, kTestPathInfo.path));
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, child_path_info.path));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       WriteGrantDestroyedOnNotifyEntryMoved) {
  auto grant1 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant1->GetStatus(), PermissionStatus::GRANTED);

  auto grant2 = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant2->GetStatus(), PermissionStatus::GRANTED);

  auto observer1 =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant1));
  auto observer2 =
      SelfDestructingPermissionGrantObserver::Create(std::move(grant2));

  permission_context()->NotifyEntryMoved(kTestOrigin, kTestPathInfo,
                                         kTestPathInfo2);
  EXPECT_FALSE(observer1);
  EXPECT_FALSE(observer2);
}

// Regression test for crbug.com/589895021: revoking one grant notifies an
// observer that releases the last reference to the next grant in the map.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NextGrantDestroyedOnRevokeActiveGrants) {
  const PathInfo path_a(kTestPathInfo.path.AppendASCII("a"));
  const PathInfo path_b(kTestPathInfo.path.AppendASCII("b"));
  const PathInfo path_c(kTestPathInfo.path.AppendASCII("c"));
  auto read_grant_a = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_a, HandleType::kFile, AccessTrigger::kOpen);
  auto read_grant_b = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_b, HandleType::kFile, AccessTrigger::kOpen);
  auto read_grant_c = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_c, HandleType::kFile, AccessTrigger::kOpen);
  auto write_grant_a = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_a, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant_b = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_b, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant_c = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_c, HandleType::kFile, AccessTrigger::kSave);
  CallbackPermissionGrantObserver read_observer(
      read_grant_a, base::BindLambdaForTesting([&] { read_grant_b.reset(); }));
  CallbackPermissionGrantObserver write_observer(
      write_grant_a,
      base::BindLambdaForTesting([&] { write_grant_b.reset(); }));

  EXPECT_TRUE(permission_context()->RevokeActiveGrantsForTesting(kTestOrigin));
  EXPECT_FALSE(read_grant_b);
  EXPECT_FALSE(write_grant_b);
  EXPECT_EQ(read_grant_a->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(read_grant_c->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(write_grant_a->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(write_grant_c->GetStatus(), PermissionStatus::ASK);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NextGrantDestroyedOnRevokeActiveGrantsForPath) {
  const PathInfo path_a(kTestPathInfo.path.AppendASCII("a"));
  const PathInfo path_b(kTestPathInfo.path.AppendASCII("b"));
  const PathInfo path_c(kTestPathInfo.path.AppendASCII("c"));
  auto grant_a = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_a, HandleType::kFile, AccessTrigger::kOpen);
  auto grant_b = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_b, HandleType::kFile, AccessTrigger::kOpen);
  auto grant_c = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_c, HandleType::kFile, AccessTrigger::kOpen);
  CallbackPermissionGrantObserver observer(
      grant_a, base::BindLambdaForTesting([&] { grant_b.reset(); }));

  EXPECT_TRUE(permission_context()->RevokeActiveGrantsForTesting(kTestOrigin,
                                                                 path_a.path));
  EXPECT_FALSE(grant_b);
  EXPECT_EQ(grant_a->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(grant_c->GetStatus(), PermissionStatus::GRANTED);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NextGrantDestroyedOnRevokeAllActiveGrants) {
  const PathInfo path_a(kTestPathInfo.path.AppendASCII("a"));
  const PathInfo path_b(kTestPathInfo.path.AppendASCII("b"));
  auto read_grant_a = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_a, HandleType::kFile, AccessTrigger::kOpen);
  auto read_grant_b = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_b, HandleType::kFile, AccessTrigger::kOpen);
  auto write_grant_a = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_a, HandleType::kFile, AccessTrigger::kSave);
  auto write_grant_b = permission_context()->GetWritePermissionGrant(
      kTestOrigin, path_b, HandleType::kFile, AccessTrigger::kSave);
  auto other_origin_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin2, path_a, HandleType::kFile, AccessTrigger::kOpen);
  CallbackPermissionGrantObserver read_observer(
      read_grant_a, base::BindLambdaForTesting([&] { read_grant_b.reset(); }));
  CallbackPermissionGrantObserver write_observer(
      write_grant_a,
      base::BindLambdaForTesting([&] { write_grant_b.reset(); }));

  permission_context()->RevokeAllActiveGrants();
  EXPECT_FALSE(read_grant_b);
  EXPECT_FALSE(write_grant_b);
  EXPECT_EQ(read_grant_a->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(write_grant_a->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(other_origin_grant->GetStatus(), PermissionStatus::ASK);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NextGrantDestroyedOnNotifyEntryRemovalAttempted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kFileSystemAccessRevokeReadOnRemove);
  const PathInfo child_a(kTestPathInfo.path.AppendASCII("a.txt"));
  const PathInfo child_b(kTestPathInfo.path.AppendASCII("b.txt"));
  const PathInfo child_c(kTestPathInfo.path.AppendASCII("c.txt"));
  auto grant_a = permission_context()->GetReadPermissionGrant(
      kTestOrigin, child_a, HandleType::kFile, AccessTrigger::kOpen);
  auto grant_b = permission_context()->GetReadPermissionGrant(
      kTestOrigin, child_b, HandleType::kFile, AccessTrigger::kOpen);
  auto grant_c = permission_context()->GetReadPermissionGrant(
      kTestOrigin, child_c, HandleType::kFile, AccessTrigger::kOpen);
  CallbackPermissionGrantObserver observer(
      grant_a, base::BindLambdaForTesting([&] { grant_b.reset(); }));

  permission_context()->NotifyEntryRemovalAttempted(kTestOrigin, kTestPathInfo);
  EXPECT_FALSE(grant_b);
  EXPECT_EQ(grant_a->GetStatus(), PermissionStatus::DENIED);
  EXPECT_EQ(grant_c->GetStatus(), PermissionStatus::DENIED);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, child_a.path));
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      kTestOrigin, child_c.path));
}

// Regression test for crbug.com/589895021: revoking one grant notifies an
// observer that replaces the next grant in the map.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       NextGrantReplacedOnRevokeActiveGrants) {
  const PathInfo path_a(kTestPathInfo.path.AppendASCII("a"));
  const PathInfo path_b(kTestPathInfo.path.AppendASCII("b"));
  auto grant_a = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_a, HandleType::kFile, AccessTrigger::kOpen);
  auto file_grant_b = permission_context()->GetReadPermissionGrant(
      kTestOrigin, path_b, HandleType::kFile, AccessTrigger::kOpen);
  // Requesting a directory grant for `path_b` replaces its file grant, which
  // is set to `DENIED` and removed from the map.
  scoped_refptr<content::FileSystemAccessPermissionGrant> dir_grant_b;
  CallbackPermissionGrantObserver observer(
      grant_a, base::BindLambdaForTesting([&] {
        dir_grant_b = permission_context()->GetReadPermissionGrant(
            kTestOrigin, path_b, HandleType::kDirectory,
            AccessTrigger::kDragAndDrop);
        EXPECT_EQ(dir_grant_b->GetStatus(), PermissionStatus::GRANTED);
      }));

  EXPECT_TRUE(permission_context()->RevokeActiveGrantsForTesting(kTestOrigin));
  ASSERT_TRUE(dir_grant_b);
  EXPECT_EQ(grant_a->GetStatus(), PermissionStatus::ASK);
  EXPECT_EQ(dir_grant_b->GetStatus(), PermissionStatus::ASK);
  // The map no longer tracks the replaced grant, so it must stay `DENIED`.
  EXPECT_EQ(file_grant_b->GetStatus(), PermissionStatus::DENIED);
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_Empty) {
  EnableEnterpriseAnalysis(profile());
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindRepeating(
          [](const std::string& contents, const base::FilePath& path) {
            return FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
          }),
      kDummyDmToken));

  std::vector<PathInfo> entries;

  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());
  EXPECT_TRUE(future.Get<0>().empty());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_BadFrameId) {
  EnableEnterpriseAnalysis(profile());
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindRepeating(
          [](const std::string& contents, const base::FilePath& path) {
            return FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
          }),
      kDummyDmToken));

  base::FilePath path = temp_dir_.GetPath().AppendASCII("foo");
  EXPECT_TRUE(CreateNonEmptyFile(path));
  std::vector<PathInfo> entries{
      {PathType::kLocal, path},
  };

  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(
      entries, content::GlobalRenderFrameHostId(), future.GetCallback());
  EXPECT_THAT(future.Get<0>(), testing::ElementsAreArray(entries));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_OneFile) {
  EnableEnterpriseAnalysis(profile());
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindRepeating(
          [](const std::string& contents, const base::FilePath& path) {
            return FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
          }),
      kDummyDmToken));

  base::FilePath path = temp_dir_.GetPath().AppendASCII("foo");
  EXPECT_TRUE(CreateNonEmptyFile(path));
  std::vector<PathInfo> entries{
      {PathType::kLocal, path},
  };

  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());
  EXPECT_THAT(future.Get<0>(), testing::ElementsAreArray(entries));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_OneDirectoryAllowed) {
  base::FilePath path_foo = temp_dir_.GetPath().AppendASCII("foo");
  base::FilePath path_bar = temp_dir_.GetPath().AppendASCII("bar");
  EXPECT_TRUE(CreateNonEmptyFile(path_foo));
  EXPECT_TRUE(CreateNonEmptyFile(path_bar));

  // A directory is allowed if all contained files are allowed.
  EnableEnterpriseAnalysis(profile());
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindLambdaForTesting(
          [path_foo](const std::string& contents, const base::FilePath& path) {
            return FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
          }),
      kDummyDmToken));

  std::vector<PathInfo> entries{
      {PathType::kLocal, temp_dir_.GetPath()},
  };

  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());
  EXPECT_THAT(future.Get<0>(), testing::SizeIs(1));
  EXPECT_EQ(future.Get<0>()[0].path, temp_dir_.GetPath());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_OneDirectoryBlocked) {
  base::FilePath path_foo = temp_dir_.GetPath().AppendASCII("foo");
  base::FilePath path_bar = temp_dir_.GetPath().AppendASCII("bar");
  EXPECT_TRUE(CreateNonEmptyFile(path_foo));
  EXPECT_TRUE(CreateNonEmptyFile(path_bar));

  // A directory is blocked if at least one file is blocked.
  EnableEnterpriseAnalysis(profile());
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindLambdaForTesting([path_foo](const std::string& contents,
                                            const base::FilePath& path) {
        return path == path_foo
                   ? FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"})
                   : FakeContentAnalysisDelegate::DlpResponse(
                         ContentAnalysisResponse::Result::SUCCESS, "rule",
                         ContentAnalysisResponse::Result::TriggeredRule::BLOCK);
      }),
      kDummyDmToken));

  std::vector<PathInfo> entries{
      {PathType::kLocal, temp_dir_.GetPath()},
  };

  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());
  EXPECT_THAT(future.Get<0>(), testing::SizeIs(0));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_TwoFilesOneBlocked) {
  base::FilePath path_foo = temp_dir_.GetPath().AppendASCII("foo");
  base::FilePath path_bar = temp_dir_.GetPath().AppendASCII("bar");
  EXPECT_TRUE(CreateNonEmptyFile(path_foo));
  EXPECT_TRUE(CreateNonEmptyFile(path_bar));

  EnableEnterpriseAnalysis(profile());
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindLambdaForTesting([path_foo](const std::string& contents,
                                            const base::FilePath& path) {
        return path == path_foo
                   ? FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"})
                   : FakeContentAnalysisDelegate::DlpResponse(
                         ContentAnalysisResponse::Result::SUCCESS, "rule",
                         ContentAnalysisResponse::Result::TriggeredRule::BLOCK);
      }),
      kDummyDmToken));

  std::vector<PathInfo> entries{
      {PathType::kLocal, path_foo},
      {PathType::kLocal, path_bar},
  };

  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());
  EXPECT_THAT(future.Get<0>(), testing::SizeIs(1));
  EXPECT_EQ(future.Get<0>()[0].path, path_foo);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_ExternalFile) {
  EnableEnterpriseAnalysis(profile());

  // 1. Set up the external mount point.
  base::FilePath mount_path = temp_dir_.GetPath().AppendASCII("mount");
  ASSERT_TRUE(base::CreateDirectory(mount_path));
  base::FilePath physical_path = mount_path.AppendASCII("foo");
  EXPECT_TRUE(CreateNonEmptyFile(physical_path));

  const std::string mount_name = "test_mount";
  scoped_refptr<storage::ExternalMountPoints> mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
  // Revoke if already exists (should not, but good practice)
  mount_points->RevokeFileSystem(mount_name);
  EXPECT_TRUE(mount_points->RegisterFileSystem(
      mount_name, storage::kFileSystemTypeLocal,
      storage::FileSystemMountOption(), mount_path));
  base::ScopedClosureRunner cleanup_mount(
      base::BindOnce([](scoped_refptr<storage::ExternalMountPoints> mp,
                        std::string name) { mp->RevokeFileSystem(name); },
                     mount_points, mount_name));

  // The virtual path that the FSA manager would see.
  base::FilePath virtual_path =
      mount_points->CreateVirtualRootPath(mount_name).AppendASCII("foo");

  // 2. Set up the fake delegate to verify it receives the PHYSICAL path.
  ContentAnalysisDelegate::SetFactoryForTesting(base::BindRepeating(
      &FakeContentAnalysisDelegate::Create, base::DoNothing(),
      base::BindLambdaForTesting([physical_path](const std::string& contents,
                                                 const base::FilePath& path) {
        // VERIFY: The path passed to the scanner must be the physical path!
        EXPECT_EQ(path, physical_path);
        return FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
      }),
      kDummyDmToken));

  std::vector<PathInfo> entries{
      {PathType::kExternal, virtual_path},
  };

  // 3. Run the check.
  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());

  // VERIFY: The returned entry must have the original VIRTUAL path and
  // kExternal type.
  EXPECT_THAT(future.Get<0>(), testing::ElementsAreArray(entries));
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_ResolutionFailure_FailClosed) {
  EnableEnterpriseAnalysis(profile(), /*fail_closed=*/true);

  // We do NOT register the mount point, so virtual_path will fail to resolve.
  base::FilePath virtual_path(
      FILE_PATH_LITERAL("/special/mount/test_mount/foo"));

  std::vector<PathInfo> entries{
      {PathType::kExternal, virtual_path},
  };

  // Run the check.
  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());

  // VERIFY: The returned entries must be empty because the unresolved file
  // is blocked under the fail-closed policy.
  EXPECT_TRUE(future.Get<0>().empty());
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       CheckPathsAgainstEnterprisePolicy_ResolutionFailure_FailOpen) {
  EnableEnterpriseAnalysis(profile());  // Default policy is fail-open

  // We do NOT register the mount point, so virtual_path will fail to resolve.
  base::FilePath virtual_path(
      FILE_PATH_LITERAL("/special/mount/test_mount/foo"));

  std::vector<PathInfo> entries{
      {PathType::kExternal, virtual_path},
  };

  // Run the check.
  base::test::TestFuture<std::vector<PathInfo>> future;
  permission_context_->CheckPathsAgainstEnterprisePolicy(entries, frame_id(),
                                                         future.GetCallback());

  // VERIFY: The returned entry must have the original VIRTUAL path and
  // kExternal type because the unresolved file is allowed under the fail-open
  // policy.
  EXPECT_THAT(future.Get<0>(), testing::ElementsAreArray(entries));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

#if BUILDFLAG(IS_WIN)
// Regression test for crbug.com/428455312.
// `GetUserDocumentsDirectory()` may return invalid paths on Windows by calling
// `SHGetFolderPath()` Windows OS API, which may return a path value that
// customers and enterprises can override to be an invalid path like
// "C:PC\\Documents".
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_DontBlockOnInvalidPath) {
  base::FilePath home_dir(FILE_PATH_LITERAL("C:PC\\Documents"));
  ScopedHomeDirOverride home_override =
      OverrideHomeDir(home_dir, /*should_skip_check=*/true);

  // The path should not have any effect, and path like the `temp_dir_` should
  // not be blocked. There should be no crash either.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(temp_dir_.GetPath()),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAllowed);
}
#endif  // BUILDFLAG(IS_WIN)

#if !BUILDFLAG(IS_CHROMEOS)
// ChromeOS doesn't use the same method for setting the home path override.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       ConfirmSensitiveEntryAccess_NonAbsolutePath) {
  base::FilePath home_dir(FILE_PATH_LITERAL("./"));
  base::FilePath absolute_home_dir = base::MakeAbsoluteFilePath(home_dir);
  ScopedHomeDirOverride home_override =
      OverrideHomeDir(home_dir, /*should_skip_check=*/true);

  // The home path itself should not be allowed.
  EXPECT_EQ(ConfirmSensitiveEntryAccessSync(
                permission_context(), PathInfo(absolute_home_dir),
                HandleType::kDirectory, AccessTrigger::kOpen),
            SensitiveDirectoryResult::kAbort);

  // The path inside home directory itself should be allowed.
  EXPECT_EQ(
      ConfirmSensitiveEntryAccessSync(
          permission_context(), PathInfo(absolute_home_dir.AppendASCII("foo")),
          HandleType::kDirectory, AccessTrigger::kOpen),
      SensitiveDirectoryResult::kAllowed);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
namespace {

class MockDownloadProtectionService
    : public safe_browsing::DownloadProtectionService {
 public:
  explicit MockDownloadProtectionService(
      safe_browsing::SafeBrowsingServiceImpl* sb_service)
      : safe_browsing::DownloadProtectionService(sb_service) {
    SetEnabled(true);
  }

  MOCK_METHOD(void,
              CheckFileSystemAccessWrite,
              (std::unique_ptr<content::FileSystemAccessWriteItem> item,
               safe_browsing::CheckDownloadCallback callback),
              (override));
};

class SafeBrowsingServiceWithMockDownloadProtection
    : public safe_browsing::TestSafeBrowsingService {
 public:
  SafeBrowsingServiceWithMockDownloadProtection() {
    services_delegate_ =
        safe_browsing::ServicesDelegate::CreateForTest(this, this);
  }

  MockDownloadProtectionService* mock_download_protection_service() const {
    return mock_download_protection_service_;
  }

  void ShutDown() {
    mock_download_protection_service_ = nullptr;
    safe_browsing::TestSafeBrowsingService::ShutDown();
  }

 protected:
  ~SafeBrowsingServiceWithMockDownloadProtection() override = default;

  bool CanCreateDownloadProtectionService() override { return true; }

  safe_browsing::DownloadProtectionService* CreateDownloadProtectionService()
      override {
    auto* service = new MockDownloadProtectionService(this);
    mock_download_protection_service_ = service;
    return service;
  }

 private:
  raw_ptr<MockDownloadProtectionService> mock_download_protection_service_ =
      nullptr;
};

}  // namespace

// Regression test for b/503201581.
// Verifies that when the initiating RenderProcessHost is already destroyed
// (e.g. popup teardown during close), PerformAfterWriteChecks still populates
// item->browser_context from the permission context's profile and runs the
// Safe Browsing download check instead of failing open with UNKNOWN.
TEST_F(ChromeFileSystemAccessPermissionContextTest,
       PerformAfterWriteChecks_MissingRenderProcessHost) {
  auto sb_service =
      base::MakeRefCounted<SafeBrowsingServiceWithMockDownloadProtection>();
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(sb_service.get());
  sb_service->Initialize();
  ASSERT_TRUE(sb_service->mock_download_protection_service());

  auto item = std::make_unique<content::FileSystemAccessWriteItem>();
  item->target_file_path = temp_dir_.GetPath().AppendASCII("test.exe");
  item->full_path = temp_dir_.GetPath().AppendASCII("test.exe.crswap");
  item->sha256_hash = "hash";
  item->size = 100;
  item->frame_url = GURL("https://example.com/popup");
  // Use a non-existent child process ID so RenderProcessHost::FromID returns
  // nullptr, simulating popup renderer teardown.
  const content::GlobalRenderFrameHostId kDeadFrameId(999999, 999999);
  item->initiating_frame_id = kDeadFrameId;

  EXPECT_CALL(*sb_service->mock_download_protection_service(),
              CheckFileSystemAccessWrite(testing::_, testing::_))
      .WillOnce([&](std::unique_ptr<content::FileSystemAccessWriteItem> item,
                    safe_browsing::CheckDownloadCallback callback) {
        EXPECT_EQ(item->browser_context, profile());
        std::move(callback).Run(safe_browsing::DownloadCheckResult::DANGEROUS);
      });

  base::test::TestFuture<
      ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult>
      future;
  permission_context()->PerformAfterWriteChecks(std::move(item), kDeadFrameId,
                                                future.GetCallback());

  EXPECT_EQ(
      future.Get(),
      ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult::kBlock);

  sb_service->ShutDown();
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
}

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       PerformAfterWriteChecks_DestroyedPermissionContextFailsClosed) {
  auto sb_service =
      base::MakeRefCounted<SafeBrowsingServiceWithMockDownloadProtection>();
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(sb_service.get());
  sb_service->Initialize();
  ASSERT_TRUE(sb_service->mock_download_protection_service());

  auto temp_permission_context =
      std::make_unique<ChromeFileSystemAccessPermissionContext>(profile());

  auto item = std::make_unique<content::FileSystemAccessWriteItem>();
  item->target_file_path = temp_dir_.GetPath().AppendASCII("test.exe");
  item->full_path = temp_dir_.GetPath().AppendASCII("test.exe.crswap");
  const content::GlobalRenderFrameHostId kDeadFrameId(999999, 999999);

  base::test::TestFuture<
      ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult>
      future;
  temp_permission_context->PerformAfterWriteChecks(
      std::move(item), kDeadFrameId, future.GetCallback());

  // Destroy the permission context before the posted UI thread task runs.
  temp_permission_context.reset();

  EXPECT_EQ(
      future.Get(),
      ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult::kBlock);

  sb_service->ShutDown();
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
}
#endif  // BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)

TEST_F(ChromeFileSystemAccessPermissionContextTest,
       UserGuardContentSettingAllowDowngradedToAsk) {
  SetContentSettingValueForOrigin(kTestOrigin,
                                  ContentSettingsType::FILE_SYSTEM_READ_GUARD,
                                  CONTENT_SETTING_ALLOW);
  SetContentSettingValueForOrigin(kTestOrigin,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_ALLOW);
  EXPECT_TRUE(permission_context()->CanRequestObjectPermission(kTestOrigin));

  auto read_grant = permission_context()->GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(read_grant->GetStatus(), PermissionStatus::ASK);

  auto write_grant = permission_context()->GetWritePermissionGrant(
      kTestOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(write_grant->GetStatus(), PermissionStatus::ASK);

#if !BUILDFLAG(IS_ANDROID)
  // Persisted grants on `kTestOrigin` remain visible via
  // `ObjectPermissionContextBase` even when user `WRITE_GUARD` is `ALLOW`.
  permission_context()->SetOriginHasExtendedPermissionForTesting(kTestOrigin);
  {
    auto saved_grant = permission_context()->GetWritePermissionGrant(
        kTestOrigin, kTestPathInfo2, HandleType::kFile, AccessTrigger::kSave);
    EXPECT_EQ(saved_grant->GetStatus(), PermissionStatus::GRANTED);
  }
  EXPECT_THAT(permission_context()->GetGrantedPaths(kTestOrigin),
              testing::ElementsAre(kTestPathInfo2.path));
#endif

  // Blocking `WRITE_GUARD` still disables persisted-object requests.
  SetContentSettingValueForOrigin(kTestOrigin2,
                                  ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                  CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(permission_context()->CanRequestObjectPermission(kTestOrigin2));

  // Allowlist providers (`WebUIAllowlist`) retain `ALLOW` and disable
  // persisted-object requests.
  auto* allowlist = WebUIAllowlist::GetOrCreate(browser_context());
  allowlist->RegisterAutoGrantedPermission(
      kChromeOrigin, ContentSettingsType::FILE_SYSTEM_READ_GUARD);
  allowlist->RegisterAutoGrantedPermission(
      kChromeOrigin, ContentSettingsType::FILE_SYSTEM_WRITE_GUARD);
  EXPECT_FALSE(permission_context()->CanRequestObjectPermission(kChromeOrigin));
  auto webui_read = permission_context()->GetReadPermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  auto webui_write = permission_context()->GetWritePermissionGrant(
      kChromeOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(webui_read->GetStatus(), PermissionStatus::GRANTED);
  EXPECT_EQ(webui_write->GetStatus(), PermissionStatus::GRANTED);

  const url::Origin kDevToolsOrigin =
      url::Origin::Create(GURL("devtools://devtools"));
  allowlist->RegisterAutoGrantedPermission(
      kDevToolsOrigin, ContentSettingsType::FILE_SYSTEM_WRITE_GUARD);
  EXPECT_FALSE(
      permission_context()->CanRequestObjectPermission(kDevToolsOrigin));
  auto devtools_write = permission_context()->GetWritePermissionGrant(
      kDevToolsOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(devtools_write->GetStatus(), PermissionStatus::GRANTED);

  // Remote DevTools frontends are not allowlisted.
  const url::Origin kDevToolsRemoteOrigin =
      url::Origin::Create(GURL("devtools://devtools-remote"));
  EXPECT_TRUE(
      permission_context()->CanRequestObjectPermission(kDevToolsRemoteOrigin));
  auto devtools_remote_write = permission_context()->GetWritePermissionGrant(
      kDevToolsRemoteOrigin, kTestPathInfo, HandleType::kFile,
      AccessTrigger::kLoadFromStorage);
  EXPECT_EQ(devtools_remote_write->GetStatus(), PermissionStatus::ASK);
}
