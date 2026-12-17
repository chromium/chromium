// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/chrome_download_manager_delegate.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/download/download_confirmation_reason.h"
#include "chrome/browser/download/download_confirmation_result.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/download/download_core_service_impl.h"
#include "chrome/browser/download/download_file_picker.h"
#include "chrome/browser/download/download_item_model.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/download/insecure_download_blocking.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_tab_state.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/download/public/common/download_danger_type.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_item_rename_handler.h"
#include "components/download/public/common/download_stats.h"
#include "components/download/public/common/download_target_info.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/buildflags.h"
#include "components/safe_search_api/safe_search_util.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/mock_download_manager.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/network_change_notifier.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "components/safe_browsing/content/common/file_type_policies/file_type_policies_test_util.h"
#endif

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/safe_browsing/download_protection/download_protection_service.h"
#include "chrome/browser/safe_browsing/download_protection/download_protection_util.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "services/network/test/test_url_loader_factory.h"
#endif

#if BUILDFLAG(ENABLE_PLUGINS)
#include "content/public/browser/plugin_service.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/download/android/download_dialog_utils.h"
#include "chrome/browser/download/android/download_utils.h"
#include "chrome/browser/download/android/insecure_download_dialog_bridge.h"
#include "chrome/browser/download/download_dialog_types.h"
#include "chrome/browser/download/download_prompt_status.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "chrome/browser/ash/policy/skyvault/policy_utils.h"
#endif

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "components/enterprise/obfuscation/core/download_obfuscator.h"
#include "components/enterprise/obfuscation/core/utils.h"
#endif

using download::DownloadItem;
using download::DownloadPathReservationTracker;
using download::PathValidationResult;
using ConnectionType = net::NetworkChangeNotifier::ConnectionType;
using safe_browsing::DownloadFileType;
using ::testing::_;
using ::testing::AnyNumber;
using ::testing::AtMost;
using ::testing::DoAll;
using ::testing::Invoke;
using ::testing::Ref;
using ::testing::Return;
using ::testing::ReturnArg;
using ::testing::ReturnPointee;
using ::testing::ReturnRef;
using ::testing::ReturnRefOfCopy;
using ::testing::SetArgPointee;
using ::testing::StrictMock;
using ::testing::WithArg;
using url::Origin;

namespace {

class MockWebContentsDelegate : public content::WebContentsDelegate {
 public:
  ~MockWebContentsDelegate() override = default;
  MOCK_METHOD(void,
              CanDownload,
              (const GURL&,
               const std::string&,
               base::OnceCallback<void(bool)> callback),
              (override));
  MOCK_METHOD(content::FullscreenState,
              GetFullscreenState,
              (const content::WebContents* web_contents),
              (const, override));
  MOCK_METHOD(void,
              ExitFullscreenModeForTab,
              (content::WebContents * web_contents),
              (override));
};

ACTION_P3(ScheduleCallback2, result0, result1) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(arg0), result0, result1));
}

// Subclass of the ChromeDownloadManagerDelegate that replaces a few interaction
// points for ease of testing.
class TestChromeDownloadManagerDelegate : public ChromeDownloadManagerDelegate {
 public:
  explicit TestChromeDownloadManagerDelegate(Profile* profile)
      : ChromeDownloadManagerDelegate(profile) {
    ON_CALL(*this, MockCheckDownloadUrl(_, _))
        .WillByDefault(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
    ON_CALL(*this, GetDownloadProtectionService())
        .WillByDefault(Return(nullptr));
#endif
    ON_CALL(*this, MockReserveVirtualPath(_, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(PathValidationResult::SUCCESS),
                             ReturnArg<1>()));
  }

  ~TestChromeDownloadManagerDelegate() override = default;

  // The concrete implementation talks to the ExtensionDownloadsEventRouter to
  // dispatch a OnDeterminingFilename event. While we would like to test this as
  // well in this unit test, we are currently going to rely on the extension
  // browser test to provide test coverage here. Instead we are going to mock it
  // out for unit tests.
  void NotifyExtensions(download::DownloadItem* download,
                        const base::FilePath& suggested_virtual_path,
                        NotifyExtensionsCallback callback) override {
    std::move(callback).Run(base::FilePath(),
                            DownloadPathReservationTracker::UNIQUIFY);
  }

  // DownloadPathReservationTracker talks to the underlying file system. For
  // tests we are going to mock it out so that we can test how
  // ChromeDownloadManagerDelegate responds to various DownloadTargetDeterminer
  // results.
  void ReserveVirtualPath(
      download::DownloadItem* download,
      const base::FilePath& virtual_path,
      bool create_directory,
      DownloadPathReservationTracker::FilenameConflictAction conflict_action,
      const base::FilePath& containment_directory,
      DownloadTargetDeterminerDelegate::ReservedPathCallback callback)
      override {
    PathValidationResult result = PathValidationResult::SUCCESS;
    base::FilePath path_to_return = MockReserveVirtualPath(
        download, virtual_path, create_directory, conflict_action, &result);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), result, path_to_return));
  }

#if BUILDFLAG(IS_ANDROID)
  void OnDownloadCanceled(download::DownloadItem* download,
                          bool has_no_external_storage) override {}
#endif

  MOCK_METHOD5(
      MockReserveVirtualPath,
      base::FilePath(download::DownloadItem*,
                     const base::FilePath&,
                     bool,
                     DownloadPathReservationTracker::FilenameConflictAction,
                     PathValidationResult*));

  // The concrete implementation invokes SafeBrowsing's
  // DownloadProtectionService. Now that SafeBrowsingService is testable, we
  // should migrate to using TestSafeBrowsingService instead.
  void CheckDownloadUrl(DownloadItem* download,
                        const base::FilePath& virtual_path,
                        CheckDownloadUrlCallback callback) override {
    std::move(callback).Run(MockCheckDownloadUrl(download, virtual_path));
  }

  MOCK_METHOD2(MockCheckDownloadUrl,
               download::DownloadDangerType(DownloadItem*,
                                            const base::FilePath&));

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
  MOCK_METHOD0(GetDownloadProtectionService,
               safe_browsing::DownloadProtectionService*());
#endif

  void RequestConfirmation(
      DownloadItem* item,
      const base::FilePath& path,
      DownloadConfirmationReason reason,
      DownloadTargetDeterminerDelegate::ConfirmationCallback cb) override {
    RequestConfirmation_(item, path, reason, cb);
  }

  // The concrete implementation on desktop just invokes a file picker. Android
  // has a non-trivial implementation. The former is tested via browser tests,
  // and the latter is exercised in this unit test.
  MOCK_METHOD4(RequestConfirmation_,
               void(DownloadItem*,
                    const base::FilePath&,
                    DownloadConfirmationReason,
                    DownloadTargetDeterminerDelegate::ConfirmationCallback&));

  // For testing the concrete implementation.
  void RequestConfirmationConcrete(
      DownloadItem* download_item,
      const base::FilePath& path,
      DownloadConfirmationReason reason,
      DownloadTargetDeterminerDelegate::ConfirmationCallback& callback) {
    ChromeDownloadManagerDelegate::RequestConfirmation(
        download_item, path, reason, std::move(callback));
  }

  void ShowFilePickerForDownload(
      DownloadItem* download,
      const base::FilePath& path,
      DownloadTargetDeterminerDelegate::ConfirmationCallback callback)
      override {
    show_file_picker_called_ = true;
    std::move(callback).Run(DownloadConfirmationResult::CONFIRMED,
                            ui::SelectedFileInfo(path));
  }
  bool show_file_picker_called() const { return show_file_picker_called_; }
  void reset_show_file_picker_called() { show_file_picker_called_ = false; }

  void DetermineLocalPath(download::DownloadItem* download,
                          const base::FilePath& virtual_path,
                          download::LocalPathCallback callback) override {
    std::move(callback).Run(virtual_path, virtual_path.BaseName());
  }

  void CallBaseDetermineLocalPath(download::DownloadItem* download,
                                  const base::FilePath& virtual_path,
                                  download::LocalPathCallback callback) {
    ChromeDownloadManagerDelegate::DetermineLocalPath(download, virtual_path,
                                                      std::move(callback));
  }

 private:
  bool show_file_picker_called_ = false;
  friend class ChromeDownloadManagerDelegateTest;
};

class ChromeDownloadManagerDelegateTest
    : public ChromeRenderViewHostTestHarness {
 public:
  // Result of calling DetermineDownloadTarget.
  ChromeDownloadManagerDelegateTest();

  // ::testing::Test
  void SetUp() override;
  void TearDown() override;

  // Verifies and clears test expectations for |delegate_| and
  // |download_manager_|.
  void VerifyAndClearExpectations();

  // Creates MockDownloadItem and sets up default expectations.
  std::unique_ptr<download::MockDownloadItem> CreateActiveDownloadItem(
      int32_t id);

  // Given the relative path |path|, returns the full path under the temporary
  // downloads directory.
  base::FilePath GetPathInDownloadDir(const char* path);

  download::DownloadTargetInfo DetermineDownloadTarget(DownloadItem* download);

  void OnConfirmationCallbackComplete(
      DownloadTargetDeterminerDelegate::ConfirmationCallback callback,
      DownloadConfirmationResult result,
      const ui::SelectedFileInfo& selected_file_info);

  base::FilePath GetDownloadDirectory() const { return test_download_dir_; }
  TestChromeDownloadManagerDelegate* delegate();
  content::MockDownloadManager* download_manager();
  DownloadPrefs* download_prefs();
  PrefService* pref_service();

  // Creates a mock download item as used by mixed download blocking tests.
  std::unique_ptr<download::MockDownloadItem>
  PrepareDownloadItemForInsecureBlocking(
      const GURL& download_url,
      const std::optional<url::Origin>& request_initiator,
      const std::optional<GURL>& redirect_url,
      const std::optional<GURL>& frame_url = std::nullopt,
      const std::optional<GURL>& tab_url = std::nullopt,
      ui::PageTransition transition_type = ui::PAGE_TRANSITION_LINK);

  const std::vector<uint32_t>& download_ids() const { return download_ids_; }
  void GetNextId(uint32_t next_id) { download_ids_.emplace_back(next_id); }

  void VerifyMixedContentExtensionOverride(
      DownloadItem* download_item,
      const base::FieldTrialParams& parameters,
      download::DownloadInterruptReason interrupt_reason,
      download::DownloadItem::InsecureDownloadStatus insecure_download_status);

  MockWebContentsDelegate* web_contents_delegate() {
    return &web_contents_delegate_;
  }

 private:
  base::FilePath test_download_dir_;
  raw_ptr<sync_preferences::TestingPrefServiceSyncable> pref_service_ = nullptr;
  std::unique_ptr<content::MockDownloadManager> download_manager_;
  raw_ptr<TestChromeDownloadManagerDelegate> delegate_ = nullptr;
  testing::NiceMock<MockWebContentsDelegate> web_contents_delegate_;
  std::vector<uint32_t> download_ids_;
  TestingProfileManager testing_profile_manager_;
};

ChromeDownloadManagerDelegateTest::ChromeDownloadManagerDelegateTest()
    : ChromeRenderViewHostTestHarness(
          base::test::TaskEnvironment::TimeSource::MOCK_TIME),
      download_manager_(new ::testing::NiceMock<content::MockDownloadManager>),
      testing_profile_manager_(TestingBrowserProcess::GetGlobal()) {}

void ChromeDownloadManagerDelegateTest::SetUp() {
  ChromeRenderViewHostTestHarness::SetUp();

  CHECK(profile());

  test_download_dir_ = profile()->GetPath().AppendASCII("TestDownloadDir");
  ASSERT_TRUE(base::CreateDirectory(test_download_dir_));

  auto delegate =
      std::make_unique<::testing::NiceMock<TestChromeDownloadManagerDelegate>>(
          profile());
  delegate_ = delegate.get();
  DownloadCoreServiceFactory::GetForBrowserContext(profile())
      ->SetDownloadManagerDelegateForTesting(std::move(delegate));
  download_prefs()->SkipSanitizeDownloadTargetPathForTesting();
  download_prefs()->SetDownloadPath(test_download_dir_);
  delegate_->SetDownloadManager(download_manager_.get());
  pref_service_ = profile()->GetTestingPrefService();
  web_contents()->SetDelegate(&web_contents_delegate_);

#if BUILDFLAG(IS_ANDROID)
  pref_service_->SetInteger(prefs::kPromptForDownloadAndroid,
                            static_cast<int>(DownloadPromptStatus::DONT_SHOW));
#endif
}

void ChromeDownloadManagerDelegateTest::TearDown() {
  base::RunLoop().RunUntilIdle();
  pref_service_ = nullptr;
  delegate_->Shutdown();
  delegate_ = nullptr;
  ::testing::Mock::VerifyAndClearExpectations(download_manager_.get());
  ChromeRenderViewHostTestHarness::TearDown();
}

void ChromeDownloadManagerDelegateTest::VerifyAndClearExpectations() {
  ::testing::Mock::VerifyAndClearExpectations(delegate_);
  ::testing::Mock::VerifyAndClearExpectations(download_manager_.get());
}

std::unique_ptr<download::MockDownloadItem>
ChromeDownloadManagerDelegateTest::CreateActiveDownloadItem(int32_t id) {
  std::unique_ptr<download::MockDownloadItem> item(
      new ::testing::NiceMock<download::MockDownloadItem>());
  ON_CALL(*item, GetURL()).WillByDefault(ReturnRefOfCopy(GURL()));
  ON_CALL(*item, GetTabUrl()).WillByDefault(ReturnRefOfCopy(GURL()));
  ON_CALL(*item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>()));
  ON_CALL(*item, GetDangerType())
      .WillByDefault(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
  ON_CALL(*item, GetForcedFilePath())
      .WillByDefault(ReturnRefOfCopy(base::FilePath()));
  ON_CALL(*item, GetFullPath())
      .WillByDefault(ReturnRefOfCopy(base::FilePath()));
  ON_CALL(*item, GetHash())
      .WillByDefault(ReturnRefOfCopy(std::string()));
  ON_CALL(*item, GetId())
      .WillByDefault(Return(id));
  ON_CALL(*item, GetLastReason())
      .WillByDefault(Return(download::DOWNLOAD_INTERRUPT_REASON_NONE));
  ON_CALL(*item, GetReferrerUrl())
      .WillByDefault(ReturnRefOfCopy(GURL()));
  ON_CALL(*item, GetRequestInitiator())
      .WillByDefault(ReturnRefOfCopy(std::optional<Origin>()));
  ON_CALL(*item, GetState())
      .WillByDefault(Return(DownloadItem::IN_PROGRESS));
  ON_CALL(*item, GetTargetFilePath())
      .WillByDefault(ReturnRefOfCopy(base::FilePath()));
  ON_CALL(*item, GetTransitionType())
      .WillByDefault(Return(ui::PAGE_TRANSITION_LINK));
  ON_CALL(*item, HasUserGesture())
      .WillByDefault(Return(false));
  ON_CALL(*item, IsDangerous())
      .WillByDefault(Return(false));
  ON_CALL(*item, IsTemporary())
      .WillByDefault(Return(false));
  std::string guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
  ON_CALL(*item, GetGuid()).WillByDefault(ReturnRefOfCopy(guid));
  content::DownloadItemUtils::AttachInfoForTesting(item.get(), profile(),
                                                   web_contents());
  EXPECT_CALL(*download_manager_, GetDownload(id))
      .WillRepeatedly(Return(item.get()));
  EXPECT_CALL(*download_manager_, GetDownloadByGuid(guid))
      .WillRepeatedly(Return(item.get()));
  return item;
}

base::FilePath ChromeDownloadManagerDelegateTest::GetPathInDownloadDir(
    const char* relative_path) {
  base::FilePath full_path = GetDownloadDirectory().AppendASCII(relative_path);
  return full_path.NormalizePathSeparators();
}

download::DownloadTargetInfo
ChromeDownloadManagerDelegateTest::DetermineDownloadTarget(
    DownloadItem* download_item) {
  base::test::TestFuture<download::DownloadTargetInfo> future;
  base::OnceCallback callback = future.GetCallback();
  EXPECT_TRUE(delegate()->DetermineDownloadTarget(download_item, &callback));
  EXPECT_FALSE(callback);  // DetermineDownloadTarget() took the callback.
  return future.Get();
}

void ChromeDownloadManagerDelegateTest::OnConfirmationCallbackComplete(
    DownloadTargetDeterminerDelegate::ConfirmationCallback callback,
    DownloadConfirmationResult result,
    const ui::SelectedFileInfo& selected_file_info) {
  delegate_->OnConfirmationCallbackComplete(std::move(callback), result,
                                            selected_file_info);
}

TestChromeDownloadManagerDelegate*
    ChromeDownloadManagerDelegateTest::delegate() {
  return delegate_;
}

content::MockDownloadManager*
    ChromeDownloadManagerDelegateTest::download_manager() {
  return download_manager_.get();
}

DownloadPrefs* ChromeDownloadManagerDelegateTest::download_prefs() {
  return delegate_->download_prefs();
}

PrefService* ChromeDownloadManagerDelegateTest::pref_service() {
  return pref_service_;
}

std::unique_ptr<download::MockDownloadItem>
ChromeDownloadManagerDelegateTest::PrepareDownloadItemForInsecureBlocking(
    const GURL& download_url,
    const std::optional<Origin>& request_initiator,
    const std::optional<GURL>& redirect_url,
    const std::optional<GURL>& frame_url,
    const std::optional<GURL>& tab_url,
    ui::PageTransition transition_type) {
  if (frame_url.has_value()) {
    NavigateAndCommit(*frame_url);
  }
  content::RenderFrameHostTester::For(main_rfh())->ClearConsoleMessages();

  std::vector<GURL> url_chain;
  if (redirect_url.has_value())
    url_chain.push_back(redirect_url.value());
  // The redirect chain always contains the final destination at the end.
  url_chain.push_back(download_url);
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  ON_CALL(*download_item, GetURL())
      .WillByDefault(ReturnRefOfCopy(download_url));
  ON_CALL(*download_item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(url_chain));
  ON_CALL(*download_item, GetRequestInitiator())
      .WillByDefault(ReturnRefOfCopy(request_initiator));
  if (tab_url.has_value()) {
    ON_CALL(*download_item, GetTabUrl())
        .WillByDefault(ReturnRefOfCopy(*tab_url));
  }
  ON_CALL(*download_item, GetTransitionType())
      .WillByDefault(Return(transition_type));
  return download_item;
}

