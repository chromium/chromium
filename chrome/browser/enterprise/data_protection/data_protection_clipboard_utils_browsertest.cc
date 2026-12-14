// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_controller.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/copy_warning_delegate_tracker.h"
#include "chrome/browser/enterprise/connectors/test/active_user_test_mixin.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_clipboard_request_handler.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog_test_helper.h"
#include "chrome/browser/enterprise/data_protection/clipboard_toast_tracker.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_test_utils.h"
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/data_controls/core/browser/features.h"
#include "components/enterprise/data_controls/core/browser/rule.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_core.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/realtime_reporting_job_configuration.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#include "components/policy/core/common/policy_types.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/permissions_test_utils.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/widget/widget_delegate.h"

namespace enterprise_data_protection {

namespace {

constexpr char kWorkspaceUrlForUser0[] = "https://docs.google.com/u/0/";
constexpr char kWorkspaceUrlForUser1[] =
    "https://mail.google.com/foo/bar?authuser=1";
constexpr char kNonWorkspaceUrl[] = "https://not.workspace.com/";
constexpr char kUserName[] = "test-user@chromium.org";

constexpr char kContentAreaUser0[] = "foo@gmail.com";
constexpr char kContentAreaUser1[] = "bar@gmail.com";

content::ClipboardPasteData MakeClipboardPasteData(
    std::string text,
    std::string image,
    std::vector<base::FilePath> file_paths) {
  content::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = base::UTF8ToUTF16(text);
  clipboard_paste_data.png = std::vector<uint8_t>(image.begin(), image.end());
  clipboard_paste_data.file_paths = std::move(file_paths);
  return clipboard_paste_data;
}

class DialogObserver : public enterprise_connectors::
                           ContentAnalysisDialogController::TestObserver {
 public:
  DialogObserver() {
    enterprise_connectors::ContentAnalysisDialogController::
        SetObserverForTesting(this);
  }
  ~DialogObserver() override {
    enterprise_connectors::ContentAnalysisDialogController::
        SetObserverForTesting(nullptr);
  }
  void ViewsFirstShown(
      enterprise_connectors::ContentAnalysisDialogDelegateBase* dialog,
      base::TimeTicks timestamp) override {
    // Desktop builds always create the Views implementation.
    dialog_ =
        static_cast<enterprise_connectors::ContentAnalysisDialogDelegate*>(
            dialog);
    run_loop_.Quit();
  }
  enterprise_connectors::ContentAnalysisDialogDelegate* WaitForDialog() {
    if (!dialog_) {
      run_loop_.Run();
    }
    auto* dialog = dialog_.get();
    dialog_ = nullptr;
    return dialog;
  }

 private:
  raw_ptr<enterprise_connectors::ContentAnalysisDialogDelegate> dialog_ =
      nullptr;
  base::RunLoop run_loop_;
};

// Holds the verdict for an image's bitmap until `release` is run, so it can
// come in after the user answered the warning shown for the image's markup.
// `release` must outlive the delegate.
class HoldBitmapVerdictDelegate
    : public enterprise_connectors::test::FakeContentAnalysisDelegate {
 public:
  HoldBitmapVerdictDelegate(
      base::OnceClosure& release,
      StatusCallback status_callback,
      content::WebContents* web_contents,
      Data data,
      CompletionCallback callback,
      enterprise_connectors::DeepScanAccessPoint access_point)
      : FakeContentAnalysisDelegate(base::DoNothing(),
                                    std::move(status_callback),
                                    "dm_token",
                                    web_contents,
                                    std::move(data),
                                    std::move(callback),
                                    access_point),
        release_(release) {}

  // Use with `ContentAnalysisDelegate::SetFactoryForTesting()`, like
  // `FakeContentAnalysisDelegate::Create()`.
  static std::unique_ptr<enterprise_connectors::ContentAnalysisDelegate> Create(
      base::OnceClosure* release,
      StatusCallback status_callback,
      content::WebContents* web_contents,
      Data data,
      CompletionCallback callback,
      enterprise_connectors::DeepScanAccessPoint access_point) {
    auto delegate = std::make_unique<HoldBitmapVerdictDelegate>(
        *release, std::move(status_callback), web_contents, std::move(data),
        std::move(callback), access_point);
    enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeClipboardRequestHandler::Create,
            base::Unretained(delegate.get())));
    return delegate;
  }

  void FakeUploadClipboardDataForDeepScanning(
      ui::ClipboardFormatType format_type,
      std::unique_ptr<enterprise_connectors::BinaryUploadRequest> request)
      override {
    if (!enterprise_connectors::IsImageClipboardFormat(format_type)) {
      FakeContentAnalysisDelegate::FakeUploadClipboardDataForDeepScanning(
          std::move(format_type), std::move(request));
      return;
    }
    *release_ = base::BindOnce(
        [](base::WeakPtr<FakeContentAnalysisDelegate> delegate,
           ui::ClipboardFormatType format_type,
           std::unique_ptr<enterprise_connectors::BinaryUploadRequest>
               request) {
          if (delegate) {
            delegate->FakeContentAnalysisDelegate::
                FakeUploadClipboardDataForDeepScanning(std::move(format_type),
                                                       std::move(request));
          }
        },
        weakptr_factory_.GetWeakPtr(), std::move(format_type),
        std::move(request));
  }

 private:
  const raw_ref<base::OnceClosure> release_;
};

// TODO(crbug.com/387484337): Set up equivalent browser tests for Clank.
// Tests for functions and classes declared in data_protection_clipboard_utils.h
// For browser tests that test data protection integration with Chrome's
// clipboard logic, see clipboard_browsertests.cc
class DataControlsClipboardUtilsBrowserTestBase
    : public MixinBasedInProcessBrowserTest {
 public:
  DataControlsClipboardUtilsBrowserTestBase() {
    std::vector<base::test::FeatureRef> enabled_features = {
        data_controls::kDataControlsSearchWith,
        enterprise_connectors::kContentAnalysisClipboardCopy,
        enterprise_connectors::kGlicBulkDataEntrySupport,
        data_controls::kDataControlsGlic,
        safe_browsing::kClientSideDetectionClipboardCopyApi};
    std::vector<base::test::FeatureRef> disabled_features = {};

    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
    active_user_test_mixin_ =
        std::make_unique<enterprise_connectors::test::ActiveUserTestMixin>(
            &mixin_host_, this, &embedded_https_test_server(),
            std::vector<const char*>({kContentAreaUser0, kContentAreaUser1}));

    ui::TestClipboard::CreateForCurrentThread();
  }

  ~DataControlsClipboardUtilsBrowserTestBase() override {
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

  void SetupContentAnalysisToBlockCopy() {
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::DATA_COPIED,
        R"(
          {
            "service_provider": "google",
            "enable": [
              {
                "url_list": ["*"],
                "tags": ["dlp"]
              }
            ],
            "block_until_verdict": 1
          })",
        machine_scope());

    auto status_callback = base::BindRepeating([](const std::string& contents,
                                                  const base::FilePath& path) {
      return enterprise_connectors::test::FakeContentAnalysisDelegate::
          DlpResponse(
              enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS,
              "dlp", enterprise_connectors::TriggeredRule::BLOCK);
    });
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            base::DoNothing(), status_callback, "dm_token"));
  }

  void SetupContentAnalysisToWarnCopy(bool require_justification = false) {
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::DATA_COPIED,
        require_justification ? R"(
          {
            "service_provider": "google",
            "enable": [
              {
                "url_list": ["*"],
                "tags": ["dlp"]
              }
            ],
            "require_justification_tags": ["dlp"],
            "block_until_verdict": 1
          })"
                              : R"(
          {
            "service_provider": "google",
            "enable": [
              {
                "url_list": ["*"],
                "tags": ["dlp"]
              }
            ],
            "block_until_verdict": 1
          })",
        machine_scope());

    auto status_callback = base::BindRepeating([](const std::string& contents,
                                                  const base::FilePath& path) {
      return enterprise_connectors::test::FakeContentAnalysisDelegate::
          DlpResponse(
              enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS,
              "dlp", enterprise_connectors::TriggeredRule::WARN);
    });
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            base::DoNothing(), status_callback, "dm_token"));
  }

  using CopyResultFuture =
      base::test::TestFuture<const ui::ClipboardFormatType&,
                             const content::ClipboardPasteData&,
                             std::optional<std::u16string>>;

  content::WebContents* OpenPopupAtUrl(const GURL& url,
                                       bool is_app_popup = false) {
    BrowserWindowInterface* popup_browser = nullptr;
    if (is_app_popup) {
      popup_browser =
          CreateBrowserWindow(BrowserWindowCreateParams::CreateForAppPopup(
              "test_app_name", /*trusted_source=*/false, gfx::Rect(),
              browser()->GetProfile(), /*user_gesture=*/false));
      AddBlankTabAndShow(popup_browser);
    } else {
      popup_browser = CreateBrowserForPopup(browser()->GetProfile());
    }
    content::WebContents* popup_contents =
        popup_browser->GetTabStripModel()->GetActiveWebContents();
    EXPECT_TRUE(content::NavigateToURL(popup_contents, url));
    return popup_contents;
  }

  void StartPlainTextCopyFromContents(content::WebContents* web_contents,
                                      const GURL& url,
                                      const std::u16string& text,
                                      CopyResultFuture& future) {
    auto source = content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(url),
        base::BindLambdaForTesting(
            [web_contents]() { return web_contents->GetBrowserContext(); }),
        *web_contents->GetPrimaryMainFrame());
    ui::ClipboardMetadata metadata = {
        .size = text.size(),
        .format_type = ui::ClipboardFormatType::PlainTextType(),
    };
    content::ClipboardPasteData data;
    data.text = text;
    IsClipboardCopyAllowedByPolicy(source, metadata, data,
                                   future.GetCallback());
  }

  void ClickToastActionButton(ToastController* toast_controller) {
    toasts::ToastView* toast_view = toast_controller->GetToastViewForTesting();
    ASSERT_TRUE(toast_view);
    views::MdTextButton* action_button =
        toast_view->action_button_for_testing();
    ASSERT_TRUE(action_button);
    views::test::ButtonTestApi(action_button)
        .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                    gfx::Point(), base::TimeTicks(),
                                    ui::EF_LEFT_MOUSE_BUTTON,
                                    ui::EF_LEFT_MOUSE_BUTTON));
  }

  void VerifyCopyWarningBypassedInPopup(bool is_app_popup) {
    active_user_test_mixin_->SetFakeCookieValue();
    SetupDMToken();
    SetupContentAnalysisToWarnCopy();

    ASSERT_TRUE(embedded_test_server()->Start());
    const GURL url = embedded_test_server()->GetURL("/empty.html");
    content::WebContents* popup_contents = OpenPopupAtUrl(url, is_app_popup);
    auto* toast_controller =
        ToastController::MaybeGetForWebContents(popup_contents);
    ASSERT_TRUE(toast_controller);

    const std::u16string text(100, 'a');
    CopyResultFuture future;
    StartPlainTextCopyFromContents(popup_contents, url, text, future);

    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return toast_controller->IsShowingToast(); }));
    EXPECT_EQ(toast_controller->GetCurrentToastId(),
              ToastId::kEnterpriseCopyWarning);

    ASSERT_NO_FATAL_FAILURE(ClickToastActionButton(toast_controller));

    ASSERT_TRUE(future.Wait());
    EXPECT_EQ(future.Get<0>().GetName(),
              ui::ClipboardFormatType::PlainTextType().GetName());
    EXPECT_EQ(future.Get<1>().text, text);
    EXPECT_FALSE(future.Get<2>().has_value());
  }

  void SetupContentAnalysisToBlock() {
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY,
        R"(
          {
            "service_provider": "google",
            "enable": [
              {
                "url_list": ["*"],
                "tags": ["dlp"]
              }
            ],
            "block_until_verdict": 1
          })",
        machine_scope());

    auto status_callback = base::BindRepeating([](const std::string& contents,
                                                  const base::FilePath& path) {
      return enterprise_connectors::test::FakeContentAnalysisDelegate::
          DlpResponse(
              enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS,
              "dlp", enterprise_connectors::TriggeredRule::BLOCK);
    });
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            base::DoNothing(), status_callback, "dm_token"));
  }

  void SetupDMToken() {
#if BUILDFLAG(IS_CHROMEOS)
    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
#else
    if (machine_scope()) {
      policy::SetDMTokenForTesting(
          policy::DMToken::CreateValidToken("dm_token"));
    } else {
      auto* manager = browser()->GetProfile()->GetUserCloudPolicyManager();
      if (manager && manager->core()->client()) {
        manager->core()->client()->SetupRegistration("dm_token", "client_id",
                                                     {});
      } else {
        enterprise_connectors::test::SetProfileDMToken(browser()->GetProfile(),
                                                       "dm_token");
      }
    }
#endif
  }

  virtual bool machine_scope() const = 0;

  virtual bool use_workspace_urls() const = 0;

  // The level a copy kept in managed Chrome by the content analysis policy set
  // up with `machine_scope()` is tracked with: "managed Chrome" is only the
  // profile the copy was made from when the policy applies to that profile,
  // and the whole browser when it applies to the browser. On ChromeOS connector
  // policies always apply to the whole browser, whichever scope they are set
  // with, see `ConnectorsService::GetPolicyScope()`.
  data_controls::CopyRestrictionLevel ExpectedContentAnalysisKeptLevel() const {
#if BUILDFLAG(IS_CHROMEOS)
    return data_controls::CopyRestrictionLevel::kKeptInManagedBrowser;
#else
    return ExpectedDataControlsKeptLevel();
#endif
  }

  // Same for a copy kept in managed Chrome by a Data Controls rule set up with
  // `machine_scope()`, which follows the scope of its policy on every platform.
  data_controls::CopyRestrictionLevel ExpectedDataControlsKeptLevel() const {
    return machine_scope()
               ? data_controls::CopyRestrictionLevel::kKeptInManagedBrowser
               : data_controls::CopyRestrictionLevel::kKeptInManagedProfile;
  }

  const char* test_url_0() const {
    return use_workspace_urls() ? kWorkspaceUrlForUser0 : kNonWorkspaceUrl;
  }

  const char* test_url_1() const {
    return use_workspace_urls() ? kWorkspaceUrlForUser1 : kNonWorkspaceUrl;
  }

  void SetUpOnMainThread() override {
    MixinBasedInProcessBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(browser());
    event_report_validator_helper_ = std::make_unique<
        enterprise_connectors::test::EventReportValidatorHelper>(
        browser()->GetProfile(), /*browser_test=*/true);
  }

  void TearDownOnMainThread() override {
    event_report_validator_helper_.reset();

    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        enterprise_connectors::ContentAnalysisDelegate::Factory());
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());

    MixinBasedInProcessBrowserTest::TearDownOnMainThread();
  }

  content::WebContents* contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  content::ClipboardEndpoint CreateURLClipboardEndpoint(const char* url) {
    return content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(GURL(url)),
        base::BindLambdaForTesting(
            [this]() { return contents()->GetBrowserContext(); }),
        *contents()->GetPrimaryMainFrame());
  }

  Profile* CreateAdditionalProfile() {
    ProfileManager* profile_manager = g_browser_process->profile_manager();

    base::FilePath new_path =
        profile_manager->GenerateNextProfileDirectoryPath();
    Profile& profile =
        profiles::testing::CreateProfileSync(profile_manager, new_path);
    return &profile;
  }

 protected:
  std::unique_ptr<enterprise_connectors::test::EventReportValidatorHelper>
      event_report_validator_helper_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<enterprise_connectors::test::ActiveUserTestMixin>
      active_user_test_mixin_;
};