// Determine download target for |download_item| after enabling active content
// download blocking with the |parameters| enabled. Verify
// |interrupt_reason| and |insecure_download_status|. Used by
// BlockedAsActiveContent_ tests.
void ChromeDownloadManagerDelegateTest::VerifyMixedContentExtensionOverride(
    DownloadItem* download_item,
    const base::FieldTrialParams& parameters,
    download::DownloadInterruptReason interrupt_reason,
    download::DownloadItem::InsecureDownloadStatus insecure_download_status) {
  base::test::ScopedFeatureList feature_list;

  feature_list.InitAndEnableFeatureWithParameters(
      download::features::kTreatUnsafeDownloadsAsActive, parameters);

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item);

  EXPECT_EQ(interrupt_reason, target_info.interrupt_reason);
  EXPECT_EQ(insecure_download_status, target_info.insecure_download_status);
}

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
class ChromeDownloadManagerDelegateAccountCaptureTest
    : public ChromeDownloadManagerDelegateTest {
 public:
  // Capturing the account asks the profile's `IdentityManager` for the
  // accounts signed in on the web, which makes its sign-in client start a
  // request. The client built here sends it to `test_url_loader_factory_`
  // instead of the network.
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                ChromeSigninClientFactory::GetInstance(),
                base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                    &test_url_loader_factory_)}});
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      enterprise_connectors::kEnterpriseActiveAccountMetaTag};
  // Mutable so that `GetTestingFactories()`, which is const, can hand it out.
  mutable network::TestURLLoaderFactory test_url_loader_factory_;
};
#endif  // BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)

}  // namespace

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
// The content area account is attached to a download when it is created.
TEST_F(ChromeDownloadManagerDelegateAccountCaptureTest,
       AttachExtraInfoCapturesAccount) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile()->GetPrefs(), enterprise_connectors::FILE_DOWNLOADED,
      R"({"service_provider": "google",
          "enable": [{"url_list": ["*"], "tags": ["dlp"]}]})");

  GURL tab_url("https://mail.google.com/mail/u/0/");
  NavigateAndCommit(tab_url);
  std::unique_ptr<download::MockDownloadItem> item =
      CreateActiveDownloadItem(0);
  ON_CALL(*item, GetTabUrl()).WillByDefault(ReturnRefOfCopy(tab_url));
  ASSERT_EQ(
      std::nullopt,
      enterprise_connectors::DownloadContentAreaAccountData::GetCapturedEmail(
          *item));

  delegate()->AttachExtraInfo(item.get());

  // No account is signed in on the web in this test, so what is captured is
  // an empty email.
  EXPECT_EQ(
      std::optional<std::string>(""),
      enterprise_connectors::DownloadContentAreaAccountData::GetCapturedEmail(
          *item));
}
#endif  // BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)

TEST_F(ChromeDownloadManagerDelegateTest, LastSavePath) {
  GURL download_url("http://example.com/foo.txt");

  std::unique_ptr<download::MockDownloadItem> save_as_download =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*save_as_download, GetURL())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(download_url));
  ON_CALL(*save_as_download, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{download_url}));
  EXPECT_CALL(*save_as_download, GetTargetDisposition())
      .Times(AnyNumber())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_PROMPT));

  std::unique_ptr<download::MockDownloadItem> automatic_download =
      CreateActiveDownloadItem(1);
  EXPECT_CALL(*automatic_download, GetURL())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(download_url));
  ON_CALL(*automatic_download, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{download_url}));
  EXPECT_CALL(*automatic_download, GetTargetDisposition())
      .Times(AnyNumber())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_OVERWRITE));

  {
    // When the prompt is displayed for the first download, the user selects a
    // path in a different directory.
    base::FilePath expected_prompt_path(GetPathInDownloadDir("foo.txt"));
    base::FilePath user_selected_path(GetPathInDownloadDir("bar/baz.txt"));
    EXPECT_CALL(*delegate(), RequestConfirmation_(save_as_download.get(),
                                                  expected_prompt_path, _, _))
        .WillOnce(WithArg<3>(
            ScheduleCallback2(DownloadConfirmationResult::CONFIRMED,
                              ui::SelectedFileInfo(user_selected_path))));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(save_as_download.get());
    EXPECT_EQ(user_selected_path, target_info.target_path);
    VerifyAndClearExpectations();
  }

  {
    // The prompt path for the second download is the user selected directory
    // from the previous download.
    base::FilePath expected_prompt_path(GetPathInDownloadDir("bar/foo.txt"));
    EXPECT_CALL(*delegate(), RequestConfirmation_(save_as_download.get(),
                                                  expected_prompt_path, _, _))
        .WillOnce(WithArg<3>(ScheduleCallback2(
            DownloadConfirmationResult::CANCELED, ui::SelectedFileInfo())));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(save_as_download.get());
    VerifyAndClearExpectations();
  }

  {
    // Start an automatic download. This one should get the default download
    // path since the last download path only affects Save As downloads.
    base::FilePath expected_path(GetPathInDownloadDir("foo.txt"));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(automatic_download.get());
    EXPECT_EQ(expected_path, target_info.target_path);
    VerifyAndClearExpectations();
  }

  {
    // The prompt path for the next download should be the default.
    download_prefs()->SetSaveFilePath(download_prefs()->DownloadPath());
    base::FilePath expected_prompt_path(GetPathInDownloadDir("foo.txt"));
    EXPECT_CALL(*delegate(), RequestConfirmation_(save_as_download.get(),
                                                  expected_prompt_path, _, _))
        .WillOnce(WithArg<3>(ScheduleCallback2(
            DownloadConfirmationResult::CANCELED, ui::SelectedFileInfo())));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(save_as_download.get());
    VerifyAndClearExpectations();
  }
}

TEST_F(ChromeDownloadManagerDelegateTest, ConflictAction) {
  const GURL kUrl("http://example.com/foo");
  const std::string kTargetDisposition("attachment; filename=\"foo.txt\"");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(kUrl));
  ON_CALL(*download_item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{kUrl}));
  EXPECT_CALL(*download_item, GetContentDisposition())
      .WillRepeatedly(Return(kTargetDisposition));

  base::FilePath kExpectedPath = GetPathInDownloadDir("bar.txt");

  EXPECT_CALL(*delegate(), MockReserveVirtualPath(_, _, _, _, _))
      .WillOnce(DoAll(SetArgPointee<4>(PathValidationResult::CONFLICT),
                      ReturnArg<1>()));
  EXPECT_CALL(*delegate(),
              RequestConfirmation_(
                  _, _, DownloadConfirmationReason::TARGET_CONFLICT, _))
      .WillOnce(
          WithArg<3>(ScheduleCallback2(DownloadConfirmationResult::CONFIRMED,
                                       ui::SelectedFileInfo(kExpectedPath))));
  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DownloadItem::TARGET_DISPOSITION_PROMPT,
            target_info.target_disposition);
  EXPECT_EQ(kExpectedPath, target_info.target_path);

  VerifyAndClearExpectations();
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
TEST_F(ChromeDownloadManagerDelegateTest, MaybeDangerousContent) {
#if BUILDFLAG(ENABLE_PLUGINS)
  content::PluginService::GetInstance()->Init();
#endif

  GURL url("http://example.com/foo");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(url));
  ON_CALL(*download_item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{url}));
  EXPECT_CALL(*download_item, GetTargetDisposition())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_OVERWRITE));
  EXPECT_CALL(*delegate(), MockCheckDownloadUrl(_, _))
      .WillRepeatedly(
          Return(download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT));

  {
    const std::string kDangerousContentDisposition(
        "attachment; filename=\"foo.swf\"");
    EXPECT_CALL(*download_item, GetContentDisposition())
        .WillRepeatedly(Return(kDangerousContentDisposition));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());

    EXPECT_EQ(DownloadFileType::ALLOW_ON_USER_GESTURE,
              DownloadItemModel(download_item.get()).GetDangerLevel());
    EXPECT_EQ(download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
              target_info.danger_type);
  }

  {
    const std::string kSafeContentDisposition(
        "attachment; filename=\"foo.txt\"");
    EXPECT_CALL(*download_item, GetContentDisposition())
        .WillRepeatedly(Return(kSafeContentDisposition));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());
    EXPECT_EQ(DownloadFileType::NOT_DANGEROUS,
              DownloadItemModel(download_item.get()).GetDangerLevel());
    EXPECT_EQ(download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
              target_info.danger_type);
  }

  {
    const std::string kModerateContentDisposition(
        "attachment; filename=\"foo.crx\"");
    EXPECT_CALL(*download_item, GetContentDisposition())
        .WillRepeatedly(Return(kModerateContentDisposition));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());
    EXPECT_EQ(DownloadFileType::ALLOW_ON_USER_GESTURE,
              DownloadItemModel(download_item.get()).GetDangerLevel());
    EXPECT_EQ(download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
              target_info.danger_type);
  }
}

TEST_F(ChromeDownloadManagerDelegateTest, DragAndDropDangerous) {
#if BUILDFLAG(ENABLE_PLUGINS)
  content::PluginService::GetInstance()->Init();
#endif

  GURL url("http://example.com/foo");
  base::FilePath path(GetPathInDownloadDir("foo.evil_file_type"));
  safe_browsing::FileTypePoliciesTestOverlay scoped_dangerous =
      safe_browsing::ScopedMarkAllFilesDangerousForTesting();

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(url));
  ON_CALL(*download_item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{url}));
  EXPECT_CALL(*download_item, GetDownloadSource())
      .WillRepeatedly(Return(download::DownloadSource::DRAG_AND_DROP));
  EXPECT_CALL(*download_item, GetForcedFilePath())
      .WillRepeatedly(ReturnRef(path));
  EXPECT_CALL(*delegate(), MockCheckDownloadUrl(_, _))
      .WillRepeatedly(
          Return(download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT));

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());

  EXPECT_EQ(DownloadFileType::DANGEROUS,
            DownloadItemModel(download_item.get()).GetDangerLevel());
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

TEST_F(ChromeDownloadManagerDelegateTest, BlockedByPolicy) {
  const GURL kUrl("http://example.com/foo");
  const std::string kTargetDisposition("attachment; filename=\"foo.txt\"");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(kUrl));
  ON_CALL(*download_item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{kUrl}));
  EXPECT_CALL(*download_item, GetContentDisposition())
      .WillRepeatedly(Return(kTargetDisposition));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  base::FilePath kExpectedPath = GetPathInDownloadDir("bar.txt");


  EXPECT_CALL(*delegate(), MockReserveVirtualPath(_, _, _, _, _))
      .WillOnce(DoAll(SetArgPointee<4>(PathValidationResult::CONFLICT),
                      ReturnArg<1>()));
  EXPECT_CALL(*delegate(),
              RequestConfirmation_(
                  _, _, DownloadConfirmationReason::TARGET_CONFLICT, _))
      .WillOnce(
          WithArg<3>(ScheduleCallback2(DownloadConfirmationResult::CONFIRMED,
                                       ui::SelectedFileInfo(kExpectedPath))));

  pref_service()->SetInteger(
      policy::policy_prefs::kDownloadRestrictions,
      static_cast<int>(policy::DownloadRestriction::ALL_FILES));

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
            target_info.interrupt_reason);

  VerifyAndClearExpectations();
}

TEST_F(ChromeDownloadManagerDelegateTest, NoSafetyChecksNotBlockedByPolicy) {
  const GURL kUrl("http://example.com/foo");
  const std::string kTargetDisposition("attachment; filename=\"foo.txt\"");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(kUrl));
  ON_CALL(*download_item, GetUrlChain())
      .WillByDefault(ReturnRefOfCopy(std::vector<GURL>{kUrl}));
  EXPECT_CALL(*download_item, GetContentDisposition())
      .WillRepeatedly(Return(kTargetDisposition));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(false));

  base::FilePath kExpectedPath = GetPathInDownloadDir("bar.txt");


  EXPECT_CALL(*delegate(), MockReserveVirtualPath(_, _, _, _, _))
      .WillOnce(DoAll(SetArgPointee<4>(PathValidationResult::CONFLICT),
                      ReturnArg<1>()));
  EXPECT_CALL(*delegate(),
              RequestConfirmation_(
                  _, _, DownloadConfirmationReason::TARGET_CONFLICT, _))
      .WillOnce(
          WithArg<3>(ScheduleCallback2(DownloadConfirmationResult::CONFIRMED,
                                       ui::SelectedFileInfo(kExpectedPath))));

  pref_service()->SetInteger(
      policy::policy_prefs::kDownloadRestrictions,
      static_cast<int>(policy::DownloadRestriction::ALL_FILES));

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);

  VerifyAndClearExpectations();
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromeDownloadManagerDelegateTest, InterceptDownloadByOfflinePages) {
  const GURL kUrl("http://example.com/foo");
  std::string mime_type = "text/html";
  bool should_intercept = false;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        download::features::kEnableDownloadSaveAsContextMenu);
    base::android::device_info::set_is_desktop_for_testing(false);
    base::ScopedClosureRunner reset_desktop(base::BindOnce(
        &base::android::device_info::reset_is_desktop_for_testing));
    should_intercept = delegate()->InterceptDownloadIfApplicable(
        kUrl, "", "", mime_type, "", 10, false /*is_transient*/,
        false /*is_content_initiated*/, nullptr);
    EXPECT_TRUE(should_intercept);

    base::android::device_info::set_is_desktop_for_testing(true);
    should_intercept = delegate()->InterceptDownloadIfApplicable(
        kUrl, "", "", mime_type, "", 10, false /*is_transient*/,
        false /*is_content_initiated*/, nullptr);
    EXPECT_FALSE(should_intercept);
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        download::features::kEnableDownloadSaveAsContextMenu);

    base::android::device_info::set_is_desktop_for_testing(false);
    base::ScopedClosureRunner reset_desktop(base::BindOnce(
        &base::android::device_info::reset_is_desktop_for_testing));
    should_intercept = delegate()->InterceptDownloadIfApplicable(
        kUrl, "", "", mime_type, "", 10, false /*is_transient*/,
        false /*is_content_initiated*/, nullptr);
    EXPECT_FALSE(should_intercept);
  }

  should_intercept = delegate()->InterceptDownloadIfApplicable(
      kUrl, "", "", mime_type, "", 10, false /*is_transient*/,
      true /*is_content_initiated*/, nullptr);
  EXPECT_FALSE(should_intercept);

  should_intercept = delegate()->InterceptDownloadIfApplicable(
      kUrl, "", "", mime_type, "", 10, true /*is_transient*/,
      false /*is_content_initiated*/, nullptr);
  EXPECT_FALSE(should_intercept);

  should_intercept = delegate()->InterceptDownloadIfApplicable(
      kUrl, "", "attachment" /*content_disposition*/, mime_type, "", 10,
      false /*is_transient*/, false /*is_content_initiated*/, nullptr);
  EXPECT_FALSE(should_intercept);
}

namespace {
class TestDownloadMessageBridge : public DownloadMessageBridge {
 public:
  TestDownloadMessageBridge() = default;

  TestDownloadMessageBridge(const TestDownloadMessageBridge&) = delete;
  TestDownloadMessageBridge& operator=(const TestDownloadMessageBridge&) =
      delete;

  void ShowUnsupportedDownloadMessage(
      content::WebContents* web_contents) override {
    message_shown_count_++;
  }

  // Returns the number of times ShowUnsupportedDownloadMessage has been called.
  int GetMessageShownCount() { return message_shown_count_; }

 private:
  int message_shown_count_;
};

}  // namespace

TEST_F(ChromeDownloadManagerDelegateTest, InterceptDownloadForAutomotive) {
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should only run on automotive.";
  }

  TestDownloadMessageBridge* message_bridge = new TestDownloadMessageBridge();
  delegate()->SetDownloadMessageBridgeForTesting(
      static_cast<DownloadMessageBridge*>(message_bridge));

  const GURL kUrl("http://example.com/foo");
  std::string mime_type = "image/png";
  bool should_intercept = delegate()->InterceptDownloadIfApplicable(
      kUrl, "", "", mime_type, "", 10, false /*is_transient*/,
      false /*is_content_initiated*/, nullptr);
  EXPECT_FALSE(should_intercept);

  mime_type = "application/pdf";
  should_intercept = delegate()->InterceptDownloadIfApplicable(
      kUrl, "", "", mime_type, "", 10, false /*is_transient*/,
      false /*is_content_initiated*/, nullptr);
  EXPECT_TRUE(should_intercept);

  EXPECT_EQ(1, message_bridge->GetMessageShownCount());
}

TEST_F(ChromeDownloadManagerDelegateTest,
       InterceptDownloadIfApplicable_LocalPdfOnlyDroppedWhenTransient) {
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "Automotive blocks unsupported downloads separately.";
  }

  const bool should_open_pdf_inline = delegate()->ShouldOpenPdfInline();
  for (const GURL& url :
       {GURL("content://com.example/x.pdf"), GURL("file:///sdcard/x.pdf")}) {
    EXPECT_FALSE(delegate()->InterceptDownloadIfApplicable(
        url, "", "", "application/pdf", "", 10, /*is_transient=*/false,
        /*is_content_initiated=*/false, nullptr));
    EXPECT_EQ(
        should_open_pdf_inline,
        delegate()->InterceptDownloadIfApplicable(
            url, "", "", "application/pdf", "", 10,
            /*is_transient=*/true, /*is_content_initiated=*/false, nullptr));
  }
}
#endif

TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_HttpsTargetOk) {
  // Active content download blocking ought not occur when the chain is secure.
  const GURL kRedirectUrl("https://example.org/");
  const GURL kSecureSilentlyBlockableFile(
      "https://example.com/foo.silently_blocked_for_testing");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif
  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kSecureSilentlyBlockableFile,
                                             kSecureOrigin, kRedirectUrl);
  base::test::ScopedFeatureList feature_list;

  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);
  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
}

TEST_F(ChromeDownloadManagerDelegateTest, BlockedAsActiveContent_HttpPageOk) {
  // Active content download blocking ought not occur on HTTP pages.
  const GURL kHttpUrl("http://example.com/foo");
  const GURL kHttpsUrl("https://example.com/foo");
  const auto kInsecureOrigin = Origin::Create(GURL("http://example.org"));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);

  // Blocking shouldn't occur if the target is secure.
  {
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(kHttpsUrl, kInsecureOrigin,
                                               std::nullopt);
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());

    EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
              target_info.interrupt_reason);
  }

  // Nor should blocking occur if the target is insecure.
  {
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(kHttpUrl, kInsecureOrigin,
                                               std::nullopt);
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());

    EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
              target_info.interrupt_reason);
  }
}

TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_InferredInitiatorStillBlocked) {
  // Verify context-menu-initiated downloads are blocked when warranted.
  const GURL kInsecureSilentlyBlockableFile(
      "http://example.com/foo.silently_blocked_for_testing");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));
#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers when there's a file
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureSilentlyBlockableFile,
                                             std::nullopt, std::nullopt);
  ON_CALL(*download_item, GetTabUrl())
      .WillByDefault(ReturnRefOfCopy(kSecureOrigin.GetURL()));
  ON_CALL(*download_item, GetDownloadSource())
      .WillByDefault(Return(download::DownloadSource::CONTEXT_MENU));
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());

  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::BLOCK,
            target_info.insecure_download_status);
}

TEST_F(ChromeDownloadManagerDelegateTest, BlockedAsActiveContent_HttpChain) {
  // Tests blocking unsafe active content downloads when a step in the referrer
  // chain is HTTP, using the default mime-type matching policy.
  const GURL kRedirectUrl("http://example.org/");
  const GURL kSecureSilentlyBlockableFile(
      "https://example.com/foo.silently_blocked_for_testing");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif
  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kSecureSilentlyBlockableFile,
                                             kSecureOrigin, kRedirectUrl);
  base::test::ScopedFeatureList feature_list;

  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);
  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());

  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
            target_info.interrupt_reason);
}

TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_BenignExtensionsIgnored) {
  // Verifies benign extensions are not blocked for active content blocking.
  // As of M89, there are no 'safe' extensions, so this test only works if the
  // extension is explicitly allowlisted (and will be removed soon).
  const GURL kFooUrl("http://example.com/file.foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> foo_download_item =
      PrepareDownloadItemForInsecureBlocking(kFooUrl, kSecureOrigin,
                                             std::nullopt);

  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "true"},
       {"SilentBlockExtensionList", "foo"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
}

// Verify that downloads initiated by a non-unique hostname are blocked.
TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_NonUniqueInitiator) {
  const GURL kRedirectUrl("https://example.org/");
  const GURL kFinalUrl("https://example.org/xyz.foo");
  const auto kInitiator = Origin::Create(GURL("http://10.0.0.1"));

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kFinalUrl, kInitiator,
                                             kRedirectUrl);

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::BLOCK,
            target_info.insecure_download_status);
}

// Verify that downloads from a non-unique download url aren't treated as
// secure.
TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_NonUniqueFinalUrl) {
  const GURL kRedirectUrl("https://example.org/");
  const GURL kFinalUrl("http://10.0.0.1/xyz.foo");
  const auto kInitiator = Origin::Create(GURL("https://example.org"));

  base::test::ScopedFeatureList feature_list;

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kFinalUrl, kInitiator,
                                             kRedirectUrl);

  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK,
            target_info.insecure_download_status);
}

// Verify that downloads coming from localhost are considered secure.
TEST_F(ChromeDownloadManagerDelegateTest, BlockedAsActiveContent_Localhost) {
  const GURL kRedirectUrl("https://example.org/");
  const GURL kFinalUrl("http://127.0.0.1/xyz.foo");
  const auto kInitiator = Origin::Create(GURL("https://example.org"));

  base::test::ScopedFeatureList feature_list;

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kFinalUrl, kInitiator,
                                             kRedirectUrl);

  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SAFE,
            target_info.insecure_download_status);
}

// Verify that downloads initiated by localhost are considered secure.
TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_LocalhostInitiator) {
  const GURL kRedirectUrl("https://example.org/");
  const GURL kFinalUrl("https://example.org/xyz.foo");
  const auto kInitiator = Origin::Create(GURL("http://localhost"));

  base::test::ScopedFeatureList feature_list;

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kFinalUrl, kInitiator,
                                             kRedirectUrl);

  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SAFE,
            target_info.insecure_download_status);
}

// Verify that insecure in a blob URL are considered secure.
TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_BlobConsideredSecure) {
  // Verifies blob URLs are not blocked for active content blocking.
  const GURL kRedirectUrl("https://example.org/");
  const GURL kFinalUrl("blob:null/xyz.foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

  base::test::ScopedFeatureList feature_list;

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kFinalUrl, kSecureOrigin,
                                             kRedirectUrl);

  feature_list.InitAndEnableFeature(
      download::features::kTreatUnsafeDownloadsAsActive);

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SAFE,
            target_info.insecure_download_status);
}

TEST_F(ChromeDownloadManagerDelegateTest, BlockedAsActiveContent_SilentBlock) {
  // Verifies that any extension is silently blocked by default, but may be
  // overridden by feature parameters.
  const GURL kFooUrl("http://example.com/file.foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> foo_download_item =
      PrepareDownloadItemForInsecureBlocking(kFooUrl, kSecureOrigin,
                                             std::nullopt);

  // Test everything is blocked normally.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(), {{}},
      download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
      download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK);

  // An extension can punch through silent blocking if it's allowlisted.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"SilentBlockExtensionList", "foo"},
       {"TreatSilentBlockListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);

  // And if that happens it can still be subject to other treatment.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"SilentBlockExtensionList", "foo"},
       {"TreatSilentBlockListAsAllowlist", "true"},
       {"BlockExtensionList", "foo"},
       {"TreatBlockListAsAllowlist", "false"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::BLOCK);

  // It's also possible to punch through silent blocking by swapping
  // configuration to a blocklist, but that's not expected to be needed again.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"SilentBlockExtensionList", "bar"},
       {"TreatSilentBlockListAsAllowlist", "false"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
}

TEST_F(ChromeDownloadManagerDelegateTest, BlockedAsActiveContent_Warn) {
  // Verifies that active mixed content download warning can still be configured
  // by feature parameter.
  const GURL kFooUrl("http://example.com/file.foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> foo_download_item =
      PrepareDownloadItemForInsecureBlocking(kFooUrl, kSecureOrigin,
                                             std::nullopt);

  // By default, nothing is warned on since everything is silently blocked.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(), {{}},
      download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
      download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK);

  // This is true no matter what you do on the warn extension configuration.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"WarnExtensionList", "foo"}, {"TreatWarnListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
      download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK);
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"WarnExtensionList", "foo"}, {"TreatWarnListAsAllowlist", "false"}},
      download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
      download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK);

  // To get to a warning, you need to disable other forms of blocking.
  // By default, carving out silent blocking will leave the extension as safe.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"SilentBlockExtensionList", "foo"},
       {"TreatSilentBlockListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
  // But from there you can individually warn on specific extensions.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"SilentBlockExtensionList", "foo"},
       {"TreatSilentBlockListAsAllowlist", "true"},
       {"WarnExtensionList", "foo"},
       {"TreatWarnListAsAllowlist", "false"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::WARN);
  // Or warn on everything.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"SilentBlockExtensionList", "foo"},
       {"TreatSilentBlockListAsAllowlist", "true"},
       {"WarnExtensionList", ""},
       {"TreatWarnListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::WARN);
}

TEST_F(ChromeDownloadManagerDelegateTest, BlockedAsActiveContent_Block) {
  // Verifies that active mixed content download user-visible blocking works
  // when configured via feature parameter.
  const GURL kFooUrl("http://example.com/file.foo");
  const GURL kBarUrl("http://example.com/file.bar");
  const GURL kInsecureBlockableFile("http://example.com/foo.exe");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));
#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> blocked_download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureBlockableFile,
                                             kSecureOrigin, std::nullopt);
  std::unique_ptr<download::MockDownloadItem> foo_download_item =
      PrepareDownloadItemForInsecureBlocking(kFooUrl, kSecureOrigin,
                                             std::nullopt);
  std::unique_ptr<download::MockDownloadItem> bar_download_item =
      PrepareDownloadItemForInsecureBlocking(kBarUrl, kSecureOrigin,
                                             std::nullopt);

  // Test that toggling the allowlist parameter impacts blocking.
  VerifyMixedContentExtensionOverride(
      blocked_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "false"},
       {"TreatBlockListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::BLOCK);
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "false"},
       {"TreatBlockListAsAllowlist", "false"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);

  // Test extensions selected via parameter are indeed blocked.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "false"},
       {"BlockExtensionList", "foo,bar"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::BLOCK);
  VerifyMixedContentExtensionOverride(
      bar_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "false"},
       {"BlockExtensionList", "foo,bar"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::BLOCK);

  // Test that overriding extensions AND allowlisting work together.
  VerifyMixedContentExtensionOverride(
      foo_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "false"},
       {"BlockExtensionList", "foo"},
       {"TreatBlockListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
  VerifyMixedContentExtensionOverride(
      bar_download_item.get(),
      {{"TreatSilentBlockListAsAllowlist", "false"},
       {"BlockExtensionList", "foo"},
       {"TreatBlockListAsAllowlist", "true"}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::BLOCK);
}

TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContent_PolicyOverride) {
  // Verifies that active mixed content download blocking is overridden by the
  // "Insecure content" site setting.
  const GURL kInsecureWarnableFile("http://example.com/foo.warn_for_testing");
  const GURL kInsecureBlockableFile("http://example.com/foo.exe");
  const GURL kInsecureSilentlyBlockableFile(
      "http://example.com/foo.silently_blocked_for_testing");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> warned_download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureWarnableFile,
                                             kSecureOrigin, std::nullopt);
  std::unique_ptr<download::MockDownloadItem> blocked_download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureBlockableFile,
                                             kSecureOrigin, std::nullopt);
  std::unique_ptr<download::MockDownloadItem> silent_blocked_download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureSilentlyBlockableFile,
                                             kSecureOrigin, std::nullopt);

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(kSecureOrigin.GetURL(), GURL(),
                                      ContentSettingsType::MIXEDSCRIPT,
                                      CONTENT_SETTING_ALLOW);

  VerifyMixedContentExtensionOverride(
      warned_download_item.get(), {{}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
  VerifyMixedContentExtensionOverride(
      blocked_download_item.get(), {{}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
  VerifyMixedContentExtensionOverride(
      silent_blocked_download_item.get(), {{}},
      download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
}

TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContentManagedPrefOverride) {
  const GURL kInsecureSilentlyBlockableFile(
      "http://example.com/foo.silently_blocked_for_testing");
  const auto kAllowedOrigin = Origin::Create(GURL("https://example.org"));
  const auto kOtherOrigin = Origin::Create(GURL("https://other.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  content::PluginService::GetInstance()->Init();
#endif

  base::ListValue allowlist;
  allowlist.Append("https://example.org");
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedInsecureContentAllowedForUrls, std::move(allowlist));

  std::unique_ptr<download::MockDownloadItem> allowed_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureSilentlyBlockableFile,
                                             kAllowedOrigin, std::nullopt);
  std::unique_ptr<download::MockDownloadItem> other_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureSilentlyBlockableFile,
                                             kOtherOrigin, std::nullopt);

  VerifyMixedContentExtensionOverride(
      allowed_item.get(), {{}}, download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::SAFE);
  VerifyMixedContentExtensionOverride(
      other_item.get(), {{}}, download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
      download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK);

  profile()->GetTestingPrefService()->RemoveManagedPref(
      prefs::kManagedInsecureContentAllowedForUrls);
  VerifyMixedContentExtensionOverride(
      allowed_item.get(), {{}},
      download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
      download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK);
}

TEST_F(ChromeDownloadManagerDelegateTest,
       BlockedAsActiveContentNullInitiatorWithPolicyDoesNotCrash) {
  const GURL kInsecureFile("http://example.com/foo.exe");

#if BUILDFLAG(ENABLE_PLUGINS)
  content::PluginService::GetInstance()->Init();
#endif

  base::ListValue allowlist;
  allowlist.Append("https://example.org");
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedInsecureContentAllowedForUrls, std::move(allowlist));

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureFile, std::nullopt,
                                             std::nullopt);
  VerifyMixedContentExtensionOverride(
      download_item.get(), {{}}, download::DOWNLOAD_INTERRUPT_REASON_NONE,
      download::DownloadItem::InsecureDownloadStatus::BLOCK);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeDownloadManagerDelegateTest, DownloadBlockedForSyncedTab) {
  GURL download_url = GURL("http://test.com/abc");
  EXPECT_CALL(*web_contents_delegate(), CanDownload(_, _, _))
      .WillRepeatedly([](const GURL& url, const std::string& request_method,
                         base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(true);
      });
  delegate()->CheckDownloadAllowed(
      base::BindRepeating(&RenderViewHostTestHarness::web_contents,
                          base::Unretained(this)),
      download_url, "GET", std::nullopt, false, false, "application/pdf",
      std::nullopt, base::BindOnce([](bool allowed) { EXPECT_TRUE(allowed); }));
  base::RunLoop().RunUntilIdle();

  TabGroupSyncTabState::CreateForWebContents(web_contents());
  delegate()->CheckDownloadAllowed(
      base::BindRepeating(&RenderViewHostTestHarness::web_contents,
                          base::Unretained(this)),
      download_url, "GET", std::nullopt, false, false, "application/pdf",
      std::nullopt,
      base::BindOnce([](bool allowed) { EXPECT_FALSE(allowed); }));
  base::RunLoop().RunUntilIdle();
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeDownloadManagerDelegateTest, InsecureDownloadsBlocked) {
  const GURL kSecureUrl("https://example.net/");
  const GURL kInsecureUrl("http://example.net/");
  const GURL kNullBlobFile("blob:null/foo");
  const GURL kSecureBlobFile("blob:https://example.com/foo");
  const GURL kInsecureBlobFile("blob:http://example.com/foo");
  const GURL kTextFile("http://example.com/foo.txt");
  const GURL kImageFile("http://example.com/foo.png");
  const GURL kMovieFile("http://example.com/foo.mp4");
  const GURL kSecureFile("https://example.com/foo");
  const GURL kInsecureFile("http://example.com/foo");
  const GURL kSameOriginInsecureFile("http://example.org/foo");
  const GURL kLocalFile("http://localhost/foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));
  const auto kInsecureOrigin = Origin::Create(GURL("http://example.org"));
  const auto kBlankOrigin = Origin::Create(GURL(""));

  const struct {
    // The file's final URL.
    GURL download_url;
    // The origin that linked to or initiated the download.
    std::optional<url::Origin> initiator_origin;
    // One URL that the download may have redirected through.
    std::optional<GURL> redirect_url;

    download::DownloadInterruptReason expected_interrupt_reason;
    download::DownloadItem::InsecureDownloadStatus
        expected_insecure_download_status;
    bool expect_console_message;

    const std::string test_name;

    // Optional overrides; `frame_url` defaults to `initiator_origin` (or
    // empty URL if absent/opaque).
    std::optional<GURL> frame_url = std::nullopt;
    std::optional<GURL> tab_url = std::nullopt;
    ui::PageTransition transition_type = ui::PAGE_TRANSITION_LINK;
  } kTestCases[] = {
      // Secure files, with or without redirects, shouldn't be blocked.
      {kSecureFile, kSecureOrigin, kSecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "secure_with_secure_redirect"},
      {kSecureFile, kSecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "secure_no_redirect"},
      // Secure files initiated from insecure origins should be blocked.
      {kSecureFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "insecure_no_redirect"},
      // Same-origin redirect keeps the console message; cross-origin redirect
      // suppresses it unless the final URL is same-origin with the frame.
      {kSecureFile, kInsecureOrigin, kInsecureOrigin.GetURL(),
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "insecure_same_origin_redirect"},
      {kSecureFile, kInsecureOrigin, kSecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, false,
       "insecure_cross_origin_redirect"},
      {kSameOriginInsecureFile, kInsecureOrigin, kSecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "cross_origin_redirect_to_same_origin_download"},
      // Insecure files initiated from secure origins should be silently blocked
      // as mixed downloads.
      {kInsecureFile, kSecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
       download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK, true,
       "mixdl"},
      {kInsecureFile, kSecureOrigin, kSecureOrigin.GetURL(),
       download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
       download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK, true,
       "mixdl_same_origin_redirect"},
      // Secure files initiated from secure origins but redirected insecurely
      // should be silently blocked as mixed downloads.
      {kSecureFile, kSecureOrigin, kInsecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
       download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK, false,
       "insecure_redirect"},
      // Blobs initiated from secure origins shouldn't be blocked.
      {kNullBlobFile, kSecureOrigin, kSecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "null_secure_blob"},
      {kSecureBlobFile, kSecureOrigin, kSecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "secure_secure_blob"},
      // Neither should blobs initiated from unknown origins, out of an
      // abundance of caution.
      {kNullBlobFile, std::nullopt, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "null_unknown_blob"},
      {kSecureBlobFile, std::nullopt, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "secure_unknown_blob"},
      // Empty origins show up as opaque and should be treated like we don't
      // have an initiator.  Note this may introduce a bypass risk but insecure
      // download warnings are not a security boundary.
      {kNullBlobFile, kBlankOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "null_blank_blob"},
      {kSecureBlobFile, kBlankOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "secure_blank_blob"},
      // If we affirmatively know that a blob's initiator is insecure, however,
      // it should still be blocked.
      {kNullBlobFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "null_insecure_blob"},
      {kInsecureBlobFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "insecure_insecure_blob"},
      {kSecureBlobFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "secure_insecure_blob"},
      // Text, images, audio, etc shouldn't be blocked, even when insecure.
      {kTextFile, kInsecureOrigin, kInsecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "insecure_txt"},
      {kImageFile, kInsecureOrigin, kInsecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "insecure_png"},
      {kMovieFile, kInsecureOrigin, kInsecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "insecure_mp4"},
      // Files hosted on localhost are always secure.
      {kLocalFile, kInsecureOrigin, kInsecureUrl,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::SAFE, false,
       "local_secure"},
      // Downloads not chosen by the receiving frame (cross-origin initiator,
      // browser-initiated, history traversal, reload/restore) only log when the
      // final URL is same-origin with the frame.
      {kSecureFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, false,
       "cross_origin_initiator", kInsecureUrl},
      {kInsecureFile, std::nullopt, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, false,
       "browser_initiated_cross_origin", kInsecureOrigin.GetURL(),
       kInsecureOrigin.GetURL()},
      {kSameOriginInsecureFile, std::nullopt, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "browser_initiated_same_origin", kInsecureOrigin.GetURL()},
      {kInsecureFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, false,
       "history_traversal_cross_origin", std::nullopt, std::nullopt,
       ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                 ui::PAGE_TRANSITION_FORWARD_BACK)},
      {kInsecureFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, false,
       "reload_or_restore_cross_origin", std::nullopt, std::nullopt,
       ui::PAGE_TRANSITION_RELOAD},
      {kSameOriginInsecureFile, kInsecureOrigin, std::nullopt,
       download::DOWNLOAD_INTERRUPT_REASON_NONE,
       download::DownloadItem::InsecureDownloadStatus::BLOCK, true,
       "reload_or_restore_same_origin", std::nullopt, std::nullopt,
       ui::PAGE_TRANSITION_RELOAD},
  };

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  // Warning behavior is slightly different with HFM enabled. Enabled behavior
  // is tested in another test.
  pref_service()->SetBoolean(prefs::kHttpsOnlyModeEnabled, false);

  for (const auto& test_case : kTestCases) {
    const GURL frame_url = test_case.frame_url.value_or(
        test_case.initiator_origin && !test_case.initiator_origin->opaque()
            ? test_case.initiator_origin->GetURL()
            : GURL());
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(
            test_case.download_url, test_case.initiator_origin,
            test_case.redirect_url, frame_url, test_case.tab_url,
            test_case.transition_type);

    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());
    EXPECT_EQ(test_case.expected_interrupt_reason, target_info.interrupt_reason)
        << "Bad interrupt reason for " << test_case.test_name;
    EXPECT_EQ(test_case.expected_insecure_download_status,
              target_info.insecure_download_status)
        << "Bad insecure download status for " << test_case.test_name;
    const auto& messages =
        content::RenderFrameHostTester::For(main_rfh())->GetConsoleMessages();
    if (test_case.expect_console_message) {
      ASSERT_EQ(messages.size(), 1u)
          << "Expected console message for " << test_case.test_name;
      EXPECT_THAT(messages[0],
                  ::testing::HasSubstr(test_case.download_url.spec()))
          << "Bad console message for " << test_case.test_name;
    } else {
      EXPECT_THAT(messages, ::testing::IsEmpty())
          << "Unexpected console message for " << test_case.test_name;
    }
  }
}