class DataControlsClipboardUtilsBrowserTest
    : public DataControlsClipboardUtilsBrowserTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  bool machine_scope() const override { return std::get<0>(GetParam()); }
  bool use_workspace_urls() const override { return std::get<1>(GetParam()); }
};

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarningCanceled) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Wait until the warning creates the Toast.
  while (!toast_controller->IsShowingToast()) {
    base::RunLoop().RunUntilIdle();
  }

  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyWarning);

  toast_controller->GetToastWidgetForTesting()->CloseNow();

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());
  EXPECT_EQ(replacement.value(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*replacement);
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

INSTANTIATE_TEST_SUITE_P(All,
                         DataControlsClipboardUtilsBrowserTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

}  // namespace

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteAllowed_NoSource) {
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.ExpectNoReport();

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint("https://google.com");
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_FALSE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");

  EXPECT_FALSE(helper.dialog());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteAllowed_SameSource) {
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.ExpectNoReport();

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = CreateURLClipboardEndpoint(test_url_0());
  auto destination = CreateURLClipboardEndpoint(test_url_0());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::HtmlType(),
  };
  EXPECT_FALSE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");

  EXPECT_FALSE(helper.dialog());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteBlockedByDataControls_DestinationRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser1);
  }
  expected_event.set_url(test_url_1());
  expected_event.set_tab_url(test_url_1());
  expected_event.set_source("CLIPBOARD");
  expected_event.set_destination(test_url_1());
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(222);
  triggered_rule.set_rule_name("rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "rule_name",
                                   "rule_id": "222",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint(test_url_1());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  auto paste_data = future.Get();
  EXPECT_FALSE(paste_data);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteWarnedByDataControls_BypassedDestinationRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop_warn;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_warn.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
      expected_warned_dlp_event;
  if (use_workspace_urls()) {
    expected_warned_dlp_event.set_web_app_signed_in_account(kContentAreaUser0);
  }
  expected_warned_dlp_event.set_url(test_url_0());
  expected_warned_dlp_event.set_tab_url(test_url_0());
  expected_warned_dlp_event.set_source("CLIPBOARD");
  expected_warned_dlp_event.set_destination(test_url_0());
  expected_warned_dlp_event.set_content_type("image/svg+xml");
  expected_warned_dlp_event.set_content_size(1234);
  expected_warned_dlp_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_warned_dlp_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(333);
  triggered_rule.set_rule_name("warn_rule_name");

  *expected_warned_dlp_event.add_triggered_rule_info() = triggered_rule;
  expected_warned_dlp_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_warned_dlp_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(
      std::move(expected_warned_dlp_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_rule_name",
                                   "rule_id": "333",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint(test_url_0());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::SvgType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  helper.WaitForDialogToInitialize();
  run_loop_warn.Run();

  // The first warn event should already be reported before the dialog has been
  // initialized, so it can be reassigned so that the bypass event can be
  // validated.
  base::RunLoop run_loop_bypass;
  event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
      expected_bypassed_dlp_event;
  if (use_workspace_urls()) {
    expected_bypassed_dlp_event.set_web_app_signed_in_account(
        kContentAreaUser0);
  }
  expected_bypassed_dlp_event.set_url(test_url_0());
  expected_bypassed_dlp_event.set_tab_url(test_url_0());
  expected_bypassed_dlp_event.set_source("CLIPBOARD");
  expected_bypassed_dlp_event.set_destination(test_url_0());
  expected_bypassed_dlp_event.set_content_type("image/svg+xml");
  expected_bypassed_dlp_event.set_content_size(1234);
  expected_bypassed_dlp_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_bypassed_dlp_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_bypassed_rule;
  triggered_bypassed_rule.set_rule_id(333);
  triggered_bypassed_rule.set_rule_name("warn_rule_name");

  *expected_bypassed_dlp_event.add_triggered_rule_info() =
      triggered_bypassed_rule;
  expected_bypassed_dlp_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_bypassed_dlp_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(
      std::move(expected_bypassed_dlp_event));

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");
  run_loop_bypass.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteWarnedByDataControls_CanceledDestinationRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser1);
  }
  expected_event.set_url(test_url_1());
  expected_event.set_tab_url(test_url_1());
  expected_event.set_source("CLIPBOARD");
  expected_event.set_destination(test_url_1());
  expected_event.set_content_type("image/png");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(1416);
  triggered_rule.set_rule_name("warn rule name");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn rule name",
                                   "rule_id": "1416",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint(test_url_1());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PngType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  helper.WaitForDialogToInitialize();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  auto paste_data = future.Get();
  EXPECT_FALSE(paste_data);
  run_loop.Run();
}

class DataControlsClipboardUtilsDismissTest
    : public DataControlsClipboardUtilsBrowserTestBase,
      public testing::WithParamInterface<
          std::tuple<bool, bool, data_controls::Rule::Level>> {
 public:
  bool machine_scope() const override { return std::get<0>(GetParam()); }
  bool use_workspace_urls() const override { return std::get<1>(GetParam()); }
  data_controls::Rule::Level level() const { return std::get<2>(GetParam()); }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    DataControlsClipboardUtilsDismissTest,
    testing::Combine(testing::Bool(),
                     testing::Bool(),
                     testing::Values(data_controls::Rule::Level::kBlock,
                                     data_controls::Rule::Level::kWarn)));

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsDismissTest,
                       Paste_DismissWithEsc) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser1);
  }
  expected_event.set_url(test_url_1());
  expected_event.set_tab_url(test_url_1());
  expected_event.set_source("CLIPBOARD");
  expected_event.set_destination(test_url_1());
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      level() == data_controls::Rule::Level::kBlock
          ? chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED
          : chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(1234);
  triggered_rule.set_rule_name("rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(
      browser()->GetProfile()->GetPrefs(),
      {base::StringPrintf(R"({
                 "name": "rule_name",
                 "rule_id": "1234",
                 "destinations": {
                   "urls": ["google.com", "not.workspace.com"]
                 },
                 "restrictions": [
                   {"class": "CLIPBOARD", "level": "%s"}
                 ]
               })",
                          data_controls::Rule::LevelToString(level()))},
      machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      level() == data_controls::Rule::Level::kBlock
          ? data_controls::DataControlsDialog::Type::kClipboardPasteBlock
          : data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint(test_url_1());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  helper.WaitForDialogToInitialize();
  if (level() == data_controls::Rule::Level::kWarn) {
    EXPECT_FALSE(future.IsReady());
  }
  helper.DismissWithEsc();
  helper.WaitForDialogToClose();

  auto paste_data = future.Get();
  EXPECT_FALSE(paste_data);
  run_loop.Run();
}

// ChromeOS requires extra boilerplate to run this test, and since copy-pasting
// between profiles on ChromeOS isn't a meaningful test it is simply omitted
// from running this.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteBlockedByDataControls_SourceRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  // By making a new profile for this test, we ensure we can prevent pasting to
  // it by having the rule set in the source profile only.
  Profile* source_profile = CreateAdditionalProfile();
  data_controls::SetDataControls(source_profile->GetPrefs(), {R"({
                                   "name": "report_rule_name",
                                   "rule_id": "4321",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);

  base::RunLoop report_run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();

  // The event should only be reported when the policies are set at the machine
  // level as we would otherwise be reporting from a different unmanaged or
  // unaffiliated profile.
  if (machine_scope()) {
    event_validator.SetDoneClosure(report_run_loop.QuitClosure());
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    }
    expected_event.set_url(test_url_1());
    expected_event.set_tab_url(test_url_1());
    expected_event.set_source("OTHER_PROFILE");
    expected_event.set_destination(test_url_1());
    expected_event.set_content_type("text/plain");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            WEB_CONTENT_UPLOAD);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(4321);
    triggered_rule.set_rule_name("report_rule_name");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  } else {
    event_validator.ExpectNoReport();
  }

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_0())),
      base::BindLambdaForTesting(
          [&source_profile]() -> content::BrowserContext* {
            return source_profile;
          }),
      *contents()->GetPrimaryMainFrame());
  auto destination = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_1())),
      base::BindLambdaForTesting(
          [this]() { return contents()->GetBrowserContext(); }),
      *contents()->GetPrimaryMainFrame());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  auto paste_data = future.Get();
  EXPECT_FALSE(paste_data);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  if (machine_scope()) {
    report_run_loop.Run();
  }
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteWarnedByDataControls_BypassedSourceRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  // By making a new profile for this test, we ensure we can prevent pasting to
  // it by having the rule set in the source profile only.
  Profile* source_profile = CreateAdditionalProfile();
  data_controls::SetDataControls(source_profile->GetPrefs(), {R"({
                                   "name": "report_rule_name",
                                   "rule_id": "6543",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::RunLoop run_loop_warn;
  auto event_validator = event_report_validator_helper_->CreateValidator();

  // The event should only be reported when the policies are set at the machine
  // level as we would otherwise be reporting from a different unmanaged or
  // unaffiliated profile.
  if (machine_scope()) {
    event_validator.SetDoneClosure(run_loop_warn.QuitClosure());
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    }
    expected_event.set_url(test_url_1());
    expected_event.set_tab_url(test_url_1());
    expected_event.set_source("OTHER_PROFILE");
    expected_event.set_destination(test_url_1());
    expected_event.set_content_type("text/plain");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            WEB_CONTENT_UPLOAD);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(6543);
    triggered_rule.set_rule_name("report_rule_name");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  } else {
    event_validator.ExpectNoReport();
  }

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_0())),
      base::BindLambdaForTesting(
          [&source_profile]() -> content::BrowserContext* {
            return source_profile;
          }),
      *contents()->GetPrimaryMainFrame());
  auto destination = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_1())),
      base::BindLambdaForTesting(
          [this]() { return contents()->GetBrowserContext(); }),
      *contents()->GetPrimaryMainFrame());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  helper.WaitForDialogToInitialize();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  base::RunLoop run_loop_bypass;
  if (machine_scope()) {
    run_loop_warn.Run();

    // The first warn event should already be reported before the dialog has
    // been initialized, so it can be reassigned so that the bypass event can be
    // validated.
    event_validator = event_report_validator_helper_->CreateValidator();
    event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    }
    expected_event.set_url(test_url_1());
    expected_event.set_tab_url(test_url_1());
    expected_event.set_source("OTHER_PROFILE");
    expected_event.set_destination(test_url_1());
    expected_event.set_content_type("text/plain");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            WEB_CONTENT_UPLOAD);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(6543);
    triggered_rule.set_rule_name("report_rule_name");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  }

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");

  if (machine_scope()) {
    run_loop_bypass.Run();
  }
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteWarnedByDataControls_CanceledSourceRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  // By making a new profile for this test, we ensure we can prevent pasting to
  // it by having the rule set in the source profile only.
  Profile* source_profile = CreateAdditionalProfile();
  data_controls::SetDataControls(source_profile->GetPrefs(), {R"({
                                   "name": "report_rule_name",
                                   "rule_id": "7654",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::RunLoop report_run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();

  // The event should only be reported when the policies are set at the machine
  // level as we would otherwise be reporting from a different unmanaged or
  // unaffiliated profile.
  if (machine_scope()) {
    event_validator.SetDoneClosure(report_run_loop.QuitClosure());
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    }
    expected_event.set_url(test_url_1());
    expected_event.set_tab_url(test_url_1());
    expected_event.set_source("OTHER_PROFILE");
    expected_event.set_destination(test_url_1());
    expected_event.set_content_type("text/plain");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            WEB_CONTENT_UPLOAD);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(7654);
    triggered_rule.set_rule_name("report_rule_name");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  } else {
    event_validator.ExpectNoReport();
  }

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_0())),
      base::BindLambdaForTesting(
          [&source_profile]() -> content::BrowserContext* {
            return source_profile;
          }),
      *contents()->GetPrimaryMainFrame());
  auto destination = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_1())),
      base::BindLambdaForTesting(
          [this]() { return contents()->GetBrowserContext(); }),
      *contents()->GetPrimaryMainFrame());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  helper.WaitForDialogToInitialize();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  auto paste_data = future.Get();
  EXPECT_FALSE(paste_data);

  if (machine_scope()) {
    report_run_loop.Run();
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteReportedByDataControls_DestinationRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser0);
  }
  expected_event.set_url(test_url_0());
  expected_event.set_tab_url(test_url_0());
  expected_event.set_source("CLIPBOARD");
  expected_event.set_destination(test_url_0());
  expected_event.set_content_type("image/svg+xml");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_ALLOWED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(8765);
  triggered_rule.set_rule_name("report_rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "report_rule_name",
                                   "rule_id": "8765",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "REPORT"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint(test_url_0());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::SvgType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  ASSERT_FALSE(helper.dialog());
  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");
  run_loop.Run();
}