// Regression test for crbug.com/497394061. PageTransition core values are
// sequential integers, not bitmasks. This test ensures that transition types
// like AUTO_SUBFRAME and FORM_SUBMIT are not incorrectly flagged as TYPED or
// RELOAD due to bitwise logic errors, which would cause a security downgrade
// for mixed-content downloads.
TEST_F(ChromeDownloadManagerDelegateTest, InsecureDownloadsBlocked_Regression) {
  const GURL kInsecureFile("http://example.com/foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

  // Regression test for bitwise logic error in PageTransition core types.
  // PAGE_TRANSITION_AUTO_SUBFRAME (3) and PAGE_TRANSITION_FORM_SUBMIT (7)
  // should not be incorrectly flagged as TYPED (1) or RELOAD (8).
  const ui::PageTransition kTransitionTypes[] = {
      ui::PAGE_TRANSITION_AUTO_SUBFRAME,
      ui::PAGE_TRANSITION_FORM_SUBMIT,
  };

  for (auto transition_type : kTransitionTypes) {
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(kInsecureFile, kSecureOrigin,
                                               std::nullopt);
    ON_CALL(*download_item, GetTransitionType())
        .WillByDefault(::testing::Return(transition_type));

    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());

    EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK,
              target_info.insecure_download_status)
        << "Failed for transition type: " << transition_type;
  }
}

// Regression test for https://crbug.com/583622450: PAGE_TRANSITION_RELOAD must
// not bypass insecure or mixed-content download blocking, while explicit user
// retries from chrome://downloads or the download bubble remain exempt.
TEST_F(ChromeDownloadManagerDelegateTest,
       InsecureDownloadsBlocked_ReloadBlockedButExplicitRetryAllowed) {
  const GURL kInsecureFile("http://example.com/foo.zip");
  const auto kInsecureOrigin = Origin::Create(GURL("http://example.org"));
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));

#if BUILDFLAG(ENABLE_PLUGINS)
  content::PluginService::GetInstance()->Init();
#endif
  pref_service()->SetBoolean(prefs::kHttpsOnlyModeEnabled, false);

  {
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(kInsecureFile, kInsecureOrigin,
                                               std::nullopt);
    ON_CALL(*download_item, GetTransitionType())
        .WillByDefault(::testing::Return(ui::PAGE_TRANSITION_RELOAD));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());
    EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
              target_info.interrupt_reason);
    EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::BLOCK,
              target_info.insecure_download_status);
  }

  {
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(kInsecureFile, kSecureOrigin,
                                               std::nullopt);
    ON_CALL(*download_item, GetTransitionType())
        .WillByDefault(::testing::Return(ui::PAGE_TRANSITION_RELOAD));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());
    EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED,
              target_info.interrupt_reason);
    EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SILENT_BLOCK,
              target_info.insecure_download_status);
  }

  for (auto retry_source : {download::DownloadSource::RETRY,
                            download::DownloadSource::RETRY_FROM_BUBBLE}) {
    std::unique_ptr<download::MockDownloadItem> download_item =
        PrepareDownloadItemForInsecureBlocking(kInsecureFile, kSecureOrigin,
                                               std::nullopt);
    ON_CALL(*download_item, GetDownloadSource())
        .WillByDefault(::testing::Return(retry_source));
    download::DownloadTargetInfo target_info =
        DetermineDownloadTarget(download_item.get());
    EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
              target_info.interrupt_reason);
    EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::SAFE,
              target_info.insecure_download_status);
  }
}

// Verify that insecure downloads not blocked normally are blocked when
// HTTPS-First mode is enabled.
TEST_F(ChromeDownloadManagerDelegateTest,
       InsecureDownloadsBlocked_ExclusionsRemovedInHFM) {
  const GURL kRedirectUrl("http://example.org/");
  const GURL kFinalUrl("http://example.org/xyz.txt");
  const auto kInitiator = Origin::Create(GURL("http://example.org"));

  pref_service()->SetBoolean(prefs::kHttpsOnlyModeEnabled, true);

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kFinalUrl, kInitiator,
                                             kRedirectUrl);

#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers if there's an
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());
  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::BLOCK,
            target_info.insecure_download_status);
}

// Test that we block context-menu-initiated downloads if initiator is insecure.
TEST_F(ChromeDownloadManagerDelegateTest,
       InsecureDownloadsBlocked_InferredInitiatorBlocked) {
  const GURL kInsecureFile("http://example.com/foo");
  const auto kSecureOrigin = Origin::Create(GURL("https://example.org"));
#if BUILDFLAG(ENABLE_PLUGINS)
  // DownloadTargetDeterminer looks for plugin handlers when there's a file
  // extension.
  content::PluginService::GetInstance()->Init();
#endif

  std::unique_ptr<download::MockDownloadItem> download_item =
      PrepareDownloadItemForInsecureBlocking(kInsecureFile, std::nullopt,
                                             std::nullopt);
  ON_CALL(*download_item, GetTabUrl())
      .WillByDefault(ReturnRefOfCopy(kSecureOrigin.GetURL()));
  ON_CALL(*download_item, GetDownloadSource())
      .WillByDefault(Return(download::DownloadSource::CONTEXT_MENU));

  download::DownloadTargetInfo target_info =
      DetermineDownloadTarget(download_item.get());

  EXPECT_EQ(download::DOWNLOAD_INTERRUPT_REASON_NONE,
            target_info.interrupt_reason);
  EXPECT_EQ(download::DownloadItem::InsecureDownloadStatus::BLOCK,
            target_info.insecure_download_status);
}

#if BUILDFLAG(IS_ANDROID)
// Verify that InsecureDownloadDialogBridge queues the dialog rather than
// immediately rejecting it when WindowAndroid is null (e.g. while a tab is
// being reparented to a new window).
TEST_F(ChromeDownloadManagerDelegateTest,
       InsecureDownloadDialogBridge_NullWindowAndroid_QueuesDialog) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetTotalBytes()).WillRepeatedly(Return(1024));

  bool callback_invoked = false;
  InsecureDownloadDialogBridge bridge;
  bridge.CreateDialog(
      download_item.get(), base::FilePath(FILE_PATH_LITERAL("foo.apk")),
      /*window_android=*/nullptr,
      base::BindOnce([](bool* invoked, bool accepted) { *invoked = true; },
                     &callback_invoked));
  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(callback_invoked);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(ChromeDownloadManagerDelegateTest, WithoutHistoryDbNextId) {
  delegate()->GetNextId(base::BindOnce(
      &ChromeDownloadManagerDelegateTest::GetNextId, base::Unretained(this)));
  delegate()->GetNextId(base::BindOnce(
      &ChromeDownloadManagerDelegateTest::GetNextId, base::Unretained(this)));
  // When download database fails to initialize, id will be set to
  // |download::DownloadItem::kInvalidId|.
  delegate()->GetDownloadIdReceiverCallback().Run(
      download::DownloadItem::kInvalidId);
  std::vector<uint32_t> expected_ids = std::vector<uint32_t>{
      download::DownloadItem::kInvalidId, download::DownloadItem::kInvalidId};
  EXPECT_EQ(expected_ids, download_ids());
}

TEST_F(ChromeDownloadManagerDelegateTest, WithHistoryDbNextId) {
  delegate()->GetNextId(base::BindOnce(
      &ChromeDownloadManagerDelegateTest::GetNextId, base::Unretained(this)));
  delegate()->GetNextId(base::BindOnce(
      &ChromeDownloadManagerDelegateTest::GetNextId, base::Unretained(this)));
  // Simulates a valid download database with no records.
  delegate()->GetDownloadIdReceiverCallback().Run(1u);
  std::vector<uint32_t> expected_ids = std::vector<uint32_t>{1u, 2u};
  EXPECT_EQ(expected_ids, download_ids());
}

TEST_F(ChromeDownloadManagerDelegateTest, SanitizeGoogleSearchLink) {
  const GURL kGoogleSearchUrl("https://www.google.com/search?q=google");
  for (auto is_safe_search_enabled : {true, false}) {
    auto* prefs = profile()->GetPrefs();
    prefs->SetBoolean(policy::policy_prefs::kForceGoogleSafeSearch,
                      is_safe_search_enabled);

    download::DownloadUrlParameters params(kGoogleSearchUrl,
                                           TRAFFIC_ANNOTATION_FOR_TESTS);

    delegate()->SanitizeDownloadParameters(&params);
    GURL expected_url = kGoogleSearchUrl;
    if (is_safe_search_enabled)
      safe_search_api::ForceGoogleSafeSearch(expected_url, &expected_url);
    EXPECT_EQ(params.url(), expected_url);
  }
}

#if !BUILDFLAG(IS_ANDROID)
namespace {
// Verify the file picker confirmation result matches |expected_result|. Run
// |completion_closure| on completion.
void VerifyFilePickerConfirmation(
    DownloadConfirmationResult expected_result,
    base::RepeatingClosure completion_closure,
    DownloadConfirmationResult result,
    const ui::SelectedFileInfo& selected_file_info) {
  ASSERT_EQ(result, expected_result);
  std::move(completion_closure).Run();
}
}  // namespace

// Test that it is fine to remove a download before its file picker is being
// shown.
TEST_F(ChromeDownloadManagerDelegateTest,
       RemovingDownloadBeforeShowingFilePicker) {
  GURL download_url("http://example.com/foo.txt");

  std::unique_ptr<download::MockDownloadItem> download1 =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download1, GetURL())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(download_url));
  EXPECT_CALL(*download1, GetTargetDisposition())
      .Times(AnyNumber())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_PROMPT));

  std::unique_ptr<download::MockDownloadItem> download2 =
      CreateActiveDownloadItem(1);
  EXPECT_CALL(*download2, GetURL())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(download_url));
  EXPECT_CALL(*download2, GetTargetDisposition())
      .Times(AnyNumber())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_PROMPT));

  EXPECT_CALL(*delegate(), RequestConfirmation_(_, _, _, _))
      .WillRepeatedly(Invoke(
          delegate(),
          &TestChromeDownloadManagerDelegate::RequestConfirmationConcrete));

  base::FilePath expected_prompt_path(GetPathInDownloadDir("foo.txt"));
  delegate()->RequestConfirmation(download1.get(), expected_prompt_path,
                                  DownloadConfirmationReason::NAME_TOO_LONG,
                                  base::DoNothing());
  base::RunLoop run_loop;
  // Verify that the second download's file picker will be canceled, because
  // it will be removed from the DownloadManager.
  delegate()->RequestConfirmation(
      download2.get(), expected_prompt_path,
      DownloadConfirmationReason::NAME_TOO_LONG,
      base::BindRepeating(&VerifyFilePickerConfirmation,
                          DownloadConfirmationResult::CANCELED,
                          run_loop.QuitClosure()));
  // Make the manager no longer return the 2nd download as if the latter is
  // removed.
  EXPECT_CALL(*download_manager(), GetDownloadByGuid(download2->GetGuid()))
      .WillRepeatedly(Return(nullptr));
  // Complete the first download, so the second download's file picker should
  // be handled. And since the second download is removed from the manager,
  // the file picker should be canceled.
  OnConfirmationCallbackComplete(base::DoNothing(),
                                 DownloadConfirmationResult::CONFIRMED,
                                 ui::SelectedFileInfo(expected_prompt_path));

  run_loop.Run();
}
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeDownloadManagerDelegateTest, ScheduleCancelForEphemeralWarning) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT));

  delegate()->ScheduleCancelForEphemeralWarning(download_item->GetGuid());

  // Cancel should not be called until threshold is reached
  EXPECT_CALL(*download_item, Cancel(false)).Times(0);
  task_environment()->FastForwardBy(base::Minutes(59));
  EXPECT_CALL(*download_item, Cancel(false)).Times(1);
  task_environment()->FastForwardBy(base::Hours(1));
}

TEST_F(ChromeDownloadManagerDelegateTest,
       ScheduleCancelForEphemeralWarning_DownloadKept) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_USER_VALIDATED));

  delegate()->ScheduleCancelForEphemeralWarning(download_item->GetGuid());

  // Cancel should not be called until threshold is reached
  EXPECT_CALL(*download_item, Cancel(false)).Times(0);
  task_environment()->FastForwardBy(base::Hours(1));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(ChromeDownloadManagerDelegateTest, CancelAllEphemeralWarnings) {
  std::vector<raw_ptr<download::DownloadItem, DanglingUntriaged>> items;
  auto safe_item = CreateActiveDownloadItem(0);
  EXPECT_CALL(*safe_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
  auto dangerous_item = CreateActiveDownloadItem(0);
  EXPECT_CALL(*dangerous_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT));
  auto canceled_item = CreateActiveDownloadItem(0);
  EXPECT_CALL(*canceled_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE));
  EXPECT_CALL(*canceled_item, GetState())
      .WillRepeatedly(Return(DownloadItem::CANCELLED));
  items.push_back(safe_item.get());
  items.push_back(dangerous_item.get());
  items.push_back(canceled_item.get());
  EXPECT_CALL(*download_manager(), GetAllDownloads(_))
      .WillRepeatedly(SetArgPointee<0>(items));

#if BUILDFLAG(IS_CHROMEOS)
  // No cancels should go through for Ash.
  EXPECT_CALL(*safe_item, Cancel(false)).Times(0);
  EXPECT_CALL(*dangerous_item, Cancel(false)).Times(0);
  EXPECT_CALL(*canceled_item, Cancel(false)).Times(0);
#else
  EXPECT_CALL(*safe_item, Cancel(false)).Times(0);
  EXPECT_CALL(*dangerous_item, Cancel(false)).Times(1);
  EXPECT_CALL(*canceled_item, Cancel(false)).Times(0);
#endif

  delegate()->CancelAllEphemeralWarnings();
}

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
namespace {

using ReportType = safe_browsing::ClientSafeBrowsingReportRequest::ReportType;

struct SafeBrowsingTestParameters {
  download::DownloadDangerType initial_danger_type;
  DownloadFileType::DangerLevel initial_danger_level;
  safe_browsing::DownloadCheckResult verdict;
  policy::DownloadRestriction download_restriction;

  download::DownloadDangerType expected_danger_type;
  bool blocked;
};

class TestDownloadProtectionService
    : public safe_browsing::DownloadProtectionService {
 public:
  TestDownloadProtectionService() : DownloadProtectionService(nullptr) {}

  void CheckClientDownload(
      DownloadItem* download_item,
      safe_browsing::CheckDownloadRepeatingCallback callback,
      base::optional_ref<const std::string> password) override {
    std::move(callback).Run(MockCheckClientDownload());
  }

  bool MaybeCheckClientDownload(
      download::DownloadItem* item,
      safe_browsing::CheckDownloadRepeatingCallback callback) override {
    std::move(callback).Run(MockCheckClientDownload());
    return true;
  }

  void UploadSavePackageForDeepScanning(
      download::DownloadItem* item,
      base::flat_map<base::FilePath, base::FilePath> save_package_files,
      safe_browsing::CheckDownloadRepeatingCallback callback,
      enterprise_connectors::AnalysisSettings analysis_settings) override {
    last_save_package_files_ = std::move(save_package_files);
    last_analysis_settings_ = std::move(analysis_settings);
    last_save_package_callback_ = callback;
    MockUploadSavePackageForDeepScanning(item);
  }

  MOCK_METHOD0(MockCheckClientDownload, safe_browsing::DownloadCheckResult());
  MOCK_METHOD1(MockUploadSavePackageForDeepScanning,
               void(download::DownloadItem*));

  safe_browsing::CheckDownloadRepeatingCallback last_save_package_callback() {
    return last_save_package_callback_;
  }
  const enterprise_connectors::AnalysisSettings& last_analysis_settings()
      const {
    return last_analysis_settings_;
  }
  const base::flat_map<base::FilePath, base::FilePath>&
  last_save_package_files() const {
    return last_save_package_files_;
  }

 private:
  safe_browsing::CheckDownloadRepeatingCallback last_save_package_callback_;
  enterprise_connectors::AnalysisSettings last_analysis_settings_;
  base::flat_map<base::FilePath, base::FilePath> last_save_package_files_;
};

class FakeSafeBrowsingService : public safe_browsing::TestSafeBrowsingService {
 public:
  FakeSafeBrowsingService() = default;
  FakeSafeBrowsingService(const FakeSafeBrowsingService&) = delete;
  FakeSafeBrowsingService& operator=(const FakeSafeBrowsingService&) = delete;

  void SendDownloadReport(
      download::DownloadItem* download,
      ReportType report_type,
      bool did_proceed,
      std::optional<bool> show_download_in_folder) override {
    actual_sent_report_type_ = report_type;
    actual_sent_did_proceed_ = did_proceed;
    return;
  }

  void PersistDownloadReportAndSendOnNextStartup(
      download::DownloadItem* download,
      ReportType report_type,
      bool did_proceed,
      std::optional<bool> show_download_in_folder) override {
    actual_persisted_report_type_ = report_type;
    actual_persisted_did_proceed_ = did_proceed;
    return;
  }

  std::optional<ReportType> GetActualSentReportType() {
    return actual_sent_report_type_;
  }

  std::optional<bool> GetActualSentDidProceedValue() {
    return actual_sent_did_proceed_;
  }

  std::optional<ReportType> GetActualPersistedReportType() {
    return actual_persisted_report_type_;
  }

  std::optional<bool> GetActualPersistedDidProceedValue() {
    return actual_persisted_did_proceed_;
  }

 protected:
  ~FakeSafeBrowsingService() override = default;

 private:
  std::optional<ReportType> actual_sent_report_type_;
  std::optional<ReportType> actual_persisted_report_type_;
  std::optional<bool> actual_sent_did_proceed_;
  std::optional<bool> actual_persisted_did_proceed_;
};

class ChromeDownloadManagerDelegateTestWithSafeBrowsing
    : public ChromeDownloadManagerDelegateTest,
      public ::testing::WithParamInterface<SafeBrowsingTestParameters> {
 public:
  ChromeDownloadManagerDelegateTestWithSafeBrowsing() = default;

  void SetUp() override;
  void TearDown() override;
  TestDownloadProtectionService* download_protection_service() {
    return test_download_protection_service_.get();
  }

  FakeSafeBrowsingService* safe_browsing_service() { return sb_service_.get(); }

 protected:
  std::unique_ptr<download::MockDownloadItem>
  SetUpDangerousDownloadItemForCanceledReport() {
    std::unique_ptr<download::MockDownloadItem> download_item =
        CreateActiveDownloadItem(0);
    ON_CALL(*download_item, GetDangerType())
        .WillByDefault(Return(download::DOWNLOAD_DANGER_TYPE_DANGEROUS_HOST));
    ON_CALL(*download_item, IsDangerous()).WillByDefault(Return(true));
    safe_browsing::DownloadProtectionService::SetDownloadProtectionData(
        download_item.get(), "token",
        safe_browsing::ClientDownloadResponse::DANGEROUS_HOST,
        safe_browsing::ClientDownloadResponse::TailoredVerdict());
    return download_item;
  }

  void RunUnknownVerdictTest(base::FilePath::StringViewType file_name,
                             download::DownloadDangerType expected) {
    download::DownloadDangerType danger_type =
        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS;
    std::unique_ptr<download::MockDownloadItem> download_item =
        CreateActiveDownloadItem(0);
    EXPECT_CALL(*delegate(), GetDownloadProtectionService());
    EXPECT_CALL(*download_protection_service(), MockCheckClientDownload())
        .WillOnce(Return(safe_browsing::DownloadCheckResult::UNKNOWN));
    EXPECT_CALL(*download_item, GetDangerType())
        .WillRepeatedly([&danger_type]() { return danger_type; });
    ON_CALL(*download_item, IsDangerous()).WillByDefault([&danger_type]() {
      return danger_type != download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS;
    });
    EXPECT_CALL(*download_item, RequireSafetyChecks())
        .WillRepeatedly(Return(true));

    ON_CALL(*download_item, GetFileNameToReportUser())
        .WillByDefault(Return(base::FilePath(file_name)));

    EXPECT_CALL(*download_item,
                OnContentCheckCompleted(
                    expected, download::DOWNLOAD_INTERRUPT_REASON_NONE))
        .WillOnce([&danger_type](download::DownloadDangerType new_danger_type,
                                 download::DownloadInterruptReason) {
          danger_type = new_danger_type;
        });

    base::RunLoop run_loop;
    ASSERT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                    run_loop.QuitClosure()));
    run_loop.Run();
  }

 private:
  std::unique_ptr<TestDownloadProtectionService>
      test_download_protection_service_;
  scoped_refptr<FakeSafeBrowsingService> sb_service_;
};

void ChromeDownloadManagerDelegateTestWithSafeBrowsing::SetUp() {
  ChromeDownloadManagerDelegateTest::SetUp();
  sb_service_ = base::MakeRefCounted<StrictMock<FakeSafeBrowsingService>>();
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(sb_service_.get());
  test_download_protection_service_ =
      std::make_unique<::testing::StrictMock<TestDownloadProtectionService>>();
  ON_CALL(*delegate(), GetDownloadProtectionService())
      .WillByDefault(Return(test_download_protection_service_.get()));
}

void ChromeDownloadManagerDelegateTestWithSafeBrowsing::TearDown() {
  test_download_protection_service_.reset();
  sb_service_ = nullptr;
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
  ChromeDownloadManagerDelegateTest::TearDown();
}

const SafeBrowsingTestParameters kSafeBrowsingTestCases[] = {
    // SAFE verdict for a safe file.
    {download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     DownloadFileType::NOT_DANGEROUS, safe_browsing::DownloadCheckResult::SAFE,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     /*blocked=*/false},

    // UNKNOWN verdict for a safe file.
    {download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     DownloadFileType::NOT_DANGEROUS,
     safe_browsing::DownloadCheckResult::UNKNOWN,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     /*blocked=*/false},

    // DANGEROUS verdict for a safe file.
    {download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     DownloadFileType::NOT_DANGEROUS,
     safe_browsing::DownloadCheckResult::DANGEROUS,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT,
     /*blocked=*/false},

    // UNCOMMON verdict for a safe file.
    {download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     DownloadFileType::NOT_DANGEROUS,
     safe_browsing::DownloadCheckResult::UNCOMMON,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_UNCOMMON_CONTENT,
     /*blocked=*/false},

    // POTENTIALLY_UNWANTED verdict for a safe file.
    {download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     DownloadFileType::NOT_DANGEROUS,
     safe_browsing::DownloadCheckResult::POTENTIALLY_UNWANTED,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_POTENTIALLY_UNWANTED,
     /*blocked=*/false},

    // SAFE verdict for a potentially dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::SAFE,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     /*blocked=*/false},

    // UNKNOWN verdict for a potentially dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::UNKNOWN,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     /*blocked=*/false},

    // UNKNOWN verdict for a potentially dangerous file blocked by policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::UNKNOWN,
     policy::DownloadRestriction::DANGEROUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE,
     /*blocked=*/true},

    // UNKNOWN verdict for a potentially dangerous file not blocked by policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::UNKNOWN,
     policy::DownloadRestriction::MALICIOUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
     /*blocked=*/false},

    // DANGEROUS verdict for a potentially dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::DANGEROUS,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT,
     /*blocked=*/false},

    // DANGEROUS verdict for a potentially dangerous file block by policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::DANGEROUS,
     policy::DownloadRestriction::MALICIOUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT,
     /*blocked=*/true},

    // DANGEROUS verdict for a potentially dangerous file block by policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::DANGEROUS,
     policy::DownloadRestriction::MALICIOUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_HOST,
     /*blocked=*/true},

    // DANGEROUS verdict for a potentially dangerous file block by policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::DANGEROUS,
     policy::DownloadRestriction::MALICIOUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_URL,
     /*blocked=*/true},

    // UNCOMMON verdict for a potentially dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::UNCOMMON,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_UNCOMMON_CONTENT,
     /*blocked=*/false},

    // POTENTIALLY_UNWANTED verdict for a potentially dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::POTENTIALLY_UNWANTED,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_POTENTIALLY_UNWANTED,
     /*blocked=*/false},

    // POTENTIALLY_UNWANTED verdict for a potentially dangerous file, blocked by
    // policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::POTENTIALLY_UNWANTED,
     policy::DownloadRestriction::POTENTIALLY_DANGEROUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_POTENTIALLY_UNWANTED,
     /*blocked=*/true},

    // POTENTIALLY_UNWANTED verdict for a potentially dangerous file, blocked by
    // policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::POTENTIALLY_UNWANTED,
     policy::DownloadRestriction::DANGEROUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_POTENTIALLY_UNWANTED,
     /*blocked=*/true},

    // POTENTIALLY_UNWANTED verdict for a potentially dangerous file, not
    // blocked by policy.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::ALLOW_ON_USER_GESTURE,
     safe_browsing::DownloadCheckResult::POTENTIALLY_UNWANTED,
     policy::DownloadRestriction::MALICIOUS_FILES,

     download::DOWNLOAD_DANGER_TYPE_POTENTIALLY_UNWANTED,
     /*blocked=*/false},

    // SAFE verdict for a dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::DANGEROUS, safe_browsing::DownloadCheckResult::SAFE,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE,
     /*blocked=*/false},

    // UNKNOWN verdict for a dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::DANGEROUS, safe_browsing::DownloadCheckResult::UNKNOWN,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE,
     /*blocked=*/false},

    // DANGEROUS verdict for a dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::DANGEROUS, safe_browsing::DownloadCheckResult::DANGEROUS,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT,
     /*blocked=*/false},

    // UNCOMMON verdict for a dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::DANGEROUS, safe_browsing::DownloadCheckResult::UNCOMMON,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_UNCOMMON_CONTENT,
     /*blocked=*/false},

    // POTENTIALLY_UNWANTED verdict for a dangerous file.
    {download::DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT,
     DownloadFileType::DANGEROUS,
     safe_browsing::DownloadCheckResult::POTENTIALLY_UNWANTED,
     policy::DownloadRestriction::NONE,

     download::DOWNLOAD_DANGER_TYPE_POTENTIALLY_UNWANTED,
     /*blocked=*/false},
};

INSTANTIATE_TEST_SUITE_P(_,
                         ChromeDownloadManagerDelegateTestWithSafeBrowsing,
                         ::testing::ValuesIn(kSafeBrowsingTestCases));

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CheckClientDownload_ForceSaveToOneDrive) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  auto sb_state =
      std::make_unique<ChromeDownloadManagerDelegate::SafeBrowsingState>();
  download_item->SetUserData(&ChromeDownloadManagerDelegate::SafeBrowsingState::
                                 kSafeBrowsingUserDataKey,
                             std::move(sb_state));

  // Expect OnContentCheckCompleted with FORCE_SAVE_TO_ONEDRIVE
  EXPECT_CALL(*download_item,
              OnContentCheckCompleted(
                  download::DOWNLOAD_DANGER_TYPE_FORCE_SAVE_TO_ONEDRIVE,
                  download::DOWNLOAD_INTERRUPT_REASON_LOCAL_DOWNLOAD_BLOCKED));

  delegate()->CheckClientDownloadDone(
      download_item->GetId(),
      safe_browsing::DownloadCheckResult::FORCE_SAVE_TO_ONEDRIVE);
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CheckClientDownload_ForceSaveToGDrive) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  auto sb_state =
      std::make_unique<ChromeDownloadManagerDelegate::SafeBrowsingState>();
  download_item->SetUserData(&ChromeDownloadManagerDelegate::SafeBrowsingState::
                                 kSafeBrowsingUserDataKey,
                             std::move(sb_state));

  // Expect OnContentCheckCompleted with FORCE_SAVE_TO_GDRIVE
  EXPECT_CALL(*download_item,
              OnContentCheckCompleted(
                  download::DOWNLOAD_DANGER_TYPE_FORCE_SAVE_TO_GDRIVE,
                  download::DOWNLOAD_INTERRUPT_REASON_LOCAL_DOWNLOAD_BLOCKED));

  delegate()->CheckClientDownloadDone(
      download_item->GetId(),
      safe_browsing::DownloadCheckResult::FORCE_SAVE_TO_GDRIVE);
}

}  // namespace

TEST_P(ChromeDownloadManagerDelegateTestWithSafeBrowsing, CheckClientDownload) {
  const SafeBrowsingTestParameters& kParameters = GetParam();

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*delegate(), GetDownloadProtectionService());
  EXPECT_CALL(*download_protection_service(), MockCheckClientDownload())
      .WillOnce(Return(kParameters.verdict));
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(kParameters.initial_danger_type));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  if (kParameters.initial_danger_level != DownloadFileType::NOT_DANGEROUS) {
    DownloadItemModel(download_item.get())
        .SetDangerLevel(kParameters.initial_danger_level);
  }

  if (kParameters.blocked) {
    EXPECT_CALL(*download_item,
                OnContentCheckCompleted(
                    // Specifying a dangerous type here would take precedence
                    // over the blocking of the file.
                    download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
                    download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED));
  } else {
    EXPECT_CALL(*download_item, OnContentCheckCompleted(
                                    kParameters.expected_danger_type,
                                    download::DOWNLOAD_INTERRUPT_REASON_NONE));
  }

  pref_service()->SetInteger(
      policy::policy_prefs::kDownloadRestrictions,
      static_cast<int>(kParameters.download_restriction));

  base::RunLoop run_loop;
  ASSERT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                  run_loop.QuitClosure()));
  run_loop.Run();
}

TEST_P(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       SkipCheckClientDownload) {
  const SafeBrowsingTestParameters& kParameters = GetParam();

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(kParameters.initial_danger_type));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(false));

  base::RunLoop run_loop;
  ASSERT_TRUE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                 run_loop.QuitClosure()));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       AndroidApkCheck_UnknownApk_IsDangerous) {
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.apk"),
                        download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.APK"),
                        download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.txt.apk"),
                        download::DOWNLOAD_DANGER_TYPE_DANGEROUS_FILE);
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       AndroidApkCheck_UnknownNonApk_IsNotDangerous) {
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.txt"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.apk.txt"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       AndroidApkCheck_RegisteredAppStore_SuppressesWarning) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  ON_CALL(*download_item, GetDangerType())
      .WillByDefault(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
  ON_CALL(*download_item, IsDangerous()).WillByDefault(Return(false));
  ON_CALL(*download_item, IsUserConfirmed()).WillByDefault(Return(false));
  ON_CALL(*download_item, GetFileNameToReportUser())
      .WillByDefault(Return(base::FilePath(FILE_PATH_LITERAL("test.apk"))));

  auto sb_state =
      std::make_unique<ChromeDownloadManagerDelegate::SafeBrowsingState>();
  sb_state->CompleteDownload();
  download_item->SetUserData(&ChromeDownloadManagerDelegate::SafeBrowsingState::
                                 kSafeBrowsingUserDataKey,
                             std::move(sb_state));

  safe_browsing::DownloadProtectionService::SetDownloadProtectionData(
      download_item.get(), /*token=*/std::string(),
      safe_browsing::ClientDownloadResponse::SAFE,
      safe_browsing::ClientDownloadResponse::TailoredVerdict(),
      /*is_registered_app_store=*/true);

  EXPECT_TRUE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                 base::DoNothing()));
}
#else
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       NonAndroidApkCheck_IsNotDangerous) {
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.apk"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.APK"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.txt.apk"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.txt"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
  RunUnknownVerdictTest(FILE_PATH_LITERAL("test.apk.txt"),
                        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CheckSavePackageAllowed_NoSettings) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, IsSavePackageDownload())
      .WillRepeatedly(Return(true));

  base::test::TestFuture<bool> future;
  delegate()->CheckSavePackageAllowed(download_item.get(), {},
                                      future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(nullptr, download_item->GetUserData(
                         enterprise_connectors::SavePackageScanningData::kKey));
  VerifyAndClearExpectations();
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CheckSavePackageAllowed_MalwareTagExempted) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, IsSavePackageDownload())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware"]
          }
        ],
        "block_until_verdict": 1
      })");

  EXPECT_CALL(*download_protection_service(),
              MockUploadSavePackageForDeepScanning(_))
      .Times(0);

  base::test::TestFuture<bool> future;
  delegate()->CheckSavePackageAllowed(download_item.get(), {},
                                      future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(nullptr, download_item->GetUserData(
                         enterprise_connectors::SavePackageScanningData::kKey));
  enterprise_connectors::test::ClearAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED);
  policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  VerifyAndClearExpectations();
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CheckSavePackageAllowed_TriggersScanAndSafeVerdict) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, IsSavePackageDownload())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, GetState())
      .WillRepeatedly(Return(download::DownloadItem::IN_PROGRESS));
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  base::flat_map<base::FilePath, base::FilePath> save_package_files;
  save_package_files[base::FilePath(FILE_PATH_LITERAL("temp.html"))] =
      base::FilePath(FILE_PATH_LITERAL("final.html"));

  EXPECT_CALL(*download_protection_service(),
              MockUploadSavePackageForDeepScanning(download_item.get()))
      .Times(1);

  base::test::TestFuture<bool> future;
  delegate()->CheckSavePackageAllowed(download_item.get(), save_package_files,
                                      future.GetCallback());

  EXPECT_NE(nullptr, download_item->GetUserData(
                         enterprise_connectors::SavePackageScanningData::kKey));
  EXPECT_EQ(1u,
            download_protection_service()->last_analysis_settings().tags.count(
                "dlp"));
  EXPECT_EQ(0u,
            download_protection_service()->last_analysis_settings().tags.count(
                "malware"));
  EXPECT_EQ(save_package_files,
            download_protection_service()->last_save_package_files());

  ON_CALL(*download_manager(), GetDownload(download_item->GetId()))
      .WillByDefault(Return(download_item.get()));

  EXPECT_CALL(
      *download_item,
      OnContentCheckCompleted(download::DOWNLOAD_DANGER_TYPE_DEEP_SCANNED_SAFE,
                              download::DOWNLOAD_INTERRUPT_REASON_NONE))
      .Times(1);

  download_protection_service()->last_save_package_callback().Run(
      safe_browsing::DownloadCheckResult::DEEP_SCANNED_SAFE);

  EXPECT_TRUE(future.Get());
  enterprise_connectors::test::ClearAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED);
  policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  VerifyAndClearExpectations();
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CheckSavePackageScanningDone_BlockedVerdict) {
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, IsSavePackageDownload())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, GetState())
      .WillRepeatedly(Return(download::DownloadItem::IN_PROGRESS));
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  EXPECT_CALL(*download_protection_service(),
              MockUploadSavePackageForDeepScanning(download_item.get()))
      .Times(1);

  base::test::TestFuture<bool> future;
  delegate()->CheckSavePackageAllowed(download_item.get(), {},
                                      future.GetCallback());

  ON_CALL(*download_manager(), GetDownload(download_item->GetId()))
      .WillByDefault(Return(download_item.get()));

  EXPECT_CALL(*download_item,
              OnContentCheckCompleted(
                  download::DOWNLOAD_DANGER_TYPE_SENSITIVE_CONTENT_BLOCK,
                  download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED))
      .Times(1);

  download_protection_service()->last_save_package_callback().Run(
      safe_browsing::DownloadCheckResult::SENSITIVE_CONTENT_BLOCK);

  EXPECT_FALSE(future.Get());
  enterprise_connectors::test::ClearAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED);
  policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  VerifyAndClearExpectations();
}