// ChromeOS requires extra boilerplate to run this test, and since copy-pasting
// between profiles on ChromeOS isn't a meaningful test it is simply omitted
// from running this.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteReportedByDataControls_SourceRule) {
  active_user_test_mixin_->SetFakeCookieValue();

  // By making a new profile for this test, we ensure we can prevent pasting to
  // it by having the rule set in the source profile only.
  Profile* source_profile = CreateAdditionalProfile();
  data_controls::SetDataControls(source_profile->GetPrefs(), {R"({
                                   "name": "report_rule_name",
                                   "rule_id": "9753",
                                   "destinations": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "REPORT"}
                                   ]
                                 })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);

  base::RunLoop report_run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();

  // The event should only be reported when the policies are set at the machine
  // level as we would otherwise be reporting from a different unmanaged or
  // unaffiliated profile.
  if (machine_scope()) {
    event_validator.SetDoneClosure(report_run_loop.QuitClosure());
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    }
    expected_event.set_url(test_url_1());
    expected_event.set_tab_url(test_url_1());
    expected_event.set_source("OTHER_PROFILE");
    expected_event.set_destination(test_url_1());
    expected_event.set_content_type("text/plain");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            WEB_CONTENT_UPLOAD);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_ALLOWED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(9753);
    triggered_rule.set_rule_name("report_rule_name");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  } else {
    event_validator.ExpectNoReport();
  }

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_0())),
      base::BindLambdaForTesting(
          [&source_profile]() -> content::BrowserContext* {
            return source_profile;
          }),
      *contents()->GetPrimaryMainFrame());
  auto destination = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL(test_url_1())),
      base::BindLambdaForTesting(
          [this]() { return contents()->GetBrowserContext(); }),
      *contents()->GetPrimaryMainFrame());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  ASSERT_FALSE(helper.dialog());
  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");

  if (machine_scope()) {
    report_run_loop.Run();
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest, CopyAllowed) {
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.ExpectNoReport();

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL("https://google.com")),
      base::BindLambdaForTesting(
          [this]() { return contents()->GetBrowserContext(); }),
      *contents()->GetPrimaryMainFrame());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_FALSE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest, CopyReported) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    expected_event.set_source_web_app_signed_in_account(kContentAreaUser1);
  }
  expected_event.set_url(test_url_1());
  expected_event.set_tab_url(test_url_1());
  expected_event.set_source(test_url_1());
  expected_event.set_destination("");
  expected_event.set_content_type("image/svg+xml");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_ALLOWED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(1248);
  triggered_rule.set_rule_name("report_only");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "report_only",
                                   "rule_id": "1248",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "REPORT"}
                                   ]
                                 })"},
                                 machine_scope());

  auto source = CreateURLClipboardEndpoint(test_url_1());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::SvgType(),
  };
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest, CopyBlocked) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser0);
    expected_event.set_source_web_app_signed_in_account(kContentAreaUser0);
  }
  expected_event.set_url(test_url_0());
  expected_event.set_tab_url(test_url_0());
  expected_event.set_source(test_url_0());
  expected_event.set_destination("");
  expected_event.set_content_type("image/svg+xml");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(987);
  triggered_rule.set_rule_name("block");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "block",
                                   "rule_id": "987",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyBlock);

  auto source = CreateURLClipboardEndpoint(test_url_0());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::SvgType(),
  };
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  EXPECT_TRUE(future.IsReady());
  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyWarnedThenCanceled) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser1);
    expected_event.set_source_web_app_signed_in_account(kContentAreaUser1);
  }
  expected_event.set_url(test_url_1());
  expected_event.set_tab_url(test_url_1());
  expected_event.set_source(test_url_1());
  expected_event.set_destination("");
  expected_event.set_content_type("image/png");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(3927);
  triggered_rule.set_rule_name("warn");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn",
                                   "rule_id": "3927",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);

  auto source = CreateURLClipboardEndpoint(test_url_1());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PngType(),
  };
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  helper.WaitForDialogToInitialize();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyWarnedThenCanceled_OsClipboardDestination) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser0);
    expected_event.set_source_web_app_signed_in_account(kContentAreaUser0);
  }
  expected_event.set_url(test_url_0());
  expected_event.set_tab_url(test_url_0());
  expected_event.set_source(test_url_0());
  expected_event.set_destination("");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(1234);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(101);
  triggered_rule.set_rule_name("warn_cancel");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_cancel",
                                   "rule_id": "101",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "destinations": {
                                     "os_clipboard": true
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);

  auto source = CreateURLClipboardEndpoint(test_url_0());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  helper.WaitForDialogToInitialize();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyWarnedThenBypassed) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop_warn;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_warn.QuitClosure());

  {
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser1);
      expected_event.set_source_web_app_signed_in_account(kContentAreaUser1);
    }
    expected_event.set_url(test_url_1());
    expected_event.set_tab_url(test_url_1());
    expected_event.set_source(test_url_1());
    expected_event.set_destination("");
    expected_event.set_content_type("text/html");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(chrome::cros::reporting::proto::
                                   DataTransferEventTrigger::CLIPBOARD_COPY);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(12345);
    triggered_rule.set_rule_name("warn_bypass");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  }

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_bypass",
                                   "rule_id": "12345",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);

  auto source = CreateURLClipboardEndpoint(test_url_1());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::HtmlType(),
  };
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  helper.WaitForDialogToInitialize();

  run_loop_warn.Run();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());

  // The first warn event should already be reported before the dialog has been
  // initialized, so it can be reassigned so that the bypass event can be
  // validated.
  base::RunLoop run_loop_bypass;
  event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event_bypass;
  if (use_workspace_urls()) {
    expected_event_bypass.set_web_app_signed_in_account(kContentAreaUser1);
    expected_event_bypass.set_source_web_app_signed_in_account(
        kContentAreaUser1);
  }
  expected_event_bypass.set_url(test_url_1());
  expected_event_bypass.set_tab_url(test_url_1());
  expected_event_bypass.set_source(test_url_1());
  expected_event_bypass.set_destination("");
  expected_event_bypass.set_content_type("text/html");
  expected_event_bypass.set_content_size(1234);
  expected_event_bypass.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event_bypass.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule_bypass;
  triggered_rule_bypass.set_rule_id(12345);
  triggered_rule_bypass.set_rule_name("warn_bypass");

  *expected_event_bypass.add_triggered_rule_info() = triggered_rule_bypass;
  expected_event_bypass.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event_bypass.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event_bypass));

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
  run_loop_bypass.Run();
}