// Auto cancel is only available on platforms with download bubble.
// TODO(crbug.com/397407934): Support auto cancel reports on Android.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       AutoCanceledReport_Sent) {
  safe_browsing::SetSafeBrowsingState(
      profile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
  std::unique_ptr<download::MockDownloadItem> download_item =
      SetUpDangerousDownloadItemForCanceledReport();

  delegate()->ScheduleCancelForEphemeralWarning(download_item->GetGuid());
  EXPECT_CALL(*download_item, Cancel(false)).Times(1);
  task_environment()->FastForwardBy(base::Hours(1));

  EXPECT_EQ(safe_browsing::ClientSafeBrowsingReportRequest::
                DANGEROUS_DOWNLOAD_AUTO_DELETED,
            safe_browsing_service()->GetActualSentReportType().value());
  EXPECT_FALSE(safe_browsing_service()->GetActualSentDidProceedValue().value());
  EXPECT_FALSE(
      safe_browsing_service()->GetActualPersistedReportType().has_value());
  EXPECT_FALSE(
      safe_browsing_service()->GetActualPersistedDidProceedValue().has_value());
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       AutoCanceledReport_NotSentNotDangerous) {
  safe_browsing::SetSafeBrowsingState(
      profile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
  std::unique_ptr<download::MockDownloadItem> download_item =
      SetUpDangerousDownloadItemForCanceledReport();
  ON_CALL(*download_item, GetDangerType())
      .WillByDefault(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));

  delegate()->ScheduleCancelForEphemeralWarning(download_item->GetGuid());
  EXPECT_CALL(*download_item, Cancel(false)).Times(0);
  task_environment()->FastForwardBy(base::Hours(1));

  EXPECT_FALSE(safe_browsing_service()->GetActualSentReportType().has_value());
  EXPECT_FALSE(
      safe_browsing_service()->GetActualSentDidProceedValue().has_value());
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       CanceledReportAtShutdown_Persisted) {
  safe_browsing::SetSafeBrowsingState(
      profile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
  std::unique_ptr<download::MockDownloadItem> download_item =
      SetUpDangerousDownloadItemForCanceledReport();

  delegate()->OnDownloadCanceledAtShutdown(download_item.get());

  EXPECT_EQ(safe_browsing::ClientSafeBrowsingReportRequest::
                DANGEROUS_DOWNLOAD_PROFILE_CLOSED,
            safe_browsing_service()->GetActualPersistedReportType().value());
  EXPECT_FALSE(
      safe_browsing_service()->GetActualPersistedDidProceedValue().value());
  EXPECT_FALSE(safe_browsing_service()->GetActualSentReportType().has_value());
  EXPECT_FALSE(
      safe_browsing_service()->GetActualSentDidProceedValue().has_value());
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       TrustedSourcesPolicyNotTrusted) {
  GURL download_url("http://untrusted.com/best-download-ever.exe");
  pref_service()->SetBoolean(prefs::kSafeBrowsingForTrustedSourcesEnabled,
                             false);
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(download_url));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*delegate(), GetDownloadProtectionService());
  EXPECT_CALL(*download_protection_service(), MockCheckClientDownload())
      .WillOnce(Return(safe_browsing::DownloadCheckResult::SAFE));
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));

  base::RunLoop run_loop;
  ASSERT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                  run_loop.QuitClosure()));
  run_loop.Run();
}

#if !BUILDFLAG(IS_WIN)
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       TrustedSourcesPolicyTrusted) {
  base::CommandLine* command_line(base::CommandLine::ForCurrentProcess());
  DCHECK(command_line);
  command_line->AppendSwitchASCII(switches::kTrustedDownloadSources,
                                  "trusted.com");
  GURL download_url("http://trusted.com/best-download-ever.exe");
  pref_service()->SetBoolean(prefs::kSafeBrowsingForTrustedSourcesEnabled,
                             false);
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(download_url));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*delegate(), GetDownloadProtectionService()).Times(0);
  EXPECT_TRUE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                 base::OnceClosure()));
}

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       TrustedSourcesDontExemptEnterpriseScans) {
  base::CommandLine* command_line(base::CommandLine::ForCurrentProcess());
  DCHECK(command_line);
  command_line->AppendSwitchASCII(switches::kTrustedDownloadSources,
                                  "trusted.com");

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware"]
          }
        ],
        "block_until_verdict": 1
      })");

  GURL download_url("http://trusted.com/best-download-ever.exe");
  pref_service()->SetBoolean(prefs::kSafeBrowsingForTrustedSourcesEnabled,
                             false);
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(download_url));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*delegate(), GetDownloadProtectionService());
  EXPECT_CALL(*download_protection_service(), MockCheckClientDownload())
      .WillOnce(Return(safe_browsing::DownloadCheckResult::SAFE));
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));

  base::RunLoop run_loop;
  ASSERT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                  run_loop.QuitClosure()));
  run_loop.Run();
  policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
#endif  // !BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       ShouldObfuscateDownload) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_obfuscation::kEnterpriseFileObfuscation);

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);

  // Chrome-initiated download
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(false));
  EXPECT_FALSE(delegate()->ShouldObfuscateDownload(download_item.get()));

  // User-initiated download, no matching connector policies
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*delegate(), GetDownloadProtectionService())
      .WillRepeatedly(Return(nullptr));
  EXPECT_FALSE(delegate()->ShouldObfuscateDownload(download_item.get()));

  // User-initiated download, matching connector policies
  auto mock_protection_service =
      std::make_unique<::testing::StrictMock<TestDownloadProtectionService>>();
  EXPECT_CALL(*delegate(), GetDownloadProtectionService())
      .WillRepeatedly(Return(mock_protection_service.get()));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  EXPECT_TRUE(delegate()->ShouldObfuscateDownload(download_item.get()));

  // Chrome-initiated download, matching connector policies
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(false));
  EXPECT_FALSE(delegate()->ShouldObfuscateDownload(download_item.get()));

  // User-initiated download, matching connector policies, but report-only
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 0
      })");

  EXPECT_FALSE(delegate()->ShouldObfuscateDownload(download_item.get()));
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       GetRenameHandlerForDownload_Obfuscation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_obfuscation::kEnterpriseFileObfuscation);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath staging_path = temp_dir.GetPath().AppendASCII("staging.txt");
  base::FilePath local_path = temp_dir.GetPath().AppendASCII("local.txt");
  base::FilePath virtual_path("/media/fuse/odfs/final.txt");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, GetTargetFilePath())
      .WillRepeatedly(ReturnRef(staging_path));

  auto mock_protection_service =
      std::make_unique<::testing::StrictMock<TestDownloadProtectionService>>();
  EXPECT_CALL(*delegate(), GetDownloadProtectionService())
      .WillRepeatedly(Return(mock_protection_service.get()));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  // Local downloads (staging_path is non-virtual and original_target_path is
  // not set yet) do not get a rename handler.
  EXPECT_FALSE(delegate()->GetRenameHandlerForDownload(download_item.get()));

  // Set up original_target_path on the user data that ShouldObfuscateDownload
  // created (simulating DetermineLocalPath staging a non-local OneDrive
  // download in temp dir).
  auto* obfuscation_data =
      static_cast<enterprise_obfuscation::DownloadObfuscationData*>(
          download_item->GetUserData(
              enterprise_obfuscation::DownloadObfuscationData::kUserDataKey));
  ASSERT_TRUE(obfuscation_data);

  // When original_target_path is a local path (non-virtual), no rename handler.
  obfuscation_data->original_target_path = local_path;
  EXPECT_FALSE(delegate()->GetRenameHandlerForDownload(download_item.get()));

  // When original_target_path matches IsVirtualFilesystem, rename handler is
  // returned.
  obfuscation_data->original_target_path = virtual_path;
  EXPECT_TRUE(delegate()->GetRenameHandlerForDownload(download_item.get()));
}

// Regression test for crbug.com/503210986: a rename handler must still be
// produced after the download has been deobfuscated, which is when
// DownloadItemImpl first asks for one. Unlike
// GetRenameHandlerForDownload_Obfuscation above, this drives the real
// deobfuscation path instead of setting the flag by hand.
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       GetRenameHandlerForDownload_AfterDeobfuscation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_obfuscation::kEnterpriseFileObfuscation);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath staging_path = temp_dir.GetPath().AppendASCII("staging.txt");
  base::FilePath virtual_path("/media/fuse/odfs/final.txt");

  // Write genuinely obfuscated content so that deobfuscation succeeds and
  // `is_obfuscated` is cleared the way it is in production.
  std::vector<uint8_t> original_contents(5000, 'a');
  enterprise_obfuscation::DownloadObfuscator obfuscator;
  auto obfuscation_result =
      obfuscator.ObfuscateChunk(base::span(original_contents), true);
  ASSERT_TRUE(obfuscation_result.has_value());
  ASSERT_TRUE(base::WriteFile(staging_path, obfuscation_result.value()));

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, GetTargetFilePath())
      .WillRepeatedly(ReturnRef(staging_path));
  EXPECT_CALL(*download_item, GetFullPath())
      .WillRepeatedly(ReturnRef(staging_path));
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_USER_VALIDATED));

  auto mock_protection_service =
      std::make_unique<::testing::NiceMock<TestDownloadProtectionService>>();
  EXPECT_CALL(*delegate(), GetDownloadProtectionService())
      .WillRepeatedly(Return(mock_protection_service.get()));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  auto obfuscation_data =
      std::make_unique<enterprise_obfuscation::DownloadObfuscationData>(
          /*is_obfuscated=*/true);
  obfuscation_data->original_target_path = virtual_path;
  download_item->SetUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey,
      std::move(obfuscation_data));
  download_item->SetUserData(
      &ChromeDownloadManagerDelegate::SafeBrowsingState::
          kSafeBrowsingUserDataKey,
      std::make_unique<ChromeDownloadManagerDelegate::SafeBrowsingState>());

  // Completion defers while the file is deobfuscated in place.
  base::RunLoop run_loop;
  EXPECT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                  run_loop.QuitClosure()));
  run_loop.Run();

  auto* final_data =
      static_cast<enterprise_obfuscation::DownloadObfuscationData*>(
          download_item->GetUserData(
              enterprise_obfuscation::DownloadObfuscationData::kUserDataKey));
  ASSERT_TRUE(final_data);
  // Precondition: deobfuscation has cleared the flag.
  ASSERT_FALSE(final_data->is_obfuscated);
  ASSERT_EQ(virtual_path, final_data->original_target_path);

  // The relocation to the virtual filesystem is still pending, so a rename
  // handler is required here.
  EXPECT_TRUE(delegate()->GetRenameHandlerForDownload(download_item.get()));
}

// Regression test for crbug.com/503210986: when SkyVault
// (LocalUserFilesAllowed=false with DownloadDirectory=${google_drive} or
// ${microsoft_onedrive}) and Enterprise Content Analysis obfuscation are both
// active, a download staged in /tmp with `original_target_path` pointing to a
// virtual filesystem (/media/fuse) must receive `ObfuscationRenameHandler`
// rather than `SkyvaultRenameHandler` so that the file is relocated out of /tmp
// to its intended virtual target path.
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       GetRenameHandlerForDownload_ObfuscationTakesPrecedenceOverSkyvault) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {enterprise_obfuscation::kEnterpriseFileObfuscation,
       ash::features::kSkyVault},
      {});

  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      ash::prefs::kLocalUserFilesAllowed, false);
  base::ScopedClosureRunner reset_local_user_files(base::BindOnce([]() {
    TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
        ash::prefs::kLocalUserFilesAllowed, true);
  }));
  pref_service()->SetFilePath(
      prefs::kDownloadDefaultDirectory,
      base::FilePath(policy::local_user_files::kGoogleDrivePolicyVariableName));

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath staging_path =
      temp_dir.GetPath().AppendASCII(".com.google.Chrome.123456");
  base::FilePath virtual_path("/media/fuse/drivefs-test/root/report.xlsx");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*download_item, GetTargetFilePath())
      .WillRepeatedly(ReturnRef(staging_path));
  EXPECT_CALL(*download_item, GetFullPath())
      .WillRepeatedly(ReturnRef(staging_path));

  auto mock_protection_service =
      std::make_unique<::testing::NiceMock<TestDownloadProtectionService>>();
  EXPECT_CALL(*delegate(), GetDownloadProtectionService())
      .WillRepeatedly(Return(mock_protection_service.get()));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  auto obfuscation_data =
      std::make_unique<enterprise_obfuscation::DownloadObfuscationData>(
          /*is_obfuscated=*/false);
  obfuscation_data->original_target_path = virtual_path;
  download_item->SetUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey,
      std::move(obfuscation_data));

  // `ObfuscationRenameHandler::ShowRenameProgress()` returns false, whereas
  // `SkyvaultRenameHandler::ShowRenameProgress()` returns true.
  std::unique_ptr<download::DownloadItemRenameHandler> handler =
      delegate()->GetRenameHandlerForDownload(download_item.get());
  ASSERT_TRUE(handler);
  EXPECT_FALSE(handler->ShowRenameProgress());

  // Also verify when DownloadDirectory is ${microsoft_onedrive} and the user
  // selected a virtual path under /media/fuse/fusebox.
  base::FilePath onedrive_virtual_path(
      "/media/fuse/fusebox/fsp.onedrive/report.xlsx");
  auto onedrive_obfuscation_data =
      std::make_unique<enterprise_obfuscation::DownloadObfuscationData>(
          /*is_obfuscated=*/false);
  onedrive_obfuscation_data->original_target_path = onedrive_virtual_path;
  download_item->SetUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey,
      std::move(onedrive_obfuscation_data));
  pref_service()->SetFilePath(
      prefs::kDownloadDefaultDirectory,
      base::FilePath(policy::local_user_files::kOneDrivePolicyVariableName));
  std::unique_ptr<download::DownloadItemRenameHandler> onedrive_handler =
      delegate()->GetRenameHandlerForDownload(download_item.get());
  ASSERT_TRUE(onedrive_handler);
  EXPECT_FALSE(onedrive_handler->ShowRenameProgress());

  // If `original_target_path` is empty (so `ObfuscationRenameHandler` is not
  // needed), `GetRenameHandlerForDownload()` must fall through and still return
  // `SkyvaultRenameHandler` rather than nullptr.
  download_item->RemoveUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey);
  EXPECT_CALL(*download_item, GetTargetFilePath())
      .WillRepeatedly(ReturnRef(onedrive_virtual_path));
  std::unique_ptr<download::DownloadItemRenameHandler> fallback_handler =
      delegate()->GetRenameHandlerForDownload(download_item.get());
  ASSERT_TRUE(fallback_handler);
  EXPECT_TRUE(fallback_handler->ShowRenameProgress());
}

// Regression test for crbug.com/503210986: if a chunked download had unknown
// size when `DetermineLocalPath()` staged it in /tmp (populating
// `original_target_path`) and later exceeded `kMaxUploadSizeBytes` by
// completion time, `GetRenameHandlerForDownload()` must still return
// `ObfuscationRenameHandler` so the file is not left in /tmp.
TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       GetRenameHandlerForDownload_ChunkedDownloadExceedingMaxSize) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath staging_path =
      temp_dir.GetPath().AppendASCII(".com.google.Chrome.654321");
  base::FilePath virtual_path("/media/fuse/odfs/large_archive.zip");

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetTargetFilePath())
      .WillRepeatedly(ReturnRef(staging_path));
  // Simulate total bytes exceeding 50 MB at completion time, causing
  // `ShouldObfuscateDownload()` to return false.
  EXPECT_CALL(*download_item, GetTotalBytes())
      .WillRepeatedly(Return(100LL * 1024 * 1024));

  auto obfuscation_data =
      std::make_unique<enterprise_obfuscation::DownloadObfuscationData>(
          /*is_obfuscated=*/false);
  obfuscation_data->original_target_path = virtual_path;
  download_item->SetUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey,
      std::move(obfuscation_data));

  EXPECT_TRUE(delegate()->GetRenameHandlerForDownload(download_item.get()));
}

TEST_F(ChromeDownloadManagerDelegateTestWithSafeBrowsing,
       DetermineLocalPath_Obfuscation_NonLocalPath) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_obfuscation::kEnterpriseFileObfuscation);

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  auto mock_protection_service =
      std::make_unique<::testing::StrictMock<TestDownloadProtectionService>>();
  EXPECT_CALL(*delegate(), GetDownloadProtectionService())
      .WillRepeatedly(Return(mock_protection_service.get()));

  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      pref_service(), enterprise_connectors::FILE_DOWNLOADED,
      R"({
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["malware", "dlp"]
          }
        ],
        "block_until_verdict": 1
      })");

  base::FilePath virtual_path("/media/fuse/odfs/test.doc");
  base::RunLoop run_loop;
  base::FilePath res_local_path;
  delegate()->CallBaseDetermineLocalPath(
      download_item.get(), virtual_path,
      base::BindLambdaForTesting([&](const base::FilePath& local_path,
                                     const base::FilePath& default_name) {
        res_local_path = local_path;
        run_loop.Quit();
      }));
  run_loop.Run();

  // Local path should have been staged in a temp directory because virtual_path
  // is non-local and obfuscation is enabled.
  EXPECT_NE(virtual_path, res_local_path);

  auto* obfuscation_data =
      static_cast<enterprise_obfuscation::DownloadObfuscationData*>(
          download_item->GetUserData(
              enterprise_obfuscation::DownloadObfuscationData::kUserDataKey));
  ASSERT_TRUE(obfuscation_data);
  EXPECT_EQ(virtual_path, obfuscation_data->original_target_path);

  base::DeleteFile(res_local_path);
}
#endif  // BUILDFLAG(IS_CHROMEOS)
#endif  // SAFE_BROWSING_DOWNLOAD_PROTECTION

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
TEST_F(ChromeDownloadManagerDelegateTest, DeobfuscationBeforeCompletion) {
  base::test::ScopedFeatureList enable_feature(
      enterprise_obfuscation::kEnterpriseFileObfuscation);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Setup obfuscated file with dummy data.
  std::vector<uint8_t> original_contents(5000, 'a');
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("obfuscated");
  enterprise_obfuscation::DownloadObfuscator obfuscator;
  auto obfuscation_result =
      obfuscator.ObfuscateChunk(base::span(original_contents), true);
  ASSERT_TRUE(obfuscation_result.has_value());
  ASSERT_TRUE(base::WriteFile(file_path, obfuscation_result.value()));

  // Create a validated dangerous download item.
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_USER_VALIDATED));
  EXPECT_CALL(*download_item, GetFullPath())
      .WillRepeatedly(ReturnRef(file_path));
  EXPECT_CALL(*download_item, RequireSafetyChecks())
      .WillRepeatedly(Return(true));

  // Set up obfuscation data, as user validation should happen after it is set.
  auto obfuscation_data =
      std::make_unique<enterprise_obfuscation::DownloadObfuscationData>(true);
  download_item->SetUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey,
      std::move(obfuscation_data));