// Bypassing a copy warning after its source subframe is removed must neither
// crash nor let the copy through unchecked.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyWarnedThenBypassed_SourceSubframeRemoved) {
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "sources": {"urls": ["*"]},
                                   "destinations": {"os_clipboard": true},
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL("/iframe.html")));
  content::RenderFrameHostWrapper child_frame(
      content::ChildFrameAt(contents(), 0));
  ASSERT_TRUE(child_frame.get());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      content::CreateClipboardEndpoint(*child_frame.get()),
      {.size = 1234, .format_type = ui::ClipboardFormatType::PlainTextType()},
      MakeClipboardPasteData("foo", "", {}), future.GetCallback());
  helper.WaitForDialogToInitialize();

  ASSERT_TRUE(
      content::ExecJs(contents(), "document.getElementById('test').remove();"));
  ASSERT_TRUE(child_frame.WaitUntilRenderFrameDeleted());
  EXPECT_FALSE(future.IsReady());

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  EXPECT_TRUE(future.Get<content::ClipboardPasteData>().empty());
  EXPECT_FALSE(future.Get<std::optional<std::u16string>>());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyWarnedThenBypassed_OsClipboardDestination) {
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop_warn;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_warn.QuitClosure());

  {
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser0);
      expected_event.set_source_web_app_signed_in_account(kContentAreaUser0);
    }
    expected_event.set_url(test_url_0());
    expected_event.set_tab_url(test_url_0());
    expected_event.set_source(test_url_0());
    expected_event.set_destination("");
    expected_event.set_content_type("text/html");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(chrome::cros::reporting::proto::
                                   DataTransferEventTrigger::CLIPBOARD_COPY);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(111);
    triggered_rule.set_rule_name("warn_bypass_os");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  }

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_bypass_os",
                                   "rule_id": "111",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "destinations": {
                                     "os_clipboard": true
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);

  auto source = CreateURLClipboardEndpoint(test_url_0());
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::HtmlType(),
  };
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  helper.WaitForDialogToInitialize();

  // The dialog will stay up until a user action dismisses it, so `future`
  // shouldn't be ready yet.
  EXPECT_FALSE(future.IsReady());
  run_loop_warn.Run();

  // The first warn event should already be reported before the dialog has been
  // initialized, so it can be reassigned so that the bypass event can be
  // validated.
  base::RunLoop run_loop_bypass;
  event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());

  {
    chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
    if (use_workspace_urls()) {
      expected_event.set_web_app_signed_in_account(kContentAreaUser0);
      expected_event.set_source_web_app_signed_in_account(kContentAreaUser0);
    }
    expected_event.set_url(test_url_0());
    expected_event.set_tab_url(test_url_0());
    expected_event.set_source(test_url_0());
    expected_event.set_destination("");
    expected_event.set_content_type("text/html");
    expected_event.set_content_size(1234);
    expected_event.set_trigger(chrome::cros::reporting::proto::
                                   DataTransferEventTrigger::CLIPBOARD_COPY);
    expected_event.set_event_result(
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

    ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
    triggered_rule.set_rule_id(111);
    triggered_rule.set_rule_name("warn_bypass_os");

    *expected_event.add_triggered_rule_info() = triggered_rule;
    expected_event.set_profile_identifier(
        browser()->GetProfile()->GetPath().AsUTF8Unsafe());
    expected_event.set_profile_user_name(kUserName);

    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));
  }

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
  run_loop_bypass.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyBlockedOsClipboardThenPasteWarnedThenBypassed) {
  // Set up a block rule for copying to the OS clipboard and a warn rule for all
  // pastes.
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(),
                                 {R"({
                                   "name": "block_os_clipboard",
                                   "rule_id": "121",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "destinations": {
                                     "os_clipboard": true
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })",
                                  R"({
                                   "name": "warn_on_all_pastes",
                                   "rule_id": "131",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "destinations": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
      .seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste),
  };

  auto source = CreateURLClipboardEndpoint("https://source.com");
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      copy_future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 copy_future.GetCallback());

  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Check that replacement is populated as copying to the OS clipboard is
  // blocked.
  auto replacement = copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(replacement);

  base::RunLoop run_loop_warn;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_warn.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
      expected_warned_dlp_event;
  expected_warned_dlp_event.set_url("https://destination.com/");
  expected_warned_dlp_event.set_tab_url("https://destination.com/");
  expected_warned_dlp_event.set_source("https://source.com/");
  expected_warned_dlp_event.set_destination("https://destination.com/");
  expected_warned_dlp_event.set_content_type("text/plain");
  expected_warned_dlp_event.set_content_size(1234);
  expected_warned_dlp_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_warned_dlp_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_warned_rule;
  triggered_warned_rule.set_rule_id(131);
  triggered_warned_rule.set_rule_name("warn_on_all_pastes");

  *expected_warned_dlp_event.add_triggered_rule_info() = triggered_warned_rule;
  expected_warned_dlp_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_warned_dlp_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(
      std::move(expected_warned_dlp_event));

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      paste_future;
  auto paste_source = CreateURLClipboardEndpoint("https://source.com/");
  auto paste_destination =
      CreateURLClipboardEndpoint("https://destination.com");
  EXPECT_TRUE(
      IsPastePolicyCheckRequired(paste_source, paste_destination, metadata));
  // Simulate clipboard paste data being replaced.
  PasteIfAllowedByPolicy(paste_source, paste_destination, metadata,
                         MakeClipboardPasteData("replacement", "", {}),
                         paste_future.GetCallback());

  helper.WaitForDialogToInitialize();
  run_loop_warn.Run();

  base::RunLoop run_loop_bypass;
  event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
      expected_bypassed_dlp_event;
  expected_bypassed_dlp_event.set_url("https://destination.com/");
  expected_bypassed_dlp_event.set_tab_url("https://destination.com/");
  expected_bypassed_dlp_event.set_source("https://source.com/");
  expected_bypassed_dlp_event.set_destination("https://destination.com/");
  expected_bypassed_dlp_event.set_content_type("text/plain");
  expected_bypassed_dlp_event.set_content_size(1234);
  expected_bypassed_dlp_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_bypassed_dlp_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_bypassed_rule;
  triggered_bypassed_rule.set_rule_id(131);
  triggered_bypassed_rule.set_rule_name("warn_on_all_pastes");

  *expected_bypassed_dlp_event.add_triggered_rule_info() =
      triggered_bypassed_rule;
  expected_bypassed_dlp_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_bypassed_dlp_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(
      std::move(expected_bypassed_dlp_event));

  EXPECT_FALSE(paste_future.IsReady());

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  // Check that the paste data is replaced back to the original data after the
  // bypass.
  auto paste_data = paste_future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"foo");
  run_loop_bypass.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       FindBar_CopyAllowed) {
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.ExpectNoReport();

  // Without any restriction, selected text is allowed to reach the find bar.
  EXPECT_TRUE(CanPopulateFindBarFromSelection(contents()));

  // Without any restriction, text in the find bar is allowed to be copied and
  // isn't replaced.
  const std::u16string kText = u"foo";
  std::u16string copy_replacement;
  EXPECT_FALSE(ReplaceCopyFromFindBar(kText, contents(), &copy_replacement));
  EXPECT_TRUE(copy_replacement.empty());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       FindBar_CopyBlocked) {
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "block",
                                   "rule_id": "987",
                                   "destinations": {
                                     "os_clipboard": true
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());

  // With a blocking Data Controls rule, selected text is not allowed to reach
  // the find bar.
  EXPECT_FALSE(CanPopulateFindBarFromSelection(contents()));

  // With a blocking Data Controls rule, text is not allowed to be copied from
  // the find bar and is instead replaced by a warning message.
  const std::u16string kText = u"foo";
  std::u16string replacement;
  EXPECT_TRUE(ReplaceCopyFromFindBar(kText, contents(), &replacement));
  EXPECT_EQ(replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));

  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Since the current rules don't restrict pasting inside the browser, the
  // original data is replaced back after pasting.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      paste_future;
  auto source = CreateURLClipboardEndpoint("https://source.com/");
  auto destination = CreateURLClipboardEndpoint("https://destination.com");
  ui::ClipboardMetadata metadata = {
      .size = 1234,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
      .seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste),
  };
  // Even though no rule is triggered by the following `PasteIfAllowedByPolicy`
  // call, the policy check is still required to replace back the data.
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("replacement", "", {}),
                         paste_future.GetCallback());
  auto paste_data = paste_future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, kText);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest, FindBar_Paste) {
  // Without any restriction, text pasted in the find bar will be replaced if
  // necessary.
  base::test::TestFuture<std::optional<std::u16string>> replace_future;
  ReplacePasteToFindBar(contents(), replace_future.GetCallback());
  EXPECT_FALSE(replace_future.Get());

  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste,
                                     std::make_unique<ui::DataTransferEndpoint>(
                                         contents()->GetLastCommittedURL()));
    content::AddSourceDataToClipboardWriter(writer,
                                            *contents()->GetPrimaryMainFrame());
    writer.WriteText(u"warning");
  }
  content::ClipboardPasteData data;
  data.text = u"replaced";
  data_controls::LastReplacedClipboardDataObserver::GetInstance()
      ->AddDataToNextSeqno(
          data, data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  base::test::TestFuture<std::optional<std::u16string>> replace_future2;
  ReplacePasteToFindBar(contents(), replace_future2.GetCallback());
  auto paste_replacement = replace_future2.Get();
  EXPECT_TRUE(paste_replacement);
  EXPECT_EQ(*paste_replacement, u"replaced");

  // With a triggered Data Controls rule, the data isn't replaced.
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "block",
                                   "rule_id": "987",
                                   "destinations": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());

  base::test::TestFuture<std::optional<std::u16string>> replace_future3;
  ReplacePasteToFindBar(contents(), replace_future3.GetCallback());
  EXPECT_FALSE(replace_future3.Get());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest, DragAllowed) {
  base::HistogramTester histogram_tester;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.ExpectNoReport();

  bool allowed = IsDragAllowedByPolicy(
      /*source=*/CreateURLClipboardEndpoint("https://google.com"),
      /*drop_data=*/content::DropData());

  EXPECT_TRUE(allowed);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.DragAndDrop.Verdict", 0 /* Allowed */, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.DataControls.DragAndDrop.EvaluationLatency", 1);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest, DragBlocked) {
  base::HistogramTester histogram_tester;
  active_user_test_mixin_->SetFakeCookieValue();

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser0);
    expected_event.set_source_web_app_signed_in_account(kContentAreaUser0);
  }
  expected_event.set_url(test_url_0());
  expected_event.set_tab_url(test_url_0());
  expected_event.set_source(test_url_0());
  expected_event.set_destination("");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(28);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(987);
  triggered_rule.set_rule_name("block");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "block",
                                   "rule_id": "987",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardDragBlock);

  content::DropData drop_data;
  drop_data.text = u"Sensitive Data";

  bool allowed = IsDragAllowedByPolicy(
      /*source=*/CreateURLClipboardEndpoint(test_url_0()),
      /*drop_data=*/drop_data);

  EXPECT_FALSE(allowed);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.DragAndDrop.Verdict", 1 /* Blocked */, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.DataControls.DragAndDrop.EvaluationLatency", 1);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyAndDragConsistentSize) {
  active_user_test_mixin_->SetFakeCookieValue();

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "report_rule",
                                   "rule_id": "987",
                                   "sources": {
                                     "urls": ["google.com", "not.workspace.com"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "REPORT"}
                                   ]
                                 })"},
                                 machine_scope());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  if (use_workspace_urls()) {
    expected_event.set_web_app_signed_in_account(kContentAreaUser0);
    expected_event.set_source_web_app_signed_in_account(kContentAreaUser0);
  }
  expected_event.set_url(test_url_0());
  expected_event.set_tab_url(test_url_0());
  expected_event.set_source(test_url_0());
  expected_event.set_destination("");
  expected_event.set_content_type("text/html");
  expected_event.set_content_size(26);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_ALLOWED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(987);
  triggered_rule.set_rule_name("report_rule");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  // Both Copy and Drag should emit exactly the same report (same size, same
  // type).
  {
    base::RunLoop run_loop;
    auto event_validator = event_report_validator_helper_->CreateValidator();
    event_validator.SetDoneClosure(run_loop.QuitClosure());
    event_validator.ExpectSensitiveDataEvent(expected_event);

    content::ClipboardPasteData data;
    data.html = u"<html></html>";

    auto source = CreateURLClipboardEndpoint(test_url_0());
    ui::ClipboardMetadata metadata = {
        .size = 26,
        .format_type = ui::ClipboardFormatType::HtmlType(),
    };
    EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

    base::test::TestFuture<const ui::ClipboardFormatType&,
                           const content::ClipboardPasteData&,
                           std::optional<std::u16string>>
        copy_future;
    IsClipboardCopyAllowedByPolicy(source, metadata,
                                   /*data=*/data,
                                   /*callback=*/copy_future.GetCallback());

    EXPECT_TRUE(copy_future.IsReady());
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    auto event_validator = event_report_validator_helper_->CreateValidator();
    event_validator.SetDoneClosure(run_loop.QuitClosure());
    event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

    content::DropData drop_data;
    drop_data.html = u"<html></html>";

    EXPECT_TRUE(IsDragAllowedByPolicy(
        /*source=*/CreateURLClipboardEndpoint(test_url_0()),
        /*drop_data=*/drop_data));

    run_loop.Run();
  }
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       IsSearchWithAllowed_Allowed) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));
  EXPECT_TRUE(IsSearchWithAllowed(contents()));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       IsSearchWithAllowed_Blocked) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "block_rule",
                                   "rule_id": "444",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());

  EXPECT_FALSE(IsSearchWithAllowed(contents()));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       IsSearchWithAllowed_Warned) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_rule",
                                   "rule_id": "333",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  EXPECT_TRUE(IsSearchWithAllowed(contents()));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       IsClipboardCopyAllowedByPolicyForUI_Allowed) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));
  EXPECT_TRUE(IsClipboardCopyAllowedByPolicyForUI(contents()));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       IsClipboardCopyAllowedByPolicyForUI_Blocked) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "block_rule",
                                   "rule_id": "444",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"},
                                 machine_scope());

  EXPECT_FALSE(IsClipboardCopyAllowedByPolicyForUI(contents()));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       IsClipboardCopyAllowedByPolicyForUI_Warned) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_rule",
                                   "rule_id": "333",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  EXPECT_FALSE(IsClipboardCopyAllowedByPolicyForUI(contents()));
}

IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    IsClipboardCopyAllowedByPolicyForUI_ContentAnalysisBlockUntilVerdict) {
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));
  SetupDMToken();
  SetupContentAnalysisToBlockCopy();

  // The copy isn't made until the scan's verdict.
  EXPECT_FALSE(IsClipboardCopyAllowedByPolicyForUI(contents()));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       ShouldAllowSearchWith_Allowed) {
  base::HistogramTester histogram_tester;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.ExpectNoReport();

  base::test::TestFuture<void> callback_future;
  ShouldAllowSearchWith(contents(), 10, callback_future.GetCallback());
  EXPECT_TRUE(callback_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.SearchWith.Verdict",
      data_controls::Rule::Level::kNotSet, 1);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       ShouldAllowSearchWith_WarnedBypassed) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_rule",
                                   "rule_id": "333",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardActionWarn);

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url("about:blank");
  expected_event.set_tab_url("about:blank");
  expected_event.set_source("about:blank");
  expected_event.set_destination("");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(10);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(333);
  triggered_rule.set_rule_name("warn_rule");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  base::test::TestFuture<void> callback_future;
  ShouldAllowSearchWith(contents(), 10, callback_future.GetCallback());

  helper.WaitForDialogToInitialize();
  EXPECT_FALSE(callback_future.IsReady());

  helper.BypassWarning();
  helper.WaitForDialogToClose();

  run_loop.Run();

  EXPECT_TRUE(callback_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.SearchWith.Verdict",
      data_controls::Rule::Level::kWarn, 1);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       ShouldAllowSearchWith_WarnedCanceled) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(content::NavigateToURL(contents(), GURL("about:blank")));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "warn_rule",
                                   "rule_id": "333",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardActionWarn);

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url("about:blank");
  expected_event.set_tab_url("about:blank");
  expected_event.set_source("about:blank");
  expected_event.set_destination("");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(10);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_id(333);
  triggered_rule.set_rule_name("warn_rule");

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  base::test::TestFuture<void> callback_future;
  ShouldAllowSearchWith(contents(), 10, callback_future.GetCallback());

  helper.WaitForDialogToInitialize();
  EXPECT_FALSE(callback_future.IsReady());

  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  run_loop.Run();

  EXPECT_FALSE(callback_future.IsReady());

  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.SearchWith.Verdict",
      data_controls::Rule::Level::kWarn, 1);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarningBypassed) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Wait until the warning creates the Toast.
  while (!toast_controller->IsShowingToast()) {
    base::RunLoop().RunUntilIdle();
  }

  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyWarning);

  enterprise_connectors::CopyWarningDelegateTracker::BypassAndClear(contents());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_EQ(future.Get<1>().text, data.text);

  auto replacement = future.Get<2>();
  EXPECT_FALSE(replacement.has_value());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(data.text);
  }

  // Bypassing successfully overwrites the physical OS clipboard with true data,
  // generating a new OS sequence number that outpaces the tracked placeholder.
  EXPECT_NE(data_controls::GetLastReplacedClipboardData().seqno,
            ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                ui::ClipboardBuffer::kCopyPaste));

  base::test::TestFuture<std::u16string> text_future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      text_future.GetCallback());
  EXPECT_EQ(text_future.Get(), data.text);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarning_BypassRequiresJustification) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "require_justification_tags": ["dlp"],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Wait until the warning creates the Toast.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toast_controller->IsShowingToast(); }));

  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyWarning);

  toasts::ToastView* toast_view = toast_controller->GetToastViewForTesting();
  ASSERT_TRUE(toast_view);
  views::MdTextButton* action_button = toast_view->action_button_for_testing();
  ASSERT_TRUE(action_button);

  DialogObserver dialog_observer;

  // Click the "Copy anyway" button on the toast.
  views::test::ButtonTestApi(action_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  auto* dialog = dialog_observer.WaitForDialog();
  ASSERT_TRUE(dialog);
  views::Widget* dialog_widget = dialog->GetWidget();
  ASSERT_TRUE(dialog_widget);

  // Wait until the toast has finished closing.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toast_controller->IsShowingToast(); }));

  views::Textarea* textarea =
      dialog->GetBypassJustificationTextareaForTesting();
  ASSERT_TRUE(textarea);

  // The justification textarea must be focused to receive keyboard input.
  ASSERT_TRUE(base::test::RunUntil([&]() { return textarea->HasFocus(); }));

  textarea->InsertText(
      u"a",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);

  EXPECT_EQ(textarea->GetText(), u"a");
  ASSERT_TRUE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  dialog->AcceptDialog();

  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<1>().text, data.text);
}

IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    CopyContentAnalysisWarning_NoToastIfBlockUntilVerdictIsUnset) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 0
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(toast_controller->IsShowingToast());
  // The copy didn't wait for the verdict, so nothing waits on the user.
  EXPECT_FALSE(enterprise_connectors::CopyWarningDelegateTracker::GetDelegate(
      contents()));

  EXPECT_TRUE(future.Wait());
}

// Windows that can't show toasts (such as Picture-in-Picture) block a warned
// copy rather than leaving it waiting on a warning the user can't see.
IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    CopyContentAnalysisWarning_BlockedInWindowWithoutToasts) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForPictureInPicture(
          "test_app_name", /*trusted_source=*/false, browser()->GetProfile(),
          /*user_gesture=*/false));
  AddBlankTabAndShow(pip_browser);
  content::WebContents* pip_contents =
      pip_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(pip_contents, url));
  ASSERT_FALSE(ToastController::MaybeGetForWebContents(pip_contents));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url),
      base::BindLambdaForTesting(
          [pip_contents]() { return pip_contents->GetBrowserContext(); }),
      *pip_contents->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get<1>().empty());
  auto replacement = future.Get<2>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
  EXPECT_FALSE(enterprise_connectors::CopyWarningDelegateTracker::GetDelegate(
      pip_contents));
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarning_BypassedInPopup) {
  VerifyCopyWarningBypassedInPopup(/*is_app_popup=*/false);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarning_BypassedInAppPopup) {
  VerifyCopyWarningBypassedInPopup(/*is_app_popup=*/true);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarning_DismissedInPopup) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();
  SetupContentAnalysisToWarnCopy();

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  content::WebContents* popup_contents = OpenPopupAtUrl(url);
  auto* toast_controller =
      ToastController::MaybeGetForWebContents(popup_contents);
  ASSERT_TRUE(toast_controller);

  CopyResultFuture future;
  StartPlainTextCopyFromContents(popup_contents, url, std::u16string(100, 'a'),
                                 future);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toast_controller->IsShowingToast(); }));
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyWarning);

  toast_controller->GetToastWidgetForTesting()->CloseNow();

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get<1>().empty());
  auto replacement = future.Get<2>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
  EXPECT_FALSE(enterprise_connectors::CopyWarningDelegateTracker::GetDelegate(
      popup_contents));
}

IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    CopyContentAnalysisWarning_BypassRequiresJustificationInPopup) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();
  SetupContentAnalysisToWarnCopy(/*require_justification=*/true);

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  content::WebContents* popup_contents = OpenPopupAtUrl(url);
  auto* toast_controller =
      ToastController::MaybeGetForWebContents(popup_contents);
  ASSERT_TRUE(toast_controller);

  const std::u16string text(100, 'a');
  CopyResultFuture future;
  StartPlainTextCopyFromContents(popup_contents, url, text, future);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toast_controller->IsShowingToast(); }));
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyWarning);

  DialogObserver dialog_observer;
  ASSERT_NO_FATAL_FAILURE(ClickToastActionButton(toast_controller));

  auto* dialog = dialog_observer.WaitForDialog();
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toast_controller->IsShowingToast(); }));

  views::Textarea* textarea =
      dialog->GetBypassJustificationTextareaForTesting();
  ASSERT_TRUE(textarea);
  textarea->InsertText(
      u"justification",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ASSERT_TRUE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  dialog->AcceptDialog();

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<1>().text, text);
  EXPECT_FALSE(future.Get<2>().has_value());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisBlocked_ShowsToastInPopup) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();
  SetupContentAnalysisToBlockCopy();

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  content::WebContents* popup_contents = OpenPopupAtUrl(url);
  auto* toast_controller =
      ToastController::MaybeGetForWebContents(popup_contents);
  ASSERT_TRUE(toast_controller);

  CopyResultFuture future;
  StartPlainTextCopyFromContents(popup_contents, url, std::u16string(100, 'a'),
                                 future);

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get<1>().empty());
  auto replacement = future.Get<2>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toast_controller->IsShowingToast(); }));
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyBlocked);
}

// Copying an image scans its bitmap and its `<img>` markup separately. Their
// verdicts should show one toast, whose "Copy anyway" applies to both, and a
// new copy should show it again.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarning_ImageShowsOneToastPerCopy) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  int verdict_count = 0;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindLambdaForTesting([&verdict_count](const std::string&,
                                                      const base::FilePath&) {
            ++verdict_count;
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          }),
          "dm_token"));

  auto source = CreateURLClipboardEndpoint("https://google.com");
  content::ClipboardPasteData html_data;
  html_data.html = std::u16string(100, 'a');
  content::ClipboardPasteData bitmap_data;
  bitmap_data.bitmap.allocN32Pixels(10, 10);
  bitmap_data.bitmap.eraseColor(SK_ColorRED);

  base::HistogramTester histogram_tester;
  for (int copies = 1; copies <= 2; ++copies) {
    base::test::TestFuture<const ui::ClipboardFormatType&,
                           const content::ClipboardPasteData&,
                           std::optional<std::u16string>>
        html_future;
    base::test::TestFuture<const ui::ClipboardFormatType&,
                           const content::ClipboardPasteData&,
                           std::optional<std::u16string>>
        bitmap_future;
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = html_data.size(),
         .format_type = ui::ClipboardFormatType::HtmlType()},
        html_data, html_future.GetCallback());
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = bitmap_data.size(),
         .format_type = ui::ClipboardFormatType::BitmapType()},
        bitmap_data, bitmap_future.GetCallback());
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return verdict_count == 2 * copies; }));
    histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                       ToastId::kEnterpriseCopyWarning, copies);

    enterprise_connectors::CopyWarningDelegateTracker::BypassAndClear(
        contents());
    EXPECT_FALSE(html_future.Get<2>().has_value());
    EXPECT_FALSE(bitmap_future.Get<2>().has_value());
  }
}

// The bitmap's verdict can come in after the user answered the warning shown
// for the image's markup. It should get the same answer instead of showing a
// second warning.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       CopyContentAnalysisWarning_ImageLateVerdictGetsAnswer) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  base::OnceClosure release_bitmap_verdict;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &HoldBitmapVerdictDelegate::Create,
          base::Unretained(&release_bitmap_verdict),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          })));

  auto source = CreateURLClipboardEndpoint("https://google.com");
  content::ClipboardPasteData html_data;
  html_data.html = std::u16string(100, 'a');
  content::ClipboardPasteData bitmap_data;
  bitmap_data.bitmap.allocN32Pixels(10, 10);
  bitmap_data.bitmap.eraseColor(SK_ColorRED);
  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  for (bool copy_anyway : {true, false}) {
    base::test::TestFuture<const ui::ClipboardFormatType&,
                           const content::ClipboardPasteData&,
                           std::optional<std::u16string>>
        bitmap_future;
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = html_data.size(),
         .format_type = ui::ClipboardFormatType::HtmlType()},
        html_data, base::DoNothing());
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = bitmap_data.size(),
         .format_type = ui::ClipboardFormatType::BitmapType()},
        bitmap_data, bitmap_future.GetCallback());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return toast_controller->GetCurrentToastId() ==
                 ToastId::kEnterpriseCopyWarning &&
             !release_bitmap_verdict.is_null();
    }));

    if (copy_anyway) {
      views::test::ButtonTestApi(toast_controller->GetToastViewForTesting()
                                     ->action_button_for_testing())
          .NotifyDefaultMouseClick();
    } else {
      toast_controller->GetToastWidgetForTesting()->CloseNow();
    }
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !toast_controller->IsShowingToast(); }));

    std::exchange(release_bitmap_verdict, {}).Run();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return bitmap_future.IsReady() || toast_controller->IsShowingToast();
    }));
    EXPECT_NE(toast_controller->GetCurrentToastId(),
              ToastId::kEnterpriseCopyWarning);
    ASSERT_TRUE(bitmap_future.IsReady());
    if (copy_anyway) {
      EXPECT_FALSE(bitmap_future.Get<2>().has_value());
    } else {
      EXPECT_EQ(bitmap_future.Get<2>(),
                l10n_util::GetStringUTF16(
                    IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
    }
  }
}

// The bitmap's verdict can also come in while the user writes the
// justification for "Copy anyway". It should wait for the dialog's answer
// instead of showing a second warning.
IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    CopyContentAnalysisWarning_ImageLateVerdictFollowsJustification) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "require_justification_tags": ["dlp"],
          "block_until_verdict": 1
        })",
      machine_scope());
  base::OnceClosure release_bitmap_verdict;
  int verdict_count = 0;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &HoldBitmapVerdictDelegate::Create,
          base::Unretained(&release_bitmap_verdict),
          base::BindLambdaForTesting([&verdict_count](const std::string&,
                                                      const base::FilePath&) {
            ++verdict_count;
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::WARN);
          })));

  auto source = CreateURLClipboardEndpoint("https://google.com");
  content::ClipboardPasteData html_data;
  html_data.html = std::u16string(100, 'a');
  content::ClipboardPasteData bitmap_data;
  bitmap_data.bitmap.allocN32Pixels(10, 10);
  bitmap_data.bitmap.eraseColor(SK_ColorRED);
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      html_future;
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      bitmap_future;
  IsClipboardCopyAllowedByPolicy(
      source,
      {.size = html_data.size(),
       .format_type = ui::ClipboardFormatType::HtmlType()},
      html_data, html_future.GetCallback());
  IsClipboardCopyAllowedByPolicy(
      source,
      {.size = bitmap_data.size(),
       .format_type = ui::ClipboardFormatType::BitmapType()},
      bitmap_data, bitmap_future.GetCallback());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return toast_controller->IsShowingToast() &&
           !release_bitmap_verdict.is_null();
  }));

  DialogObserver dialog_observer;
  views::test::ButtonTestApi(
      toast_controller->GetToastViewForTesting()->action_button_for_testing())
      .NotifyDefaultMouseClick();
  auto* dialog = dialog_observer.WaitForDialog();
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toast_controller->IsShowingToast(); }));

  std::move(release_bitmap_verdict).Run();
  ASSERT_TRUE(base::test::RunUntil([&]() { return verdict_count == 2; }));
  EXPECT_FALSE(toast_controller->IsShowingToast());
  EXPECT_FALSE(bitmap_future.IsReady());

  views::Textarea* textarea =
      dialog->GetBypassJustificationTextareaForTesting();
  ASSERT_TRUE(textarea);
  ASSERT_TRUE(base::test::RunUntil([&]() { return textarea->HasFocus(); }));
  textarea->InsertText(
      u"a",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  dialog->AcceptDialog();

  ASSERT_TRUE(html_future.Wait());
  ASSERT_TRUE(bitmap_future.IsReady());
  EXPECT_FALSE(html_future.Get<2>().has_value());
  EXPECT_FALSE(bitmap_future.Get<2>().has_value());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisBlocked) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(replacement.value_or(u""));
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisBlocked_Bitmap) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  bitmap.eraseColor(SK_ColorRED);

  ui::ClipboardMetadata metadata = {
      .size = bitmap.computeByteSize(),
      .format_type = ui::ClipboardFormatType::BitmapType(),
  };
  content::ClipboardPasteData data;
  data.bitmap = bitmap;

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(replacement.value_or(u""));
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisBlocked_Png) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  std::vector<uint8_t> png = {1, 2, 3, 4};
  ui::ClipboardMetadata metadata = {
      .size = png.size(),
      .format_type = ui::ClipboardFormatType::PngType(),
  };
  content::ClipboardPasteData data;
  data.png = png;

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(replacement.value_or(u""));
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisBlocked_Svg) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  content::ClipboardPasteData data;
  data.svg = u"<svg></svg>";
  ui::ClipboardMetadata metadata = {
      .size = data.size(),
      .format_type = ui::ClipboardFormatType::SvgType(),
  };

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(replacement.value_or(u""));
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Paste_ContentAnalysisBlocked_Svg) {
  SetupDMToken();
  SetupContentAnalysisToBlock();

  DialogObserver dialog_observer;
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint("https://google.com");
  content::ClipboardPasteData data;
  data.svg = u"<svg></svg>";
  ui::ClipboardMetadata metadata = {
      .size = data.size(),
      .format_type = ui::ClipboardFormatType::SvgType(),
  };
  PasteIfAllowedByPolicy(source, destination, metadata, std::move(data),
                         future.GetCallback());

  auto* dialog = dialog_observer.WaitForDialog();
  ASSERT_TRUE(dialog);
  EXPECT_FALSE(future.Get());
  dialog->CancelDialog();
}

IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    Copy_ContentAnalysisBlocked_NoToastIfBlockUntilVerdictIsUnset) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 0
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(toast_controller->IsShowingToast());

  EXPECT_TRUE(future.Wait());
}

// A scan that can't complete under a fail-closed policy refuses the copy like
// a block verdict, but tells the user the scan failed instead of blaming the
// content.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisFailClosed) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1,
          "default_action": "block"
        })",
      machine_scope());
  // The status callback is irrelevant here: the upload itself fails, so the
  // fail-closed setting decides the verdict.
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));
  enterprise_connectors::test::FakeContentAnalysisDelegate::SetResponseResult(
      enterprise_connectors::ScanRequestUploadResult::kUploadFailure);
  base::ScopedClosureRunner reset_response_result(base::BindOnce([] {
    enterprise_connectors::test::FakeContentAnalysisDelegate::SetResponseResult(
        enterprise_connectors::ScanRequestUploadResult::kSuccess);
  }));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());
  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toast_controller->IsShowingToast(); }));
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyFailClosed);

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*replacement);
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