#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
  // Avoid starting a new Safe Browsing check when completion resumes after
  // deobfuscation.
  auto sb_state =
      std::make_unique<ChromeDownloadManagerDelegate::SafeBrowsingState>();
  download_item->SetUserData(&ChromeDownloadManagerDelegate::SafeBrowsingState::
                                 kSafeBrowsingUserDataKey,
                             std::move(sb_state));
#endif  // BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)

  base::RunLoop run_loop;
  EXPECT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                  run_loop.QuitClosure()));
  run_loop.Run();

  // Verify obfuscation flag was cleared.
  auto* final_data =
      static_cast<enterprise_obfuscation::DownloadObfuscationData*>(
          download_item->GetUserData(
              enterprise_obfuscation::DownloadObfuscationData::kUserDataKey));
  ASSERT_TRUE(final_data);
  EXPECT_FALSE(final_data->is_obfuscated);

  // Verify that the file was deobfuscated correctly.
  std::string deobfuscated_content;
  ASSERT_TRUE(base::ReadFileToString(file_path, &deobfuscated_content));
  EXPECT_EQ(original_contents,
            std::vector<uint8_t>(deobfuscated_content.begin(),
                                 deobfuscated_content.end()));
}

TEST_F(ChromeDownloadManagerDelegateTest,
       DeobfuscationBeforeCompletion_Failure) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Setup file with invalid dummy data so deobfuscation fails.
  std::vector<uint8_t> original_contents(5000, 'a');
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("obfuscated");
  ASSERT_TRUE(base::WriteFile(file_path, original_contents));

  // Create a validated dangerous download item.
  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download_item, GetDangerType())
      .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_USER_VALIDATED));
  EXPECT_CALL(*download_item, GetFullPath())
      .WillRepeatedly(ReturnRef(file_path));
  // Set up obfuscation data as user validation should happen after this is set.
  auto obfuscation_data =
      std::make_unique<enterprise_obfuscation::DownloadObfuscationData>(true);
  download_item->SetUserData(
      enterprise_obfuscation::DownloadObfuscationData::kUserDataKey,
      std::move(obfuscation_data));

  base::RunLoop run_loop;
  EXPECT_CALL(*download_item, Cancel(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  EXPECT_FALSE(delegate()->ShouldCompleteDownload(download_item.get(),
                                                  run_loop.QuitClosure()));
  run_loop.Run();

  // Verify obfuscation flag was cleared.
  auto* final_data =
      static_cast<enterprise_obfuscation::DownloadObfuscationData*>(
          download_item->GetUserData(
              enterprise_obfuscation::DownloadObfuscationData::kUserDataKey));
  ASSERT_TRUE(final_data);
  EXPECT_FALSE(final_data->is_obfuscated);
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)

namespace {

class TestDownloadDialogBridge : public DownloadDialogBridge {
 public:
  TestDownloadDialogBridge() = default;

  TestDownloadDialogBridge(const TestDownloadDialogBridge&) = delete;
  TestDownloadDialogBridge& operator=(const TestDownloadDialogBridge&) = delete;

  // DownloadDialogBridge implementation.
  void ShowDialog(gfx::NativeWindow native_window,
                  int64_t total_bytes,
                  ConnectionType connection_type,
                  DownloadLocationDialogType dialog_type,
                  const base::FilePath& suggested_path,
                  Profile* profile,
                  DownloadDialogBridge::DialogCallback callback) override {
    dialog_shown_count_++;
    dialog_type_ = dialog_type;
    if (callback) {
      DownloadDialogResult result;
      result.location_result = dialog_result_;
      result.file_path = dialog_file_path_;
      std::move(callback).Run(std::move(result));
    }
  }

  void SetDialogResult(DownloadLocationDialogResult location_result,
                       const base::FilePath& file_path) {
    dialog_result_ = location_result;
    dialog_file_path_ = file_path;
  }

  // Returns the number of times ShowDialog has been called.
  int GetDialogShownCount() { return dialog_shown_count_; }

  // Returns the type of the last dialog that was called to be shown.
  DownloadLocationDialogType GetDialogType() { return dialog_type_; }

  // Resets the stored information.
  void ResetStoredVariables() {
    dialog_shown_count_ = 0;
    dialog_type_ = DownloadLocationDialogType::NO_DIALOG;
    dialog_result_ = DownloadLocationDialogResult::USER_CANCELED;
    dialog_file_path_.clear();
  }

 private:
  int dialog_shown_count_ = 0;
  DownloadLocationDialogType dialog_type_ =
      DownloadLocationDialogType::NO_DIALOG;
  DownloadLocationDialogResult dialog_result_ =
      DownloadLocationDialogResult::USER_CANCELED;
  base::FilePath dialog_file_path_;
};

}  // namespace

TEST_F(ChromeDownloadManagerDelegateTest, RequestConfirmation_Android) {
  base::android::device_info::set_is_desktop_for_testing(false);
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));

  DeleteContents();
  SetContents(CreateTestWebContents());

  base::test::ScopedFeatureList scoped_list;
  scoped_list.InitWithFeatures(
      {}, {download::features::kEnableDownloadSaveAsContextMenu,
           download::features::kEnableDownloadSaveAsSystemFileDialog});
  profile()->GetTestingPrefService()->SetInteger(
      prefs::kPromptForDownloadAndroid,
      static_cast<int>(DownloadPromptStatus::SHOW_PREFERENCE));

  enum class WebContents { AVAILABLE, NONE };
  enum class ExpectPath { FULL, EMPTY };
  struct {
    DownloadConfirmationReason confirmation_reason;
    DownloadConfirmationResult expected_result;
    WebContents web_contents;
    DownloadLocationDialogType dialog_type;
    ExpectPath path;
  } kTestCases[] = {
      // SAVE_AS
      {DownloadConfirmationReason::SAVE_AS,
       DownloadConfirmationResult::CONTINUE_WITHOUT_CONFIRMATION,
       WebContents::AVAILABLE, DownloadLocationDialogType::NO_DIALOG,
       ExpectPath::FULL},
      {DownloadConfirmationReason::SAVE_AS,
       DownloadConfirmationResult::CONTINUE_WITHOUT_CONFIRMATION,
       WebContents::NONE, DownloadLocationDialogType::NO_DIALOG,
       ExpectPath::FULL},

      // !web_contents
      {DownloadConfirmationReason::PREFERENCE,
       DownloadConfirmationResult::CONTINUE_WITHOUT_CONFIRMATION,
       WebContents::NONE, DownloadLocationDialogType::NO_DIALOG,
       ExpectPath::FULL},
      {DownloadConfirmationReason::TARGET_CONFLICT,
       DownloadConfirmationResult::CANCELED, WebContents::NONE,
       DownloadLocationDialogType::NO_DIALOG, ExpectPath::EMPTY},
      {DownloadConfirmationReason::TARGET_NO_SPACE,
       DownloadConfirmationResult::CANCELED, WebContents::NONE,
       DownloadLocationDialogType::NO_DIALOG, ExpectPath::EMPTY},
      {DownloadConfirmationReason::TARGET_PATH_NOT_WRITEABLE,
       DownloadConfirmationResult::CANCELED, WebContents::NONE,
       DownloadLocationDialogType::NO_DIALOG, ExpectPath::EMPTY},
      {DownloadConfirmationReason::NAME_TOO_LONG,
       DownloadConfirmationResult::CANCELED, WebContents::NONE,
       DownloadLocationDialogType::NO_DIALOG, ExpectPath::EMPTY},

      // UNEXPECTED
      {DownloadConfirmationReason::UNEXPECTED,
       DownloadConfirmationResult::CANCELED, WebContents::AVAILABLE,
       DownloadLocationDialogType::NO_DIALOG, ExpectPath::EMPTY},
      {DownloadConfirmationReason::UNEXPECTED,
       DownloadConfirmationResult::CANCELED, WebContents::NONE,
       DownloadLocationDialogType::NO_DIALOG, ExpectPath::EMPTY},

      // TARGET_CONFLICT
      {DownloadConfirmationReason::TARGET_CONFLICT,
       DownloadConfirmationResult::CANCELED, WebContents::AVAILABLE,
       DownloadLocationDialogType::NAME_CONFLICT, ExpectPath::EMPTY},

      // Other error dialogs
      {DownloadConfirmationReason::TARGET_NO_SPACE,
       DownloadConfirmationResult::CANCELED, WebContents::AVAILABLE,
       DownloadLocationDialogType::LOCATION_FULL, ExpectPath::EMPTY},
      {DownloadConfirmationReason::TARGET_PATH_NOT_WRITEABLE,
       DownloadConfirmationResult::CANCELED, WebContents::AVAILABLE,
       DownloadLocationDialogType::LOCATION_NOT_FOUND, ExpectPath::EMPTY},
      {DownloadConfirmationReason::NAME_TOO_LONG,
       DownloadConfirmationResult::CANCELED, WebContents::AVAILABLE,
       DownloadLocationDialogType::NAME_TOO_LONG, ExpectPath::EMPTY},
  };

  EXPECT_CALL(*delegate(), RequestConfirmation_(_, _, _, _))
      .WillRepeatedly(Invoke(
          delegate(),
          &TestChromeDownloadManagerDelegate::RequestConfirmationConcrete));
  base::FilePath fake_path = GetPathInDownloadDir(FILE_PATH_LITERAL("foo.txt"));
  GURL url("http://example.com");
  TestDownloadDialogBridge* dialog_bridge = new TestDownloadDialogBridge();
  delegate()->SetDownloadDialogBridgeForTesting(
      static_cast<DownloadDialogBridge*>(dialog_bridge));

  for (const auto& test_case : kTestCases) {
    std::unique_ptr<download::MockDownloadItem> download_item =
        CreateActiveDownloadItem(1);
    content::DownloadItemUtils::AttachInfoForTesting(
        download_item.get(), profile(),
        test_case.web_contents == WebContents::AVAILABLE ? web_contents()
                                                         : nullptr);
    EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(url));
    dialog_bridge->ResetStoredVariables();

    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    test_case.confirmation_reason,
                                    future.GetCallback());
    EXPECT_EQ(test_case.expected_result, future.Get<0>());
    EXPECT_EQ(test_case.path == ExpectPath::FULL
                  ? ui::SelectedFileInfo(fake_path)
                  : ui::SelectedFileInfo(),
              future.Get<1>());

    EXPECT_EQ(
        test_case.dialog_type != DownloadLocationDialogType::NO_DIALOG ? 1 : 0,
        dialog_bridge->GetDialogShownCount());
    EXPECT_EQ(test_case.dialog_type, dialog_bridge->GetDialogType());

    EXPECT_CALL(*download_item, GetState())
        .WillRepeatedly(Return(DownloadItem::COMPLETE));
    download_item->NotifyObserversDownloadUpdated();
  }
}

TEST_F(ChromeDownloadManagerDelegateTest, RequestConfirmation_AndroidDesktop) {
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));

  DeleteContents();
  SetContents(CreateTestWebContents());

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(1);
  content::DownloadItemUtils::AttachInfoForTesting(download_item.get(),
                                                   profile(), web_contents());
  GURL url("http://example.com");
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(url));

  std::string unique_file_name =
      "foo_" + base::Uuid::GenerateRandomV4().AsLowercaseString() + ".txt";
  base::FilePath fake_path = GetPathInDownloadDir(unique_file_name.c_str());
  EXPECT_CALL(*delegate(), RequestConfirmation_(_, _, _, _))
      .WillRepeatedly(Invoke(
          delegate(),
          &TestChromeDownloadManagerDelegate::RequestConfirmationConcrete));

  {
    base::test::ScopedFeatureList scoped_list;
    scoped_list.InitWithFeatures(
        {download::features::kEnableDownloadSaveAsContextMenu,
         download::features::kEnableDownloadSaveAsSystemFileDialog},
        {});

    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::SAVE_AS,
                                    future.GetCallback());
    EXPECT_TRUE(delegate()->show_file_picker_called());
    EXPECT_EQ(DownloadConfirmationResult::CONFIRMED, future.Get<0>());
    base::FilePath expected_path =
        base::FilePath(
            "content://com.android.externalstorage.documents/"
            "document/primary%3ADownload")
            .Append(fake_path.BaseName());
    EXPECT_EQ(ui::SelectedFileInfo(expected_path), future.Get<1>());

    OnConfirmationCallbackComplete(base::DoNothing(),
                                   DownloadConfirmationResult::CONFIRMED,
                                   ui::SelectedFileInfo(expected_path));
    delegate()->reset_show_file_picker_called();
    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        pref_future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::PREFERENCE,
                                    pref_future.GetCallback());
    EXPECT_TRUE(delegate()->show_file_picker_called());
    EXPECT_EQ(DownloadConfirmationResult::CONFIRMED, pref_future.Get<0>());
    EXPECT_EQ(ui::SelectedFileInfo(expected_path), pref_future.Get<1>());

    OnConfirmationCallbackComplete(base::DoNothing(),
                                   DownloadConfirmationResult::CONFIRMED,
                                   ui::SelectedFileInfo(expected_path));
    delegate()->reset_show_file_picker_called();
    profile()->GetTestingPrefService()->SetBoolean(prefs::kPromptForDownload,
                                                   true);
    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        conflict_future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::TARGET_CONFLICT,
                                    conflict_future.GetCallback());
    EXPECT_EQ(DownloadConfirmationResult::CONFIRMED, conflict_future.Get<0>());
    EXPECT_TRUE(delegate()->show_file_picker_called());
    EXPECT_EQ(ui::SelectedFileInfo(expected_path), conflict_future.Get<1>());

    OnConfirmationCallbackComplete(base::DoNothing(),
                                   DownloadConfirmationResult::CONFIRMED,
                                   ui::SelectedFileInfo(expected_path));
    profile()->GetTestingPrefService()->SetBoolean(prefs::kPromptForDownload,
                                                   false);
  }

  {
    base::test::ScopedFeatureList scoped_list;
    scoped_list.InitWithFeatures(
        {download::features::kEnableDownloadSaveAsContextMenu},
        {download::features::kEnableDownloadSaveAsSystemFileDialog});
    delegate()->reset_show_file_picker_called();
    profile()->GetTestingPrefService()->SetInteger(
        prefs::kPromptForDownloadAndroid,
        static_cast<int>(DownloadPromptStatus::SHOW_PREFERENCE));

    TestDownloadDialogBridge* dialog_bridge = new TestDownloadDialogBridge();
    delegate()->SetDownloadDialogBridgeForTesting(
        static_cast<DownloadDialogBridge*>(dialog_bridge));

    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::SAVE_AS,
                                    future.GetCallback());
    EXPECT_FALSE(delegate()->show_file_picker_called());
    EXPECT_EQ(1, dialog_bridge->GetDialogShownCount());
    EXPECT_EQ(DownloadLocationDialogType::FORCE_PROMPT,
              dialog_bridge->GetDialogType());
    EXPECT_EQ(DownloadConfirmationResult::CANCELED, future.Get<0>());

    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        pref_future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::PREFERENCE,
                                    pref_future.GetCallback());
    EXPECT_FALSE(delegate()->show_file_picker_called());
    EXPECT_EQ(2, dialog_bridge->GetDialogShownCount());
    EXPECT_EQ(DownloadLocationDialogType::DEFAULT,
              dialog_bridge->GetDialogType());
    EXPECT_EQ(DownloadConfirmationResult::CANCELED, pref_future.Get<0>());

    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        conflict_future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::TARGET_CONFLICT,
                                    conflict_future.GetCallback());
    EXPECT_EQ(DownloadConfirmationResult::CANCELED, conflict_future.Get<0>());
    EXPECT_FALSE(delegate()->show_file_picker_called());
    EXPECT_EQ(3, dialog_bridge->GetDialogShownCount());
    EXPECT_EQ(DownloadLocationDialogType::NAME_CONFLICT,
              dialog_bridge->GetDialogType());

    EXPECT_CALL(*download_item, GetState())
        .WillRepeatedly(Return(DownloadItem::COMPLETE));
    download_item->NotifyObserversDownloadUpdated();
  }
}

TEST_F(ChromeDownloadManagerDelegateTest,
       RemovingDownloadBeforeShowingFilePicker_AndroidDesktop) {
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::test::ScopedFeatureList scoped_list;
  scoped_list.InitWithFeatures(
      {download::features::kEnableDownloadSaveAsContextMenu,
       download::features::kEnableDownloadSaveAsSystemFileDialog},
      {});

  GURL download_url("http://example.com/foo.txt");

  std::unique_ptr<download::MockDownloadItem> download1 =
      CreateActiveDownloadItem(0);
  EXPECT_CALL(*download1, GetURL())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(download_url));

  std::unique_ptr<download::MockDownloadItem> download2 =
      CreateActiveDownloadItem(1);
  EXPECT_CALL(*download2, GetURL())
      .Times(AnyNumber())
      .WillRepeatedly(ReturnRef(download_url));

  EXPECT_CALL(*delegate(), RequestConfirmation_(_, _, _, _))
      .WillRepeatedly(Invoke(
          delegate(),
          &TestChromeDownloadManagerDelegate::RequestConfirmationConcrete));

  base::FilePath expected_prompt_path(
      GetPathInDownloadDir(FILE_PATH_LITERAL("foo.txt")));
  delegate()->RequestConfirmation(download1.get(), expected_prompt_path,
                                  DownloadConfirmationReason::PREFERENCE,
                                  base::DoNothing());
  EXPECT_TRUE(delegate()->show_file_picker_called());

  delegate()->reset_show_file_picker_called();
  base::test::TestFuture<DownloadConfirmationResult,
                         const ui::SelectedFileInfo&>
      future2;
  delegate()->RequestConfirmation(download2.get(), expected_prompt_path,
                                  DownloadConfirmationReason::PREFERENCE,
                                  future2.GetCallback());
  EXPECT_FALSE(delegate()->show_file_picker_called());

  EXPECT_CALL(*download_manager(), GetDownloadByGuid(download2->GetGuid()))
      .WillRepeatedly(Return(nullptr));

  OnConfirmationCallbackComplete(base::DoNothing(),
                                 DownloadConfirmationResult::CONFIRMED,
                                 ui::SelectedFileInfo(expected_prompt_path));

  EXPECT_EQ(DownloadConfirmationResult::CANCELED, future2.Get<0>());
  EXPECT_FALSE(delegate()->show_file_picker_called());
}

TEST_F(ChromeDownloadManagerDelegateTest, ChooseSavePath_AndroidDesktop) {
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));

  DeleteContents();
  SetContents(CreateTestWebContents());

  base::FilePath suggested_path =
      GetPathInDownloadDir(FILE_PATH_LITERAL("test_page.html"));

  {
    base::test::ScopedFeatureList scoped_list;
    scoped_list.InitWithFeatures(
        {download::features::kEnableDownloadSaveAsContextMenu,
         download::features::kEnableDownloadSaveAsSystemFileDialog},
        {});

    ui::FakeSelectFileDialog::ScopedFactory factory;
    factory.SetOpenCallback(base::DoNothing());

    base::test::TestFuture<content::SavePackagePathPickedParams,
                           content::SavePackageDownloadCreatedCallback>
        future;
    delegate()->ChooseSavePath(
        web_contents(), suggested_path, FILE_PATH_LITERAL("html"),
        /*can_save_as_complete=*/true, future.GetCallback());
    ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
    ASSERT_NE(nullptr, dialog);
    dialog->CallFileSelectionCanceled();
  }

  {
    base::test::ScopedFeatureList scoped_list;
    scoped_list.InitWithFeatures(
        {download::features::kEnableDownloadSaveAsContextMenu},
        {download::features::kEnableDownloadSaveAsSystemFileDialog});

    TestDownloadDialogBridge* dialog_bridge = new TestDownloadDialogBridge();
    delegate()->SetDownloadDialogBridgeForTesting(
        static_cast<DownloadDialogBridge*>(dialog_bridge));

    base::test::TestFuture<content::SavePackagePathPickedParams,
                           content::SavePackageDownloadCreatedCallback>
        future;
    delegate()->ChooseSavePath(
        web_contents(), suggested_path, FILE_PATH_LITERAL("html"),
        /*can_save_as_complete=*/true, future.GetCallback());

    EXPECT_EQ(1, dialog_bridge->GetDialogShownCount());
    EXPECT_EQ(DownloadLocationDialogType::FORCE_PROMPT,
              dialog_bridge->GetDialogType());
  }
}

TEST_F(ChromeDownloadManagerDelegateTest,
       ChooseSavePath_IncognitoWebContentsDestroyedBeforeConfirmation) {
  class TestIncognitoDownloadManagerDelegate
      : public TestChromeDownloadManagerDelegate {
   public:
    explicit TestIncognitoDownloadManagerDelegate(Profile* profile)
        : TestChromeDownloadManagerDelegate(profile) {}
    ~TestIncognitoDownloadManagerDelegate() override { Shutdown(); }

    void RequestIncognitoWarningConfirmation(
        content::WebContents* web_contents,
        IncognitoWarningConfirmationCallback callback) override {
      incognito_confirmation_callback_ = std::move(callback);
    }

    IncognitoWarningConfirmationCallback TakeIncognitoConfirmationCallback() {
      return std::move(incognito_confirmation_callback_);
    }

   private:
    IncognitoWarningConfirmationCallback incognito_confirmation_callback_;
  };

  base::test::ScopedFeatureList scoped_list;
  scoped_list.InitAndDisableFeature(
      download::features::kEnableDownloadSaveAsSystemFileDialog);

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  TestIncognitoDownloadManagerDelegate otr_delegate(otr_profile);
  otr_delegate.SetDownloadManager(download_manager());

  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  base::FilePath suggested_path =
      GetPathInDownloadDir(FILE_PATH_LITERAL("test_page.html"));

  base::test::TestFuture<content::SavePackagePathPickedParams,
                         content::SavePackageDownloadCreatedCallback>
      future;
  otr_delegate.ChooseSavePath(
      otr_web_contents.get(), suggested_path, FILE_PATH_LITERAL("html"),
      /*can_save_as_complete=*/true, future.GetCallback());

  ChromeDownloadManagerDelegate::IncognitoWarningConfirmationCallback
      confirm_callback = otr_delegate.TakeIncognitoConfirmationCallback();
  ASSERT_TRUE(confirm_callback);

  // Destroy the `WebContents` before the user confirms the incognito prompt.
  otr_web_contents.reset();

  // Running the callback after `WebContents` destruction should safely no-op.
  std::move(confirm_callback).Run(/*accepted=*/true);

  EXPECT_FALSE(future.IsReady());
}

TEST_F(ChromeDownloadManagerDelegateTest,
       ShouldAutomaticallyOpenFileRejectsMismatchedNonGenericMimeType) {
  base::ListValue extensions;
  extensions.Append("txt");
  extensions.Append("xml");
  extensions.Append("ica");
  extensions.Append("vcf");
  extensions.Append("sh");
  pref_service()->SetList(prefs::kDownloadExtensionsToOpenByPolicy,
                          std::move(extensions));

  const GURL url("https://example.com/download");
  const base::FilePath txt_path(FILE_PATH_LITERAL("notes.txt"));
  const base::FilePath xml_path(FILE_PATH_LITERAL("data.xml"));
  const base::FilePath ica_path(FILE_PATH_LITERAL("session.ica"));
  const base::FilePath vcf_path(FILE_PATH_LITERAL("contact.vcf"));
  const base::FilePath sh_path(FILE_PATH_LITERAL("script.sh"));

  auto check_both = [&](const base::FilePath& path, const std::string& mime,
                        bool expected) {
    EXPECT_EQ(expected,
              delegate()->ShouldAutomaticallyOpenFile(url, path, mime))
        << path.value() << " / " << mime;
    EXPECT_EQ(expected,
              delegate()->ShouldAutomaticallyOpenFileByPolicy(url, path, mime))
        << path.value() << " / " << mime;
  };

  for (const char* spoofed_or_malformed : {
           "text/html",
           "image/svg+xml",
           "application/x-wifi-config",
           "application/x-x509-user-cert",
           "application/vnd.android.package-archive",
           "application/x-custom",
           "vnd.android.cursor.item/vnd.example",
           "vnd.android.cursor.dir/vnd.example",
           "binary/unknown",
           "text/*",
           "TEXT/HTML; charset=utf-8",
           "; foo",
           "not-a-mime",
       }) {
    check_both(txt_path, spoofed_or_malformed, false);
  }

  for (const char* spoofed_ica : {
           "application/vnd.android.package-archive",
           "text/html",
           "application/x-wifi-config",
           "application/x-x509-user-cert",
           "image/x-adobe-dng",
           "application/x-pem-file",
           "text/vcard",
           "application/java-archive",
           "application/x-sh",
           "vnd.android.cursor.item/vnd.example",
           "vnd.android.cursor.dir/vnd.example",
       }) {
    check_both(ica_path, spoofed_ica, false);
  }

  for (const char* benign_txt : {
           "text/plain",
           "text/plain; charset=utf-8",
           "text/plain ; charset=utf-8",
           "application/octet-stream",
           "binary/octet-stream",
           "BINARY/OCTET-STREAM ; charset=utf-8",
           "binary/data",
           "octet/stream",
           "",
       }) {
    check_both(txt_path, benign_txt, true);
  }

  check_both(base::FilePath(FILE_PATH_LITERAL("notes.")), "text/plain", false);

  check_both(xml_path, "application/xml", true);
  check_both(xml_path, "text/xml", true);
  check_both(vcf_path, "text/vcard", true);
  check_both(sh_path, "application/x-sh", true);

  for (const char* benign_ica : {
           "application/x-ica",
           "application/octet-stream",
           "",
       }) {
    check_both(ica_path, benign_ica, true);
  }
}

TEST_F(ChromeDownloadManagerDelegateTest,
       IsMimeTypeConsistentWithExtensionRejectsMissingAndTrailingDot) {
  for (const base::FilePath& invalid_path : {
           base::FilePath(FILE_PATH_LITERAL("notes")),
           base::FilePath(FILE_PATH_LITERAL("notes.")),
       }) {
    for (const char* mime : {
             "",
             "text/plain",
             "application/octet-stream",
             "application/octet-stream; charset=utf-8",
             "application/x-unknown-custom",
         }) {
      EXPECT_FALSE(
          DownloadUtils::IsMimeTypeConsistentWithExtension(invalid_path, mime))
          << invalid_path.value() << " / " << mime;
    }
  }

  const base::FilePath txt_path(FILE_PATH_LITERAL("notes.txt"));
  EXPECT_TRUE(DownloadUtils::IsMimeTypeConsistentWithExtension(txt_path, ""));
  EXPECT_TRUE(
      DownloadUtils::IsMimeTypeConsistentWithExtension(txt_path, "text/plain"));
  EXPECT_TRUE(DownloadUtils::IsMimeTypeConsistentWithExtension(
      txt_path, "application/octet-stream"));
  EXPECT_FALSE(
      DownloadUtils::IsMimeTypeConsistentWithExtension(txt_path, "text/html"));
}

TEST(DownloadDialogUtilsTest, CreateNewFileDone) {
  const base::FilePath kContentUri(
      FILE_PATH_LITERAL("content://org.chromium.test.provider/files/safe.txt"));
  ASSERT_EQ(FILE_PATH_LITERAL("safe.txt"),
            ui::SelectedFileInfo(kContentUri).display_name);

  {
    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    DownloadDialogUtils::CreateNewFileDone(
        future.GetCallback(), PathValidationResult::SUCCESS, kContentUri);
    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(DownloadConfirmationResult::CONFIRMED, future.Get<0>());
    EXPECT_EQ(kContentUri, future.Get<1>().path());
    EXPECT_TRUE(future.Get<1>().display_name.empty());
  }

  {
    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    DownloadDialogUtils::CreateNewFileDone(
        future.GetCallback(), PathValidationResult::SUCCESS_RESOLVED_CONFLICT,
        kContentUri);
    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(DownloadConfirmationResult::CONFIRMED, future.Get<0>());
    EXPECT_EQ(kContentUri, future.Get<1>().path());
    EXPECT_TRUE(future.Get<1>().display_name.empty());
  }

  {
    const base::FilePath kRegularPath(FILE_PATH_LITERAL("/tmp/safe.txt"));
    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    DownloadDialogUtils::CreateNewFileDone(
        future.GetCallback(), PathValidationResult::SUCCESS, kRegularPath);
    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(DownloadConfirmationResult::CONFIRMED, future.Get<0>());
    EXPECT_EQ(kRegularPath, future.Get<1>().path());
    EXPECT_EQ(FILE_PATH_LITERAL("safe.txt"), future.Get<1>().display_name);
  }

  {
    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    DownloadDialogUtils::CreateNewFileDone(
        future.GetCallback(), PathValidationResult::CONFLICT, kContentUri);
    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(DownloadConfirmationResult::FAILED, future.Get<0>());
    EXPECT_EQ(ui::SelectedFileInfo(), future.Get<1>());
  }
}

TEST_F(ChromeDownloadManagerDelegateTest,
       RequestConfirmation_AndroidContentUriClearsDisplayName) {
  DeleteContents();
  SetContents(CreateTestWebContents());

  const base::FilePath kContentUri(
      FILE_PATH_LITERAL("content://org.chromium.test.provider/files/safe.txt"));
  ASSERT_EQ(FILE_PATH_LITERAL("safe.txt"),
            ui::SelectedFileInfo(kContentUri).display_name);
  const base::FilePath regular_path =
      GetPathInDownloadDir(FILE_PATH_LITERAL("safe.txt"));

  struct TestCase {
    DownloadLocationDialogResult dialog_result;
    base::FilePath dialog_file_path;
    DownloadConfirmationResult expected_confirmation_result;
    base::FilePath expected_path;
    base::FilePath::StringType expected_display_name;
  };
  const TestCase test_cases[] = {
      {DownloadLocationDialogResult::USER_CONFIRMED, kContentUri,
       DownloadConfirmationResult::CONFIRMED_WITH_DIALOG, kContentUri,
       FILE_PATH_LITERAL("")},
      {DownloadLocationDialogResult::CONFIRMED_WITHOUT_USER_INPUT, kContentUri,
       DownloadConfirmationResult::CONTINUE_WITHOUT_CONFIRMATION, kContentUri,
       FILE_PATH_LITERAL("")},
      {DownloadLocationDialogResult::DUPLICATE_DIALOG, kContentUri,
       DownloadConfirmationResult::CONTINUE_WITHOUT_CONFIRMATION, kContentUri,
       FILE_PATH_LITERAL("")},
      {DownloadLocationDialogResult::USER_CANCELED, kContentUri,
       DownloadConfirmationResult::CANCELED, base::FilePath(),
       FILE_PATH_LITERAL("")},
      {DownloadLocationDialogResult::USER_CONFIRMED, regular_path,
       DownloadConfirmationResult::CONFIRMED_WITH_DIALOG, regular_path,
       FILE_PATH_LITERAL("safe.txt")},
      {DownloadLocationDialogResult::CONFIRMED_WITHOUT_USER_INPUT, regular_path,
       DownloadConfirmationResult::CONTINUE_WITHOUT_CONFIRMATION, regular_path,
       FILE_PATH_LITERAL("safe.txt")},
  };

  EXPECT_CALL(*delegate(), RequestConfirmation_(_, _, _, _))
      .WillRepeatedly(Invoke(
          delegate(),
          &TestChromeDownloadManagerDelegate::RequestConfirmationConcrete));
  base::FilePath fake_path = GetPathInDownloadDir(FILE_PATH_LITERAL("foo.txt"));
  GURL url("http://example.com");
  TestDownloadDialogBridge* dialog_bridge = new TestDownloadDialogBridge();
  delegate()->SetDownloadDialogBridgeForTesting(dialog_bridge);

  int next_id = 1;
  size_t case_index = 0;
  for (const TestCase& test_case : test_cases) {
    SCOPED_TRACE(testing::Message() << "Dialog result case " << case_index++);
    std::unique_ptr<download::MockDownloadItem> download_item =
        CreateActiveDownloadItem(next_id++);
    EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(url));

    dialog_bridge->ResetStoredVariables();
    dialog_bridge->SetDialogResult(test_case.dialog_result,
                                   test_case.dialog_file_path);

    base::test::TestFuture<DownloadConfirmationResult,
                           const ui::SelectedFileInfo&>
        future;
    delegate()->RequestConfirmation(download_item.get(), fake_path,
                                    DownloadConfirmationReason::TARGET_NO_SPACE,
                                    future.GetCallback());
    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(test_case.expected_confirmation_result, future.Get<0>());
    const ui::SelectedFileInfo& file_info = future.Get<1>();
    if (test_case.expected_confirmation_result ==
        DownloadConfirmationResult::CANCELED) {
      EXPECT_EQ(ui::SelectedFileInfo(), file_info);
    } else {
      EXPECT_EQ(test_case.expected_path, file_info.path());
      EXPECT_EQ(test_case.expected_display_name, file_info.display_name);
    }

    EXPECT_EQ(1, dialog_bridge->GetDialogShownCount());
    EXPECT_EQ(DownloadLocationDialogType::LOCATION_FULL,
              dialog_bridge->GetDialogType());

    EXPECT_CALL(*download_item, GetState())
        .WillRepeatedly(Return(DownloadItem::COMPLETE));
    download_item->NotifyObserversDownloadUpdated();
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(ChromeDownloadManagerDelegateTest,
       DownloadFilePicker_DropsFullscreenForSecurity) {
  ui::FakeSelectFileDialog::ScopedFactory factory;
  factory.SetOpenCallback(base::DoNothing());

  std::unique_ptr<download::MockDownloadItem> download_item =
      CreateActiveDownloadItem(1);
  GURL url("https://example.com/file.pdf");
  EXPECT_CALL(*download_item, GetURL()).WillRepeatedly(ReturnRef(url));

  content::FullscreenState fullscreen_state;
  fullscreen_state.target_mode = content::FullscreenMode::kContent;
  ON_CALL(*web_contents_delegate(), GetFullscreenState(web_contents()))
      .WillByDefault(Return(fullscreen_state));
  EXPECT_CALL(*web_contents_delegate(),
              ExitFullscreenModeForTab(web_contents()))
      .Times(1);

  base::FilePath suggested_path = GetPathInDownloadDir("file.pdf");
  base::test::TestFuture<DownloadConfirmationResult,
                         const ui::SelectedFileInfo&>
      future;
  DownloadFilePicker::ShowFilePicker(download_item.get(), suggested_path,
                                     future.GetCallback());
  ASSERT_NE(nullptr, factory.GetLastDialog());
  factory.GetLastDialog()->CallFileSelectionCanceled();
  EXPECT_EQ(DownloadConfirmationResult::CANCELED, future.Get<0>());

  // If exiting fullscreen destroys WebContents, the picker cancels cleanly.
  future.Clear();
  EXPECT_CALL(*web_contents_delegate(),
              ExitFullscreenModeForTab(web_contents()))
      .WillOnce([this](content::WebContents*) { DeleteContents(); });
  DownloadFilePicker::ShowFilePicker(download_item.get(), suggested_path,
                                     future.GetCallback());
  EXPECT_EQ(DownloadConfirmationResult::CANCELED, future.Get<0>());
}