// Copy verdicts are surfaced through toasts only: the content analysis dialog
// used by the other access points is never involved.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisBlocked_ShowsToastNotDialog) {
  SetupDMToken();
  SetupContentAnalysisToBlockCopy();
  enterprise_connectors::test::FakeContentAnalysisDelegate::
      ResetStaticDialogFlagsAndTotalRequestsCount();

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_TRUE(future.Get<1>().empty());
  EXPECT_TRUE(future.Get<2>().has_value());

  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toast_controller->IsShowingToast(); }));
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseCopyBlocked);

  EXPECT_TRUE(enterprise_connectors::test::FakeContentAnalysisDelegate::
                  WasToastShown());
  EXPECT_FALSE(enterprise_connectors::test::FakeContentAnalysisDelegate::
                   WasDialogShown());
  EXPECT_FALSE(enterprise_connectors::test::FakeContentAnalysisDelegate::
                   WasDialogCanceled());
}

// Paste verdicts keep using the content analysis dialog and never show one of
// the copy toasts.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Paste_ContentAnalysisBlocked_ShowsDialogNotToast) {
  SetupDMToken();
  SetupContentAnalysisToBlock();
  enterprise_connectors::test::FakeContentAnalysisDelegate::
      ResetStaticDialogFlagsAndTotalRequestsCount();

  DialogObserver dialog_observer;
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto destination = CreateURLClipboardEndpoint("https://google.com");
  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData(std::string(100, 'a'), "", {}),
                         future.GetCallback());

  auto* dialog = dialog_observer.WaitForDialog();
  ASSERT_TRUE(dialog);
  EXPECT_FALSE(future.Get());
  ASSERT_TRUE(base::test::RunUntil([]() {
    return enterprise_connectors::test::FakeContentAnalysisDelegate::
        WasDialogShown();
  }));

  EXPECT_FALSE(enterprise_connectors::test::FakeContentAnalysisDelegate::
                   WasToastShown());
  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_FALSE(toast_controller->IsShowingToast());

  dialog->CancelDialog();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisKeptInManagedChrome) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::KEEP_IN_MANAGED_CHROME);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_TRUE(future.Get<1>().empty());

  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(replacement.value_or(u""));
  }

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            ExpectedContentAnalysisKeptLevel());
  // Pastes in managed Chrome get the kept text, so its type is reported.
  EXPECT_THAT(content::GetContentClientForTesting()
                  ->browser()
                  ->GetClipboardTypesIfPolicyApplied(
                      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                          ui::ClipboardBuffer::kCopyPaste)),
              testing::Optional(testing::ElementsAre(u"text/plain")));
}

// A copy kept in managed Chrome can be pasted in another profile of the browser
// when the policy applies to the whole browser, but not when it only applies to
// the profile the copy was made from, as other profiles are then outside of the
// managed boundary.
//
// ChromeOS requires extra boilerplate to run this test, and since copy-pasting
// between profiles on ChromeOS isn't a meaningful test it is simply omitted
// from running this.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Paste_ContentAnalysisKeptInManagedChrome_OtherProfile) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::KEEP_IN_MANAGED_CHROME);
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  const std::u16string kCopiedText(100, 'a');
  content::ClipboardPasteData data;
  data.text = kCopiedText;

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      copy_future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(
      source,
      {.size = 100, .format_type = ui::ClipboardFormatType::PlainTextType()},
      data, copy_future.GetCallback());

  auto replacement = copy_future.Get<2>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(
      *replacement,
      l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE));

  // Put the replacement in the OS clipboard as the clipboard host would, which
  // ties the kept data to the resulting sequence number.
  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*replacement);
  }
  ASSERT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            ExpectedContentAnalysisKeptLevel());

  // Paste in a tab of another profile.
  Profile* other_profile = CreateAdditionalProfile();
  std::unique_ptr<content::WebContents> other_profile_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(other_profile));
  auto destination = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(GURL("https://destination.com")),
      base::BindLambdaForTesting([other_profile]() -> content::BrowserContext* {
        return other_profile;
      }),
      *other_profile_contents->GetPrimaryMainFrame());
  ui::ClipboardMetadata paste_metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
      .seqno = data_controls::GetLastReplacedClipboardData().seqno,
  };
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, paste_metadata));

  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      paste_future;
  PasteIfAllowedByPolicy(source, destination, paste_metadata,
                         MakeClipboardPasteData("placeholder", "", {}),
                         paste_future.GetCallback());
  auto paste_data = paste_future.Get();
  ASSERT_TRUE(paste_data);
  if (machine_scope()) {
    EXPECT_EQ(paste_data->text, kCopiedText);
  } else {
    EXPECT_EQ(paste_data->text, u"placeholder");
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Fixture for copies made of several formats that get different verdicts: the
// markup of a copy is kept in managed Chrome while its text or its bitmap is
// blocked. Each format is scanned by its own delegate and the fake answers in
// request order.
class DataControlsClipboardUtilsMixedVerdictsBrowserTest
    : public DataControlsClipboardUtilsBrowserTest {
 public:
  static constexpr std::string_view kBlockedText = "blocked text";
  static constexpr std::string_view kKeptHtml = "<b>kept html</b>";
  // The markup copied alongside the bitmap when an image is copied.
  static constexpr std::string_view kKeptImageMarkup =
      "<img src=\"https://example.com/kept.png\">";

  void SetUpMixedVerdicts() {
    SetupDMToken();
    // `minimum_data_size` is lowered so that the short payloads below are
    // scanned instead of being let through unscanned.
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::DATA_COPIED,
        R"(
          {
            "service_provider": "google",
            "enable": [
              {
                "url_list": ["*"],
                "tags": ["dlp"]
              }
            ],
            "block_until_verdict": 1,
            "minimum_data_size": 1
          })",
        machine_scope());
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            base::DoNothing(),
            base::BindRepeating([](const std::string& contents,
                                   const base::FilePath&) {
              // An image request carries the encoded bitmap, so like the text
              // it doesn't match either markup and gets blocked.
              bool kept = contents == kKeptHtml || contents == kKeptImageMarkup;
              return enterprise_connectors::test::FakeContentAnalysisDelegate::
                  DlpResponse(
                      enterprise_connectors::ContentAnalysisResponse::Result::
                          SUCCESS,
                      "dlp",
                      kept ? enterprise_connectors::TriggeredRule::
                                 KEEP_IN_MANAGED_CHROME
                           : enterprise_connectors::TriggeredRule::BLOCK);
            }),
            "dm_token"));

    ASSERT_TRUE(embedded_test_server()->Start());
    url_ = embedded_test_server()->GetURL("/empty.html");
    ASSERT_TRUE(content::NavigateToURL(contents(), url_));

    data_controls::GetLastReplacedClipboardData() = {};
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  }

  content::ClipboardEndpoint source() {
    return content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(url_), base::BindLambdaForTesting([this]() {
          return contents()->GetBrowserContext();
        }),
        *contents()->GetPrimaryMainFrame());
  }

  using CopyFuture = base::test::TestFuture<const ui::ClipboardFormatType&,
                                            const content::ClipboardPasteData&,
                                            std::optional<std::u16string>>;

  void CopyBlockedText(CopyFuture& future) {
    content::ClipboardPasteData data;
    data.text = base::UTF8ToUTF16(kBlockedText);
    IsClipboardCopyAllowedByPolicy(
        source(),
        {.size = data.text.size(),
         .format_type = ui::ClipboardFormatType::PlainTextType()},
        data, future.GetCallback());
  }

  void CopyKeptHtml(CopyFuture& future) { CopyHtml(kKeptHtml, future); }

  void CopyKeptImageMarkup(CopyFuture& future) {
    CopyHtml(kKeptImageMarkup, future);
  }

  void CopyBlockedBitmap(CopyFuture& future) {
    content::ClipboardPasteData data;
    data.bitmap.allocN32Pixels(10, 10);
    data.bitmap.eraseColor(SK_ColorRED);
    IsClipboardCopyAllowedByPolicy(
        source(),
        {.size = data.bitmap.computeByteSize(),
         .format_type = ui::ClipboardFormatType::BitmapType()},
        data, future.GetCallback());
  }

  static std::u16string BlockedMessage() {
    return l10n_util::GetStringUTF16(
        IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE);
  }

  static std::u16string KeptInManagedChromeMessage() {
    return l10n_util::GetStringUTF16(
        IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE);
  }

 private:
  void CopyHtml(std::string_view html, CopyFuture& future) {
    content::ClipboardPasteData data;
    data.html = base::UTF8ToUTF16(html);
    IsClipboardCopyAllowedByPolicy(
        source(),
        {.size = data.html.size(),
         .format_type = ui::ClipboardFormatType::HtmlType()},
        data, future.GetCallback());
  }

  GURL url_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DataControlsClipboardUtilsMixedVerdictsBrowserTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

// The block verdict comes back first: the later kept-in-managed-Chrome verdict
// must not downgrade the message written to the OS clipboard.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsMixedVerdictsBrowserTest,
                       BlockedThenKeptInManagedChrome) {
  SetUpMixedVerdicts();

  CopyFuture text_future;
  CopyFuture html_future;
  CopyBlockedText(text_future);
  CopyKeptHtml(html_future);

  EXPECT_TRUE(text_future.Get<1>().empty());
  EXPECT_EQ(text_future.Get<2>(), BlockedMessage());

  // On its own the HTML verdict would only keep the content in managed Chrome,
  // but the copy as a whole is blocked, so the last message written to the
  // clipboard has to say so too.
  EXPECT_TRUE(html_future.Get<1>().empty());
  EXPECT_EQ(html_future.Get<2>(), BlockedMessage());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*html_future.Get<2>());
  }
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

// Copying an image scans its bitmap and its `<img>` markup separately. The
// block verdict for the bitmap comes back first: the later
// kept-in-managed-Chrome verdict for the markup must not downgrade the message
// written to the OS clipboard.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsMixedVerdictsBrowserTest,
                       ImageBitmapBlockedThenMarkupKeptInManagedChrome) {
  SetUpMixedVerdicts();

  CopyFuture bitmap_future;
  CopyFuture markup_future;
  CopyBlockedBitmap(bitmap_future);
  CopyKeptImageMarkup(markup_future);

  EXPECT_TRUE(bitmap_future.Get<1>().empty());
  EXPECT_EQ(bitmap_future.Get<2>(), BlockedMessage());

  EXPECT_TRUE(markup_future.Get<1>().empty());
  EXPECT_EQ(markup_future.Get<2>(), BlockedMessage());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*markup_future.Get<2>());
  }
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

// Same image copy, with the kept-in-managed-Chrome verdict for the markup
// coming back first: the later block verdict for the bitmap escalates both the
// message and the restriction level.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsMixedVerdictsBrowserTest,
                       ImageMarkupKeptInManagedChromeThenBitmapBlocked) {
  SetUpMixedVerdicts();

  CopyFuture markup_future;
  CopyFuture bitmap_future;
  CopyKeptImageMarkup(markup_future);
  CopyBlockedBitmap(bitmap_future);

  EXPECT_TRUE(markup_future.Get<1>().empty());
  EXPECT_EQ(markup_future.Get<2>(), KeptInManagedChromeMessage());

  EXPECT_TRUE(bitmap_future.Get<1>().empty());
  EXPECT_EQ(bitmap_future.Get<2>(), BlockedMessage());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*bitmap_future.Get<2>());
  }
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

// The kept-in-managed-Chrome verdict comes back first: the later block verdict
// escalates both the message and the restriction level.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsMixedVerdictsBrowserTest,
                       KeptInManagedChromeThenBlocked) {
  SetUpMixedVerdicts();

  CopyFuture html_future;
  CopyFuture text_future;
  CopyKeptHtml(html_future);
  CopyBlockedText(text_future);

  EXPECT_TRUE(html_future.Get<1>().empty());
  EXPECT_EQ(html_future.Get<2>(), KeptInManagedChromeMessage());

  EXPECT_TRUE(text_future.Get<1>().empty());
  EXPECT_EQ(text_future.Get<2>(), BlockedMessage());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(*text_future.Get<2>());
  }
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

// Fixture for copies that a Data Controls rule keeps in managed Chrome (the OS
// clipboard gets a replacement message) while a copy content analysis policy
// also applies. The scan must still run, and its verdict is combined with the
// Data Controls replacement.
class DataControlsReplacementWithContentAnalysisBrowserTest
    : public DataControlsClipboardUtilsBrowserTest {
 public:
  static constexpr std::u16string_view kText = u"sensitive text";

  // Sets up the OS clipboard block rule and a connector whose scans end with
  // `action`. REPORT_ONLY stands for a scan that allows the copy.
  void SetUpPolicies(enterprise_connectors::TriggeredRule::Action action) {
    SetupDMToken();
    data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                     "name": "block_os_clipboard",
                                     "rule_id": "121",
                                     "sources": {
                                       "urls": ["*"]
                                     },
                                     "destinations": {
                                       "os_clipboard": true
                                     },
                                     "restrictions": [
                                       {"class": "CLIPBOARD", "level": "BLOCK"}
                                     ]
                                   })"},
                                   machine_scope());
    // `minimum_data_size` is lowered so that the short payload below is
    // scanned instead of being let through unscanned.
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::DATA_COPIED,
        R"(
          {
            "service_provider": "google",
            "enable": [
              {
                "url_list": ["*"],
                "tags": ["dlp"]
              }
            ],
            "block_until_verdict": 1,
            "minimum_data_size": 1
          })",
        machine_scope());
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            base::DoNothing(),
            base::BindRepeating(
                [](enterprise_connectors::TriggeredRule::Action action,
                   const std::string&, const base::FilePath&) {
                  return enterprise_connectors::test::
                      FakeContentAnalysisDelegate::DlpResponse(
                          enterprise_connectors::ContentAnalysisResponse::
                              Result::SUCCESS,
                          "dlp", action);
                },
                action),
            "dm_token"));
    enterprise_connectors::test::FakeContentAnalysisDelegate::
        ResetStaticDialogFlagsAndTotalRequestsCount();

    ASSERT_TRUE(embedded_test_server()->Start());
    url_ = embedded_test_server()->GetURL("/empty.html");
    ASSERT_TRUE(content::NavigateToURL(contents(), url_));

    data_controls::GetLastReplacedClipboardData() = {};
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  }

  using CopyFuture = base::test::TestFuture<const ui::ClipboardFormatType&,
                                            const content::ClipboardPasteData&,
                                            std::optional<std::u16string>>;

  void Copy(CopyFuture& future) {
    auto source = content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(url_), base::BindLambdaForTesting([this]() {
          return contents()->GetBrowserContext();
        }),
        *contents()->GetPrimaryMainFrame());
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = kText.size(),
         .format_type = ui::ClipboardFormatType::PlainTextType()},
        CopiedData(), future.GetCallback());
  }

  static content::ClipboardPasteData CopiedData() {
    content::ClipboardPasteData data;
    data.text = kText;
    return data;
  }

  static int ScanCount() {
    return enterprise_connectors::test::FakeContentAnalysisDelegate::
        GetTotalAnalysisRequestsCount();
  }

  // Writes `replacement` to the clipboard like the browser would and returns
  // the restriction level recorded for it.
  static data_controls::CopyRestrictionLevel CommitReplacement(
      const std::u16string& replacement) {
    {
      ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
      scw.WriteText(replacement);
    }
    return data_controls::GetLastReplacedClipboardData().restriction_level;
  }

 private:
  GURL url_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DataControlsReplacementWithContentAnalysisBrowserTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

// The scan allows the copy: the Data Controls replacement still applies, so
// the OS clipboard gets its message and the data stays usable inside Chrome.
IN_PROC_BROWSER_TEST_P(DataControlsReplacementWithContentAnalysisBrowserTest,
                       ScanAllowed) {
  SetUpPolicies(enterprise_connectors::TriggeredRule::REPORT_ONLY);

  CopyFuture future;
  Copy(future);

  EXPECT_EQ(future.Get<1>().text, kText);
  ASSERT_TRUE(future.Get<2>().has_value());
  EXPECT_EQ(*future.Get<2>(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));
  EXPECT_EQ(ScanCount(), 1);
  EXPECT_EQ(CommitReplacement(*future.Get<2>()),
            ExpectedDataControlsKeptLevel());
}

// The scan blocks the copy: that is more restrictive than keeping the data in
// managed Chrome, so the data is dropped and the block message wins.
IN_PROC_BROWSER_TEST_P(DataControlsReplacementWithContentAnalysisBrowserTest,
                       ScanBlocked) {
  SetUpPolicies(enterprise_connectors::TriggeredRule::BLOCK);

  CopyFuture future;
  Copy(future);

  EXPECT_TRUE(future.Get<1>().empty());
  ASSERT_TRUE(future.Get<2>().has_value());
  EXPECT_EQ(*future.Get<2>(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
  EXPECT_EQ(ScanCount(), 1);
  EXPECT_EQ(CommitReplacement(*future.Get<2>()),
            data_controls::CopyRestrictionLevel::kBlocked);
}

// Both policies keep the data in managed Chrome: the scan's own message is
// used and the data stays usable inside Chrome, within the boundary the scan's
// policy manages.
IN_PROC_BROWSER_TEST_P(DataControlsReplacementWithContentAnalysisBrowserTest,
                       ScanKeptInManagedChrome) {
  SetUpPolicies(enterprise_connectors::TriggeredRule::KEEP_IN_MANAGED_CHROME);

  CopyFuture future;
  Copy(future);

  EXPECT_TRUE(future.Get<1>().empty());
  ASSERT_TRUE(future.Get<2>().has_value());
  EXPECT_EQ(
      *future.Get<2>(),
      l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE));
  EXPECT_EQ(ScanCount(), 1);
  EXPECT_EQ(CommitReplacement(*future.Get<2>()),
            ExpectedContentAnalysisKeptLevel());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisAllowed) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  auto source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(url), base::BindLambdaForTesting([this]() {
        return contents()->GetBrowserContext();
      }),
      *contents()->GetPrimaryMainFrame());

  ui::ClipboardMetadata metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };
  content::ClipboardPasteData data;
  data.text = std::u16string(100, 'a');

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  data_controls::GetLastReplacedClipboardData() = {};
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  IsClipboardCopyAllowedByPolicy(source, metadata, data, future.GetCallback());

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_EQ(future.Get<0>().GetName(), metadata.format_type.GetName());

  EXPECT_EQ(future.Get<1>().text, data.text);

  auto replacement = future.Get<2>();
  EXPECT_FALSE(replacement.has_value());
}

// Same as CopyContentAnalysisWarning_ImageShowsOneToastPerCopy, for allowed
// copies. The first one shows the audit toast, and later ones "Image copied".
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysisAllowed_ImageShowsOneToastPerCopy) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  int verdict_count = 0;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindLambdaForTesting(
              [&verdict_count](const std::string&, const base::FilePath&) {
                ++verdict_count;
                return enterprise_connectors::test::
                    FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
              }),
          "dm_token"));

  auto source = CreateURLClipboardEndpoint("https://google.com");
  content::ClipboardPasteData html_data;
  html_data.html = std::u16string(100, 'a');
  content::ClipboardPasteData bitmap_data;
  bitmap_data.bitmap.allocN32Pixels(10, 10);
  bitmap_data.bitmap.eraseColor(SK_ColorRED);

  base::HistogramTester histogram_tester;
  for (int copies = 1; copies <= 3; ++copies) {
    // The markup's verdict usually comes first, as images take longer to scan.
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = html_data.size(),
         .format_type = ui::ClipboardFormatType::HtmlType()},
        html_data, base::DoNothing());
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = bitmap_data.size(),
         .format_type = ui::ClipboardFormatType::BitmapType()},
        bitmap_data, base::DoNothing());
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return verdict_count == 2 * copies; }));
    histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                       ToastId::kEnterpriseCopyAudit, 1);
    histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                       ToastId::kImageCopied, copies - 1);
  }
}

// Same as Copy_ContentAnalysisAllowed_ImageShowsOneToastPerCopy, for video
// frames. Later ones show "Video frame copied", also after "Copy anyway".
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_ContentAnalysis_VideoFrameShowsOneToastPerCopy) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());
  int verdict_count = 0;
  bool warn = false;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindLambdaForTesting([&verdict_count, &warn](
                                         const std::string&,
                                         const base::FilePath&) {
            ++verdict_count;
            if (warn) {
              return enterprise_connectors::test::FakeContentAnalysisDelegate::
                  DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                  Result::SUCCESS,
                              "dlp",
                              enterprise_connectors::ContentAnalysisResponse::
                                  Result::TriggeredRule::WARN);
            }
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));

  auto source = CreateURLClipboardEndpoint("https://google.com");
  content::ClipboardPasteData bitmap_data;
  bitmap_data.bitmap.allocN32Pixels(10, 10);
  bitmap_data.bitmap.eraseColor(SK_ColorRED);

  base::HistogramTester histogram_tester;
  for (int copies = 1; copies <= 3; ++copies) {
    // The last copy gets a warning, and the user clicks "Copy anyway".
    warn = copies == 3;
    ClipboardToastTracker::GetForProfile(browser()->GetProfile())
        ->MarkVideoFrameCopy(contents()->GetPrimaryMainFrame()->GetGlobalId());
    IsClipboardCopyAllowedByPolicy(
        source,
        {.size = bitmap_data.size(),
         .format_type = ui::ClipboardFormatType::BitmapType()},
        bitmap_data, base::DoNothing());
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return verdict_count == copies; }));
    if (warn) {
      enterprise_connectors::CopyWarningDelegateTracker::BypassAndClear(
          contents());
    }
    histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                       ToastId::kEnterpriseCopyAudit, 1);
    histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                       ToastId::kVideoFrameCopied, copies - 1);
  }
}

IN_PROC_BROWSER_TEST_P(
    DataControlsClipboardUtilsBrowserTest,
    PasteFromGeminiIfAllowedByPolicy_ContentAnalysisBlocked) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();
  SetupContentAnalysisToBlock();

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  base::test::TestFuture<bool> future;
  base::HistogramTester histogram_tester;
  PasteFromGeminiIfAllowedByPolicy(contents()->GetPrimaryMainFrame(),
                                   std::string(1000, 'a'),
                                   future.GetCallback());

  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.GlicPaste.Verdict",
      data_controls::Rule::Level::kNotSet, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.DataControls.GlicPaste.EvaluationLatency", 1);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteFromGeminiIfAllowedByPolicy_WarnedThenBlocked) {
  active_user_test_mixin_->SetFakeCookieValue();
  SetupDMToken();
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();

  event_validator.SetDoneClosure(run_loop.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url(url.spec());
  expected_event.set_tab_url(url.spec());
  expected_event.set_source("GEMINI");
  expected_event.set_destination(url.spec());
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(1000);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("");
  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
        "restrictions": [
          {"class": "CLIPBOARD", "level": "WARN"}
        ],
        "sources": {
          "gemini_in_chrome": true
        }
      })"},
                                 machine_scope());

  SetupContentAnalysisToBlock();

  data_controls::DesktopDataControlsDialogTestHelper dialog_helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::test::TestFuture<bool> future;
  PasteFromGeminiIfAllowedByPolicy(contents()->GetPrimaryMainFrame(),
                                   std::string(1000, 'a'),
                                   future.GetCallback());

  dialog_helper.WaitForDialogToInitialize();
  run_loop.Run();

  base::RunLoop run_loop_bypass;
  event_validator = event_report_validator_helper_->CreateValidator();

  event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event_bypass;
  expected_event_bypass.set_url(url.spec());
  expected_event_bypass.set_tab_url(url.spec());
  expected_event_bypass.set_source("GEMINI");
  expected_event_bypass.set_destination(url.spec());
  expected_event_bypass.set_content_type("text/plain");
  expected_event_bypass.set_content_size(1000);
  expected_event_bypass.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_event_bypass.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule_bypass;
  triggered_rule_bypass.set_rule_name("");
  *expected_event_bypass.add_triggered_rule_info() = triggered_rule_bypass;
  expected_event_bypass.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event_bypass.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event_bypass));

  dialog_helper.BypassWarning();
  dialog_helper.WaitForDialogToClose();

  EXPECT_FALSE(future.Get());
  run_loop_bypass.Run();
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteFromGeminiIfAllowedByPolicy_DataControlsBlocked) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();

  event_validator.SetDoneClosure(run_loop.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url(url.spec());
  expected_event.set_tab_url(url.spec());
  expected_event.set_source("GEMINI");
  expected_event.set_destination(url.spec());
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(1000);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("");
  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ],
        "sources": {
          "gemini_in_chrome": true
        }
      })"},
                                 machine_scope());

  base::test::TestFuture<bool> future;
  base::HistogramTester histogram_tester;
  PasteFromGeminiIfAllowedByPolicy(contents()->GetPrimaryMainFrame(),
                                   std::string(1000, 'a'),
                                   future.GetCallback());

  EXPECT_FALSE(future.Get());
  run_loop.Run();
  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.GlicPaste.Verdict",
      data_controls::Rule::Level::kBlock, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.DataControls.GlicPaste.EvaluationLatency", 1);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       PasteFromGeminiIfAllowedByPolicy_DataControlsWarned) {
  active_user_test_mixin_->SetFakeCookieValue();

  SetupDMToken();

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(content::NavigateToURL(contents(), url));

  base::RunLoop run_loop;
  auto event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url(url.spec());
  expected_event.set_tab_url(url.spec());
  expected_event.set_source("GEMINI");
  expected_event.set_destination(url.spec());
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(1000);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("");
  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
        "restrictions": [
          {"class": "CLIPBOARD", "level": "WARN"}
        ],
        "sources": {
          "gemini_in_chrome": true
        }
      })"},
                                 machine_scope());

  data_controls::DesktopDataControlsDialogTestHelper dialog_helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteWarn);

  base::test::TestFuture<bool> future;
  base::HistogramTester histogram_tester;
  PasteFromGeminiIfAllowedByPolicy(contents()->GetPrimaryMainFrame(),
                                   std::string(1000, 'a'),
                                   future.GetCallback());

  dialog_helper.WaitForDialogToInitialize();
  run_loop.Run();
  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.GlicPaste.Verdict",
      data_controls::Rule::Level::kWarn, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.DataControls.GlicPaste.EvaluationLatency", 1);

  base::RunLoop run_loop_bypass;
  event_validator = event_report_validator_helper_->CreateValidator();
  event_validator.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event_bypass;
  expected_event_bypass.set_url(url.spec());
  expected_event_bypass.set_tab_url(url.spec());
  expected_event_bypass.set_source("GEMINI");
  expected_event_bypass.set_destination(url.spec());
  expected_event_bypass.set_content_type("text/plain");
  expected_event_bypass.set_content_size(1000);
  expected_event_bypass.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_event_bypass.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);

  ::chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule_bypass;
  triggered_rule_bypass.set_rule_name("");
  *expected_event_bypass.add_triggered_rule_info() = triggered_rule_bypass;
  expected_event_bypass.set_profile_identifier(
      browser()->GetProfile()->GetPath().AsUTF8Unsafe());
  expected_event_bypass.set_profile_user_name(kUserName);

  event_validator.ExpectSensitiveDataEvent(std::move(expected_event_bypass));

  dialog_helper.BypassWarning();
  dialog_helper.WaitForDialogToClose();

  EXPECT_TRUE(future.Get());
  run_loop_bypass.Run();
}

class ClipboardEnterpriseMessageObserver : public ui::ClipboardObserver {
 public:
  ClipboardEnterpriseMessageObserver(const std::u16string& expected_text,
                                     base::OnceClosure callback)
      : expected_text_(expected_text), callback_(std::move(callback)) {
    ui::ClipboardMonitor::GetInstance()->AddObserver(this);
  }
  ~ClipboardEnterpriseMessageObserver() override {
    ui::ClipboardMonitor::GetInstance()->RemoveObserver(this);
  }

  void OnClipboardDataChanged() override {
    if (ui::clipboard_test_util::ReadText(ui::Clipboard::GetForCurrentThread(),
                                          ui::ClipboardBuffer::kCopyPaste,
                                          /*data_dst=*/nullptr) ==
        expected_text_) {
      if (callback_) {
        std::move(callback_).Run();
      }
    }
  }

 private:
  std::u16string expected_text_;
  base::OnceClosure callback_;
};

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_SafebrowsingAndContentAnalysis_Blocked) {
  SetupDMToken();
  SetupContentAnalysisToBlockCopy();

  // Enable Safe Browsing Enhanced Protection to ensure it would normally fire.
  safe_browsing::SetSafeBrowsingState(
      browser()->GetProfile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::PermissionController* permission_controller =
      browser()->GetProfile()->GetPermissionController();
  url::Origin origin = url::Origin::Create(url);
  content::SetPermissionControllerOverride(
      permission_controller, origin, origin,
      blink::PermissionType::CLIPBOARD_READ_WRITE,
      blink::mojom::PermissionStatus::GRANTED);

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  // Create a waiter to wait for the clipboard to be successfully written with
  // the OS-level replacement string.
  base::test::TestFuture<void> future;
  ClipboardEnterpriseMessageObserver waiter(
      l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE),
      future.GetCallback());
  base::HistogramTester histogram_tester;

  // We write generic "sensitive data" because ContentAnalysisFake returns a
  // strict BLOCK verdict for everything.
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      "document.body.innerText = 'a'.repeat(100);"
      "let range = document.createRange();"
      "range.selectNodeContents(document.body);"
      "let selection = window.getSelection();"
      "selection.removeAllRanges();"
      "selection.addRange(range);"));

  web_contents->Copy();

  // Wait for OS clipboard write
  EXPECT_TRUE(future.Wait());

  EXPECT_GT(enterprise_connectors::test::FakeContentAnalysisDelegate::
                GetTotalAnalysisRequestsCount(),
            0);

  EXPECT_EQ(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/nullptr),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));

  // Assert that Safe Browsing was completely skipped and did not mistakenly
  // process the "Blocked" warning string natively.
  histogram_tester.ExpectTotalCount(
      "SBClientPhishing.ClipboardCopyApi.PayloadLength", 0);
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Copy_SafebrowsingAndContentAnalysis_Allowed) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })",
      machine_scope());

  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));

  // Enable Safe Browsing Enhanced Protection to ensure it would normally fire.
  safe_browsing::SetSafeBrowsingState(
      browser()->GetProfile()->GetPrefs(),
      safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::PermissionController* permission_controller =
      browser()->GetProfile()->GetPermissionController();
  url::Origin origin = url::Origin::Create(url);
  content::SetPermissionControllerOverride(
      permission_controller, origin, origin,
      blink::PermissionType::CLIPBOARD_READ_WRITE,
      blink::mojom::PermissionStatus::GRANTED);

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  base::test::TestFuture<void> future;
  // In the allowed scenario, we expect the original text (100 'a's) to make it
  // to the OS clipboard.
  std::u16string expected_clipboard_text(100, 'a');
  ClipboardEnterpriseMessageObserver waiter(expected_clipboard_text,
                                            future.GetCallback());
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(content::ExecJs(
      web_contents,
      "document.body.innerText = 'a'.repeat(100);"
      "let range = document.createRange();"
      "range.selectNodeContents(document.body);"
      "let selection = window.getSelection();"
      "selection.removeAllRanges();"
      "selection.addRange(range);"));

  web_contents->Copy();

  // Wait for OS clipboard write
  EXPECT_TRUE(future.Wait());

  // Assert that Safe Browsing was executed cleanly, firing the expected metrics
  // because Content Analysis allowed the string payload through.
  histogram_tester.ExpectTotalCount(
      "SBClientPhishing.ClipboardCopyApi.PayloadLength", 1);
}

namespace {

class ClipboardTextRecorder : public ui::ClipboardObserver {
 public:
  ClipboardTextRecorder() {
    ui::ClipboardMonitor::GetInstance()->AddObserver(this);
  }
  ~ClipboardTextRecorder() override {
    ui::ClipboardMonitor::GetInstance()->RemoveObserver(this);
  }

  void OnClipboardDataChanged() override {
    texts_.push_back(ui::clipboard_test_util::ReadText(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /*data_dst=*/nullptr));
  }

  const std::vector<std::u16string>& texts() const { return texts_; }

 private:
  std::vector<std::u16string> texts_;
};

}  // namespace

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       AuditOnlyRendererCopyWritesOnlyRealData) {
  SetupDMToken();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 0,
          "minimum_data_size": 1
        })",
      machine_scope());

  base::test::TestFuture<void> deleted;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::BarrierClosure(3, deleted.GetCallback()),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  ASSERT_TRUE(content::ExecJs(contents(),
                              R"(
        document.addEventListener('copy', (e) => {
          e.clipboardData.setData('text/plain', 'copied text');
          e.clipboardData.setData('text/html', '<b>copied text</b>');
          e.clipboardData.setData('application/x-custom-type', '{"meta":1}');
          e.preventDefault();
        });
        document.body.innerText = 'selected text';
        const range = document.createRange();
        range.selectNodeContents(document.body);
        const selection = window.getSelection();
        selection.removeAllRanges();
        selection.addRange(range);
      )"));

  ClipboardTextRecorder recorder;
  base::test::TestFuture<void> committed;
  ClipboardEnterpriseMessageObserver waiter(u"copied text",
                                            committed.GetCallback());

  enterprise_connectors::test::FakeContentAnalysisDelegate::
      ResetStaticDialogFlagsAndTotalRequestsCount();
  data_controls::GetLastReplacedClipboardData() = {};

  contents()->Copy();
  ASSERT_TRUE(committed.Wait());

  EXPECT_THAT(recorder.texts(),
              testing::Not(testing::Contains(l10n_util::GetStringUTF16(
                  IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_SCANNING_MESSAGE))));
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kNone);

  auto* clipboard = ui::Clipboard::GetForCurrentThread();
  const ui::ClipboardSequenceNumberToken seqno =
      clipboard->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste);
  EXPECT_EQ(content::GetContentClientForTesting()
                ->browser()
                ->GetClipboardTypesIfPolicyApplied(seqno),
            std::nullopt);
  EXPECT_EQ(
      ui::clipboard_test_util::ReadText(
          clipboard, ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/nullptr),
      u"copied text");
  std::u16string markup;
  std::string src_url;
  uint32_t fragment_start = 0;
  uint32_t fragment_end = 0;
  ui::clipboard_test_util::ReadHTML(clipboard, ui::ClipboardBuffer::kCopyPaste,
                                    /*data_dst=*/nullptr, &markup, &src_url,
                                    &fragment_start, &fragment_end);
  EXPECT_EQ(markup, u"<b>copied text</b>");
  EXPECT_EQ(ui::clipboard_test_util::ReadDataTransferCustomData(
                clipboard, ui::ClipboardBuffer::kCopyPaste,
                u"application/x-custom-type", /*data_dst=*/nullptr),
            u"{\"meta\":1}");
  EXPECT_EQ(enterprise_connectors::test::FakeContentAnalysisDelegate::
                GetTotalAnalysisRequestsCount(),
            3);

  EXPECT_TRUE(deleted.Wait());
}

IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Paste_BlockedCopyPlaceholderAfterSourceTabClosed) {
  SetupDMToken();
  SetupContentAnalysisToBlockCopy();
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY,
      R"({
        "service_provider": "google",
        "enable": [{"url_list": ["*"], "tags": ["dlp"]}],
        "block_until_verdict": 1,
        "minimum_data_size": 1
      })",
      machine_scope());

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const std::u16string expected_blocked_message = l10n_util::GetStringUTF16(
      IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE);
  const std::string expected_blocked_utf8 =
      base::UTF16ToUTF8(expected_blocked_message);

  base::test::TestFuture<void> copy_blocked;
  ClipboardEnterpriseMessageObserver waiter(expected_blocked_message,
                                            copy_blocked.GetCallback());
  enterprise_connectors::test::FakeContentAnalysisDelegate::
      ResetStaticDialogFlagsAndTotalRequestsCount();
  data_controls::GetLastReplacedClipboardData() = {};

  ASSERT_TRUE(content::ExecJs(contents(),
                              "document.body.innerText = 'a'.repeat(100);"
                              "const range = document.createRange();"
                              "range.selectNodeContents(document.body);"
                              "const selection = window.getSelection();"
                              "selection.removeAllRanges();"
                              "selection.addRange(range);"));
  contents()->Copy();
  ASSERT_TRUE(copy_blocked.Wait());
  ASSERT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);

  // TestClipboard increments its sequence number and notifies ClipboardMonitor
  // for each format inside one commit (WriteText, then WriteData for
  // SourceRFHTokenType), whereas real clipboards commit once. Sync the tracked
  // seqno to the final committed sequence number.
  data_controls::GetLastReplacedClipboardData().seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste);

  const int copy_scan_requests = enterprise_connectors::test::
      FakeContentAnalysisDelegate::GetTotalAnalysisRequestsCount();
  ASSERT_GT(copy_scan_requests, 0);

  auto paste_and_read_text = [](content::WebContents* tab) {
    EXPECT_TRUE(
        content::ExecJs(tab,
                        "var pastedText = new Promise((resolve) => {"
                        "  document.addEventListener('paste', (e) => {"
                        "    resolve(e.clipboardData.getData('text/plain'));"
                        "  }, {once: true});"
                        "});"));
    tab->Paste();
    return content::EvalJs(tab, "pastedText");
  };

  base::WeakPtr<content::WebContents> source_tab = contents()->GetWeakPtr();

  // Source tab still open: pasting into another tab returns the blocked
  // placeholder without running paste content analysis.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_EQ(paste_and_read_text(contents()), expected_blocked_utf8);
  EXPECT_EQ(enterprise_connectors::test::FakeContentAnalysisDelegate::
                GetTotalAnalysisRequestsCount(),
            copy_scan_requests);

  // Close the source tab and paste into a fresh tab (avoiding
  // PasteAllowedRequest's cache): it should still return the placeholder
  // without running paste content analysis.
  browser()->GetTabStripModel()->CloseWebContentsAt(0,
                                                    TabCloseTypes::CLOSE_NONE);
  ASSERT_FALSE(source_tab);
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_EQ(paste_and_read_text(contents()), expected_blocked_utf8);
  EXPECT_EQ(enterprise_connectors::test::FakeContentAnalysisDelegate::
                GetTotalAnalysisRequestsCount(),
            copy_scan_requests);
}

// A blocked image copy is never restored on paste, so pasting it exposes only
// the placeholder left on the OS clipboard and no empty image.
IN_PROC_BROWSER_TEST_P(DataControlsClipboardUtilsBrowserTest,
                       Paste_BlockedImageCopyExposesOnlyPlaceholder) {
  SetupDMToken();
  SetupContentAnalysisToBlockCopy();

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  const std::u16string expected_blocked_message = l10n_util::GetStringUTF16(
      IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE);
  base::test::TestFuture<void> copy_blocked;
  ClipboardEnterpriseMessageObserver waiter(expected_blocked_message,
                                            copy_blocked.GetCallback());
  data_controls::GetLastReplacedClipboardData() = {};

  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  bitmap.eraseColor(SK_ColorRED);
  CopyImageToClipboard(*contents()->GetPrimaryMainFrame(), bitmap);

  // Until the verdict comes in, pastes get the scanning placeholder.
  const ui::ClipboardSequenceNumberToken scanning_seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste);
  ASSERT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kOngoingScan);
  ASSERT_EQ(data_controls::GetLastReplacedClipboardData().seqno,
            scanning_seqno);
  EXPECT_EQ(content::GetContentClientForTesting()
                ->browser()
                ->GetClipboardTypesIfPolicyApplied(scanning_seqno),
            std::nullopt);

  ASSERT_TRUE(copy_blocked.Wait());
  ASSERT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);

  // TestClipboard increments its sequence number for each format inside one
  // commit, whereas real clipboards commit once. Sync the tracked seqno to the
  // final committed sequence number.
  data_controls::GetLastReplacedClipboardData().seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste);

  // The page lists what the paste exposes, and returns it.
  ASSERT_TRUE(content::ExecJs(contents(), R"(
      var pasted = new Promise((resolve) => {
        document.addEventListener('paste', (e) => {
          const files = Array.from(
              e.clipboardData.files, (f) => `${f.name} (${f.size} bytes)`);
          const summary = [
            'types: ' + Array.from(e.clipboardData.types).join(', '),
            'files: ' + files.join(', '),
            'text/plain: ' + e.clipboardData.getData('text/plain'),
          ].join('\n');
          document.body.innerText = summary;
          resolve(summary);
        }, {once: true});
      });)"));
  contents()->Paste();
  EXPECT_EQ(content::EvalJs(contents(), "pasted"),
            "types: text/plain\nfiles: \ntext/plain: " +
                base::UTF16ToUTF8(expected_blocked_message));
}
}  // namespace enterprise_data_protection
