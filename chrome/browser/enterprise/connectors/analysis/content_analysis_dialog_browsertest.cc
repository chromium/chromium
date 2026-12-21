// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>

#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_controller.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_downloads_delegate.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_browsertest_base.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/deep_scanning_utils.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/webui/chrome_web_contents_handler.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/base_window.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/compositor/layer.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/scrollbar/scroll_bar.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/controls/webview/web_dialog_view.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/client_view.h"
#include "ui/views/window/non_client_view.h"
#include "ui/web_dialogs/test/test_web_dialog_delegate.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace enterprise_connectors {

// Tests the behavior of the dialog in the following ways:
// - It shows the appropriate buttons depending on its state.
// - It transitions from states in the correct order.
// - It respects time constraints (minimum shown time, initial delay, timeout)
// - It is always destroyed, therefore |quit_closure_| is called in the dtor
//   observer.
// - It sends accessibility events correctly.
class ContentAnalysisDialogBehaviorBrowserTest
    : public test::DeepScanningBrowserTestBase,
      public ContentAnalysisDialogController::TestObserver,
      public testing::WithParamInterface<
          std::tuple<bool, bool, base::TimeDelta, bool>> {
 public:
  ContentAnalysisDialogBehaviorBrowserTest()
      : ax_event_counter_(views::AXUpdateNotifier::Get()) {
    ContentAnalysisDialogController::SetObserverForTesting(this);
    if (std::get<3>(GetParam())) {
      ContentAnalysisDialogController::SetDialogShownCountForTesting(1);
    }

    expected_scan_result_ = dlp_success() && malware_success();
  }

  void ConstructorCalled(ContentAnalysisDialogDelegateBase* dialog,
                         base::TimeTicks timestamp) override {
    ctor_called_timestamp_ = timestamp;
    dialog_ = static_cast<ContentAnalysisDialogDelegate*>(dialog);

    // The scan should be pending when constructed.
    EXPECT_TRUE(dialog_->is_pending());

    // The dialog should only be constructed once.
    EXPECT_FALSE(ctor_called_);
    ctor_called_ = true;
  }

  void ViewsFirstShown(ContentAnalysisDialogDelegateBase* dialog,
                       base::TimeTicks timestamp) override {
    DCHECK_EQ(dialog, dialog_);
    first_shown_timestamp_ = timestamp;

    // The dialog can only be first shown in the pending or failure case.
    EXPECT_TRUE(dialog_->is_pending() || dialog_->is_failure());

    // If the failure dialog was shown immediately, ensure that was expected and
    // set |pending_shown_| for future assertions.
    if (dialog_->is_failure()) {
      EXPECT_FALSE(expected_scan_result_);
      pending_shown_ = false;
    } else {
      pending_shown_ = true;
    }

    // The dialog's buttons should be Cancel in the pending and fail case.
    EXPECT_EQ(dialog_->buttons(),
              static_cast<int>(ui::mojom::DialogButton::kCancel));

    // Record the number of AX events until now to check if the text update adds
    // one later.
    ax_events_count_when_first_shown_ =
        ax_event_counter_.GetCount(ax::mojom::Event::kAlert);

    // The dialog should only be shown once some time after being constructed.
    EXPECT_TRUE(ctor_called_);
    EXPECT_FALSE(dialog_first_shown_);

    // The initial dialog should only have the top views that are present on
    // every state initialized, and everything else should be null.
    EXPECT_TRUE(dialog_->GetTopImageForTesting());
    EXPECT_TRUE(dialog_->GetSideIconSpinnerForTesting());
    EXPECT_TRUE(dialog_->GetMessageForTesting());
    EXPECT_FALSE(dialog_->GetLearnMoreLinkForTesting());
    EXPECT_FALSE(dialog_->GetBypassJustificationLabelForTesting());
    EXPECT_FALSE(dialog_->GetBypassJustificationTextareaForTesting());
    EXPECT_FALSE(dialog_->GetJustificationTextLengthForTesting());

    dialog_first_shown_ = true;
  }

  void DialogUpdated(ContentAnalysisDialogDelegateBase* dialog,
                     FinalContentAnalysisResult result) override {
    DCHECK_EQ(dialog, dialog_);
    dialog_updated_timestamp_ = base::TimeTicks::Now();

    // The dialog should not be updated if the failure was shown immediately.
    EXPECT_TRUE(pending_shown_);

    // The dialog can only be updated to the success or failure case.
    EXPECT_TRUE(dialog_->is_result());
    bool is_success = result == FinalContentAnalysisResult::SUCCESS;
    EXPECT_EQ(dialog_->is_success(), is_success);
    EXPECT_EQ(dialog_->is_success(), expected_scan_result_);

    // The dialog's buttons should be Cancel in the fail case and nothing in the
    // success case.
    ui::mojom::DialogButton expected_buttons =
        dialog_->is_success() ? ui::mojom::DialogButton::kNone
                              : ui::mojom::DialogButton::kCancel;
    EXPECT_EQ(static_cast<int>(expected_buttons), dialog_->buttons());

    // The dialog should only be updated once some time after being shown.
    EXPECT_TRUE(dialog_first_shown_);
    EXPECT_FALSE(dialog_updated_);

    // TODO(crbug.com/40150258): Re-enable this for Mac.
#if !BUILDFLAG(IS_MAC)
    // The dialog being updated implies an accessibility alert is sent.
    EXPECT_EQ(ax_events_count_when_first_shown_ + 1,
              ax_event_counter_.GetCount(ax::mojom::Event::kAlert));
#endif

    // The updated dialog should have every relevant view initialized.
    EXPECT_TRUE(dialog_->GetTopImageForTesting());
    EXPECT_FALSE(dialog_->GetSideIconSpinnerForTesting());
    EXPECT_TRUE(dialog_->GetMessageForTesting());
    EXPECT_EQ(!!dialog_->GetLearnMoreLinkForTesting(),
              dialog_->has_learn_more_url());
    EXPECT_EQ(!!dialog_->GetBypassJustificationLabelForTesting(),
              dialog_->bypass_requires_justification());
    EXPECT_EQ(!!dialog_->GetBypassJustificationTextareaForTesting(),
              dialog_->bypass_requires_justification());
    EXPECT_EQ(!!dialog_->GetJustificationTextLengthForTesting(),
              dialog_->bypass_requires_justification());

    dialog_updated_ = true;
  }

  void CancelDialogAndDeleteCalled(ContentAnalysisDialogDelegateBase* dialog,
                                   FinalContentAnalysisResult result) override {
    EXPECT_EQ(dialog_, dialog);
    EXPECT_NE(result, FinalContentAnalysisResult::FAIL_CLOSED);

    if (dialog_->is_cloud()) {
      EXPECT_FALSE(dialog_->is_failure());
      EXPECT_FALSE(dialog_->is_warning());
    }
  }

  void DestructorCalled(ContentAnalysisDialogDelegateBase* dialog) override {
    dtor_called_timestamp_ = base::TimeTicks::Now();

    EXPECT_TRUE(dialog);
    EXPECT_EQ(dialog_, dialog);
    EXPECT_EQ(dialog_->is_success(), expected_scan_result_);

    if (dialog_first_shown_) {
      // Ensure the dialog update only occurred if the pending state was shown.
      EXPECT_EQ(pending_shown_, dialog_updated_);

      // Ensure the success UI timed out properly.
      EXPECT_TRUE(dialog_->is_result());
      if (dialog_->is_success()) {
        // The success dialog should stay open for some time.
        base::TimeDelta delay =
            dtor_called_timestamp_ - dialog_updated_timestamp_;
        EXPECT_GE(delay,
                  ContentAnalysisDialogController::GetSuccessDialogTimeout());

        EXPECT_EQ(static_cast<int>(ui::mojom::DialogButton::kNone),
                  dialog_->buttons());
      } else {
        EXPECT_EQ(static_cast<int>(ui::mojom::DialogButton::kCancel),
                  dialog_->buttons());
      }
    } else {
      // Ensure the dialog update didn't occur if no dialog was shown.
      EXPECT_FALSE(dialog_updated_);
    }
    EXPECT_TRUE(ctor_called_);

    // The test is over once the views are destroyed.
    CallQuitClosure();
  }

  bool dlp_success() const { return std::get<0>(GetParam()); }

  bool malware_success() const { return std::get<1>(GetParam()); }

  base::TimeDelta response_delay() const { return std::get<2>(GetParam()); }

  void SetUpOnMainThread() override {
    auto view = std::make_unique<views::WebDialogView>(
        browser()->GetProfile(), &delegate_,
        std::make_unique<ChromeWebContentsHandler>());
    gfx::NativeView parent_view =
        browser()->GetTabStripModel()->GetActiveWebContents()->GetNativeView();
    view_tracker_.SetView(view.get());

    auto* widget =
        views::Widget::CreateWindowWithParent(std::move(view), parent_view);
    widget->Show();

    EXPECT_TRUE(content::WaitForLoadStop(GetWebViewDialogContents()));
  }

  content::WebContents* GetWebViewDialogContents() {
    return static_cast<views::WebDialogView*>(view_tracker_.view())
        ->web_contents();
  }

 private:
  ui::test::TestWebDialogDelegate delegate_{GURL(url::kAboutBlankURL)};
  views::ViewTracker view_tracker_;

  raw_ptr<ContentAnalysisDialogDelegate, DanglingUntriaged> dialog_;

  base::TimeTicks ctor_called_timestamp_;
  base::TimeTicks first_shown_timestamp_;
  base::TimeTicks dialog_updated_timestamp_;
  base::TimeTicks dtor_called_timestamp_;

  bool pending_shown_ = false;
  bool ctor_called_ = false;
  bool dialog_first_shown_ = false;
  bool dialog_updated_ = false;

  bool expected_scan_result_;

  int ax_events_count_when_first_shown_ = 0;
  views::test::AXEventCounter ax_event_counter_;
};

namespace {

constexpr base::TimeDelta kNoDelay = base::Seconds(0);
constexpr base::TimeDelta kSmallDelay = base::Milliseconds(300);
constexpr base::TimeDelta kNormalDelay = base::Milliseconds(500);

constexpr char kBlockingScansForDlpAndMalware[] = R"(
{
  "service_provider": "google",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp", "malware"]
    }
  ],
  "block_until_verdict": 1
})";

constexpr char kBlockingScansForDlp[] = R"(
{
  "service_provider": "google",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp"]
    }
  ],
  "block_until_verdict": 1
})";

constexpr char kBlockingScansForDlpAndMalwareWithCustomMessage[] = R"(
{
  "service_provider": "google",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp", "malware"]
    }
  ],
  "block_until_verdict": 1,
  "custom_messages": [{
    "message": "Custom message",
    "learn_more_url": "http://www.example.com/",
    "tag": "dlp"
  }]
})";

std::string text() {
  return std::string(100, 'a');
}

// Tests the behavior of the dialog in the following ways:
// - It closes when the "Cancel" button is clicked.
// - It returns a negative verdict on the scanned content.
// - The "CancelledByUser" metrics are recorded.
class ContentAnalysisDialogCancelPendingScanBrowserTest
    : public test::DeepScanningBrowserTestBase,
      public ContentAnalysisDialogController::TestObserver {
 public:
  ContentAnalysisDialogCancelPendingScanBrowserTest() {
    ContentAnalysisDialogController::SetObserverForTesting(this);
  }

  void ViewsFirstShown(ContentAnalysisDialogDelegateBase* dialog,
                       base::TimeTicks timestamp) override {
    // Simulate the user clicking "Cancel" after the dialog is first shown.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &ContentAnalysisDialogDelegateBase::CancelDialogForTesting,
            base::Unretained(dialog)));
  }

  void DestructorCalled(ContentAnalysisDialogDelegateBase* dialog) override {
    // The test is over once the dialog is destroyed.
    CallQuitClosure();
  }

  void ValidateMetrics() const {
    ASSERT_EQ(
        2u,
        histograms_.GetTotalCountsForPrefix("SafeBrowsing.DeepScan.").size());
    ASSERT_EQ(1u, histograms_
                      .GetTotalCountsForPrefix(
                          "SafeBrowsing.DeepScan.Upload.Duration")
                      .size());
    ASSERT_EQ(1u,
              histograms_
                  .GetTotalCountsForPrefix(
                      "SafeBrowsing.DeepScan.Upload.CancelledByUser.Duration")
                  .size());
  }

 private:
  base::HistogramTester histograms_;
};

// Same flow as above, but with the non-blocking cancellation path enabled. In
// that mode ContentAnalysisDelegate::Cancel() signals the FileOpeningJob
// straight away instead of leaving teardown to join it on the UI thread.
class ContentAnalysisDialogNonBlockingCancelBrowserTest
    : public ContentAnalysisDialogCancelPendingScanBrowserTest {
 public:
  ContentAnalysisDialogNonBlockingCancelBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {enterprise_connectors::kEnableCancelUploadOnContentAnalysis,
         enterprise_connectors::kNonBlockingFileOpeningJobCancel},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests the behavior of the dialog in the following ways:
// - It shows the appropriate buttons depending when showing a warning.
// - It calls the appropriate methods when the user bypasses/respects the
//   warning.
class ContentAnalysisDialogWarningBrowserTest
    : public test::DeepScanningBrowserTestBase,
      public ContentAnalysisDialogController::TestObserver,
      public testing::WithParamInterface<bool> {
 public:
  ContentAnalysisDialogWarningBrowserTest() {
    ContentAnalysisDialogController::SetObserverForTesting(this);
  }

  void ViewsFirstShown(ContentAnalysisDialogDelegateBase* dialog,
                       base::TimeTicks timestamp) override {
    // The dialog is first shown in the pending state.
    ASSERT_TRUE(dialog->is_pending());

    ASSERT_EQ(static_cast<ContentAnalysisDialogDelegate*>(dialog)->buttons(),
              static_cast<int>(ui::mojom::DialogButton::kCancel));
  }

  void DialogUpdated(ContentAnalysisDialogDelegateBase* dialog,
                     FinalContentAnalysisResult result) override {
    ASSERT_TRUE(dialog->is_warning());

    // The dialog's buttons should be Ok and Cancel.
    ASSERT_EQ(static_cast<int>(ui::mojom::DialogButton::kOk) |
                  static_cast<int>(ui::mojom::DialogButton::kCancel),
              static_cast<ContentAnalysisDialogDelegate*>(dialog)->buttons());

    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &ContentAnalysisDialogWarningBrowserTest::SimulateClickAndEndTest,
            base::Unretained(this), dialog));
  }

  void SimulateClickAndEndTest(ContentAnalysisDialogDelegateBase* dialog) {
    if (user_bypasses_warning()) {
      dialog->AcceptDialogForTesting();
    } else {
      dialog->CancelDialogForTesting();
    }

    CallQuitClosure();
  }

  bool user_bypasses_warning() { return GetParam(); }
};

// Tests the behavior of the dialog in the following ways:
// - It shows the appropriate message depending on its access point and scan
//   type (file or text).
// - It shows the appropriate top image depending on its access point and scan
//   type.
// - It shows the appropriate spinner depending on its state.
class ContentAnalysisDialogAppearanceBrowserTest
    : public test::DeepScanningBrowserTestBase,
      public ContentAnalysisDialogController::TestObserver,
      public testing::WithParamInterface<
          std::tuple<bool, bool, DeepScanAccessPoint, bool>> {
 public:
  ContentAnalysisDialogAppearanceBrowserTest() {
    ContentAnalysisDialogController::SetObserverForTesting(this);
  }

  void ViewsFirstShown(ContentAnalysisDialogDelegateBase* dialog_base,
                       base::TimeTicks timestamp) override {
    auto* dialog = static_cast<ContentAnalysisDialogDelegate*>(dialog_base);
    // The dialog initially shows the pending message for the appropriate access
    // point and scan type.
    std::u16string pending_message = dialog->GetMessageForTesting()->GetText();
    std::u16string expected_message;
    if (access_point() == DeepScanAccessPoint::PRINT) {
      expected_message = l10n_util::GetStringUTF16(
          IDS_DEEP_SCANNING_DIALOG_PRINT_PENDING_MESSAGE);
    } else {
      expected_message = l10n_util::GetPluralStringFUTF16(
          IDS_DEEP_SCANNING_DIALOG_UPLOAD_PENDING_MESSAGE, file_scan() ? 1 : 0);
    }
    ASSERT_EQ(pending_message, expected_message);

    // The top image is the pending one corresponding to the access point.
    const gfx::ImageSkia& actual_image =
        dialog->GetTopImageForTesting()->GetImage();
    const bool use_dark = ShouldUseDarkTopImage(dialog);
    int expected_image_id =
        use_dark ? IDR_UPLOAD_SCANNING_DARK : IDR_UPLOAD_SCANNING;
    gfx::ImageSkia* expected_image =
        ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
            expected_image_id);
    ASSERT_TRUE(expected_image->BackedBySameObjectAs(actual_image));

    // The spinner should be present.
    ASSERT_TRUE(dialog->GetSideIconSpinnerForTesting());
  }

  void DialogUpdated(ContentAnalysisDialogDelegateBase* dialog_base,
                     FinalContentAnalysisResult result) override {
    auto* dialog = static_cast<ContentAnalysisDialogDelegate*>(dialog_base);
    // The dialog shows the failure or success message for the appropriate
    // access point and scan type.
    std::u16string final_message = dialog->GetMessageForTesting()->GetText();
    std::u16string expected_message = GetExpectedMessage();

    ASSERT_EQ(final_message, expected_message);

    // The top image is the failure/success one corresponding to the access
    // point and scan type.
    const gfx::ImageSkia& actual_image =
        dialog->GetTopImageForTesting()->GetImage();
    const bool use_dark = ShouldUseDarkTopImage(dialog);
    int expected_image_id =
        success()
            ? (use_dark ? IDR_UPLOAD_SUCCESS_DARK : IDR_UPLOAD_SUCCESS)
            : (use_dark ? IDR_UPLOAD_VIOLATION_DARK : IDR_UPLOAD_VIOLATION);
    gfx::ImageSkia* expected_image =
        ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
            expected_image_id);
    ASSERT_TRUE(expected_image->BackedBySameObjectAs(actual_image));

    // The spinner should not be present in the final result since nothing is
    // pending.
    ASSERT_FALSE(dialog->GetSideIconSpinnerForTesting());
  }

  virtual std::u16string GetExpectedMessage() {
    if (access_point() == DeepScanAccessPoint::PRINT) {
      return success() ? l10n_util::GetStringUTF16(
                             IDS_DEEP_SCANNING_DIALOG_PRINT_SUCCESS_MESSAGE)
                       : l10n_util::GetStringUTF16(
                             IDS_DEEP_SCANNING_DIALOG_PRINT_WARNING_MESSAGE);
    }
    int files_count = file_scan() ? 1 : 0;
    return success()
               ? l10n_util::GetPluralStringFUTF16(
                     IDS_DEEP_SCANNING_DIALOG_SUCCESS_MESSAGE, files_count)
               : l10n_util::GetPluralStringFUTF16(
                     IDS_DEEP_SCANNING_DIALOG_UPLOAD_FAILURE_MESSAGE,
                     files_count);
  }

  void DestructorCalled(ContentAnalysisDialogDelegateBase* dialog) override {
    // End the test once the dialog gets destroyed.
    CallQuitClosure();
  }

  bool file_scan() const { return std::get<0>(GetParam()); }

  bool success() const { return std::get<1>(GetParam()); }

  DeepScanAccessPoint access_point() const { return std::get<2>(GetParam()); }

  bool has_custom_rule_message() { return std::get<3>(GetParam()); }

  bool ShouldUseDarkTopImage(ContentAnalysisDialogDelegate* dialog) const {
    return color_utils::IsDark(
        dialog->GetContentsView()->GetColorProvider()->GetColor(
            ui::kColorDialogBackground));
  }
};

// Tests the behavior of the dialog in the same way as
// ContentAnalysisDialogAppearanceBrowserTest but with a custom
// message set by the admin.
class ContentAnalysisDialogCustomMessageBrowserTest
    : public ContentAnalysisDialogAppearanceBrowserTest {
 private:
  void DialogUpdated(ContentAnalysisDialogDelegateBase* dialog_base,
                     FinalContentAnalysisResult result) override {
    auto* dialog = static_cast<ContentAnalysisDialogDelegate*>(dialog_base);
    // The dialog shows the failure or success message for the appropriate
    // access point and scan type.
    views::StyledLabel* final_message = dialog->GetMessageForTesting();
    ASSERT_TRUE(final_message);

    if ((dialog->is_failure() || dialog->is_warning()) &&
        has_custom_rule_message()) {
      // Run layout to get children.
      views::test::RunScheduledLayout(final_message);
      final_message->SetBounds(0, 0, 1000, 1000);

      // Three children as we insert the custom message in the middle of
      // IDS_DEEP_SCANNING_DIALOG_CUSTOM_MESSAGE.
      ASSERT_EQ(3u, final_message->children().size());

      ASSERT_EQ(u"Custom rule message",
                final_message->GetFirstLinkForTesting()->GetText());
      ASSERT_EQ(
          gfx::Font::UNDERLINE,
          final_message->GetFirstLinkForTesting()->font_list().GetFontStyle());

      // Click on link and check if correct page opens in new tab.
      content::WebContentsAddedObserver new_tab_observer;
      final_message->ClickFirstLinkForTesting();
      ASSERT_EQ(GURL("http://example.com"),
                new_tab_observer.GetWebContents()->GetVisibleURL());
    } else {
      std::u16string expected_message = GetExpectedMessage();
      ASSERT_EQ(final_message->GetText(), expected_message);
    }
  }
  std::u16string GetExpectedMessage() override {
    if (access_point() == DeepScanAccessPoint::PRINT) {
      return success() ? l10n_util::GetStringUTF16(
                             IDS_DEEP_SCANNING_DIALOG_PRINT_SUCCESS_MESSAGE)
                       : l10n_util::GetStringFUTF16(
                             IDS_DEEP_SCANNING_DIALOG_CUSTOM_MESSAGE,
                             u"Custom message");
    }
    int files_count = file_scan() ? 1 : 0;
    return success()
               ? l10n_util::GetPluralStringFUTF16(
                     IDS_DEEP_SCANNING_DIALOG_SUCCESS_MESSAGE, files_count)
               : l10n_util::GetStringFUTF16(
                     IDS_DEEP_SCANNING_DIALOG_CUSTOM_MESSAGE,
                     u"Custom message");
  }
};

constexpr char kTestUrl[] = "https://google.com";

}  // namespace

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogBehaviorBrowserTest, Test) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Setup policies to enable deep scanning, its UI and the responses to be
  // simulated.
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED,
      kBlockingScansForDlpAndMalware);
  SetStatusCallbackResponse(
      safe_browsing::SimpleContentAnalysisResponseForTesting(
          dlp_success(), malware_success(), /*has_custom_rule_message=*/false));

  // Set up delegate test values.
  test::FakeContentAnalysisDelegate::SetResponseDelay(response_delay());
  SetUpDelegate();

  bool called = false;
  base::RunLoop run_loop;
  SetQuitClosure(run_loop.QuitClosure());

  ContentAnalysisDelegate::Data data;
  CreateFilesForTest({"foo.doc"}, {"content"}, &data);
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindOnce(
          [](bool* called, const ContentAnalysisDelegate::Data& data,
             ContentAnalysisDelegate::Result& result) { *called = true; },
          &called),
      DeepScanAccessPoint::UPLOAD);
  run_loop.Run();
  EXPECT_TRUE(called);
}

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogBehaviorBrowserTest,
                       NoWebContentsModalDialogManager) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Setup policies to enable deep scanning, its UI and the responses to be
  // simulated.
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED,
      kBlockingScansForDlpAndMalware);
  SetStatusCallbackResponse(
      safe_browsing::SimpleContentAnalysisResponseForTesting(
          dlp_success(), malware_success(), /*has_custom_rule_message=*/false));

  // Set up delegate test values.
  test::FakeContentAnalysisDelegate::SetResponseDelay(response_delay());
  SetUpDelegate();

  base::RunLoop run_loop;
  ContentAnalysisDelegate::Data data;
  CreateFilesForTest({"foo.doc"}, {"content"}, &data);
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      GetWebViewDialogContents(), std::move(data),
      base::BindOnce(
          [](base::OnceClosure quit_closure,
             const ContentAnalysisDelegate::Data& data,
             ContentAnalysisDelegate::Result& result) {
            std::move(quit_closure).Run();
          },
          run_loop.QuitClosure()),
      DeepScanAccessPoint::UPLOAD);
  run_loop.Run();
}

// The scan type controls if DLP, malware or both are enabled via policies. The
// dialog currently behaves identically in all 3 cases, so this parameter
// ensures this assumption is not broken by new code.
//
// The DLP/Malware success parameters determine how the response is populated,
// and therefore what the dialog should show.
INSTANTIATE_TEST_SUITE_P(
    ,
    ContentAnalysisDialogBehaviorBrowserTest,
    testing::Combine(
        /*dlp_success*/ testing::Bool(),
        /*malware_success*/ testing::Bool(),
        /*response_delay*/
        testing::Values(kNoDelay, kSmallDelay, kNormalDelay),
        /*shown_dialog_count*/ testing::Bool()));

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogCancelPendingScanBrowserTest,
                       Test) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Setup policies to enable deep scanning, its UI and the responses to be
  // simulated.
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED, kBlockingScansForDlp);
  SetStatusCallbackResponse(
      safe_browsing::SimpleContentAnalysisResponseForTesting(
          /*dlp=*/true, /*malware=*/std::nullopt,
          /*has_custom_rule_message=*/false));

  // Set up delegate test values. An unresponsive delegate is set up to avoid
  // a race between the file responses and the "Cancel" button being clicked.
  test::FakeContentAnalysisDelegate::SetResponseDelay(kSmallDelay);
  SetUpUnresponsiveDelegate();

  bool called = false;
  base::RunLoop run_loop;
  SetQuitClosure(run_loop.QuitClosure());

  ContentAnalysisDelegate::Data data;
  CreateFilesForTest({"foo.doc", "bar.doc", "baz.doc"},
                     {"random", "file", "contents"}, &data);
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindOnce(
          [](bool* called, const ContentAnalysisDelegate::Data& data,
             ContentAnalysisDelegate::Result& result) {
            for (bool paths_result : result.paths_results) {
              ASSERT_FALSE(paths_result);
            }
            *called = true;
          },
          &called),
      DeepScanAccessPoint::UPLOAD);
  run_loop.Run();
  EXPECT_TRUE(called);

  ValidateMetrics();
}

// Cancelling with kNonBlockingFileOpeningJobCancel enabled must reach
// FilesRequestHandler::StopFileWork() and still produce the same user visible
// outcome: the dialog closes, the content is rejected, and the cancellation
// metrics are recorded.
IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogNonBlockingCancelBrowserTest,
                       Test) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED, kBlockingScansForDlp);
  SetStatusCallbackResponse(
      safe_browsing::SimpleContentAnalysisResponseForTesting(
          /*dlp_success=*/true, /*malware_success=*/std::nullopt,
          /*has_custom_rule_message=*/false));

  test::FakeContentAnalysisDelegate::SetResponseDelay(kSmallDelay);
  SetUpUnresponsiveDelegate();

  bool called = false;
  base::RunLoop run_loop;
  SetQuitClosure(run_loop.QuitClosure());

  ContentAnalysisDelegate::Data data;
  CreateFilesForTest({"foo.doc", "bar.doc", "baz.doc"},
                     {"random", "file", "contents"}, &data);
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindOnce(
          [](bool* called, const ContentAnalysisDelegate::Data& data,
             ContentAnalysisDelegate::Result& result) {
            for (bool paths_result : result.paths_results) {
              ASSERT_FALSE(paths_result);
            }
            *called = true;
          },
          &called),
      DeepScanAccessPoint::UPLOAD);
  run_loop.Run();
  EXPECT_TRUE(called);

  ValidateMetrics();
}

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogWarningBrowserTest, Test) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Setup policies.
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED, kBlockingScansForDlp);

  // Setup the DLP warning response.
  enterprise_connectors::ContentAnalysisResponse response;
  auto* result = response.add_results();
  result->set_tag("dlp");
  result->set_status(
      enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS);
  auto* rule = result->add_triggered_rules();
  rule->set_rule_name("warning_rule_name");
  rule->set_action(enterprise_connectors::TriggeredRule::WARN);
  SetStatusCallbackResponse(response);

  // Set up delegate.
  SetUpDelegate();

  bool called = false;
  base::RunLoop run_loop;
  SetQuitClosure(run_loop.QuitClosure());

  ContentAnalysisDelegate::Data data;
  data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), text());
  data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), text());
  CreateFilesForTest({"foo.doc", "bar.doc"}, {"file", "content"}, &data);
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindOnce(
          [](bool* called, bool user_bypasses_warning,
             const ContentAnalysisDelegate::Data& data,
             ContentAnalysisDelegate::Result& result) {
            ASSERT_EQ(result.text_results.size(), 2u);
            ASSERT_EQ(result.text_results[0], user_bypasses_warning);
            ASSERT_EQ(result.text_results[1], user_bypasses_warning);
            ASSERT_EQ(result.paths_results.size(), 2u);
            ASSERT_EQ(result.paths_results[0], user_bypasses_warning);
            ASSERT_EQ(result.paths_results[1], user_bypasses_warning);
            *called = true;
          },
          &called, user_bypasses_warning()),
      DeepScanAccessPoint::UPLOAD);
  run_loop.Run();
  EXPECT_TRUE(called);
}

INSTANTIATE_TEST_SUITE_P(,
                         ContentAnalysisDialogWarningBrowserTest,
                         /*user_bypasses_warning=*/testing::Bool());

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogAppearanceBrowserTest, Test) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Setup policies to enable deep scanning, its UI and the responses to be
  // simulated.
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED,
      kBlockingScansForDlpAndMalware);

  SetStatusCallbackResponse(
      safe_browsing::SimpleContentAnalysisResponseForTesting(
          success(), success(), /*has_custom_rule_message=*/false));

  // Set up delegate test values.
  test::FakeContentAnalysisDelegate::SetResponseDelay(kSmallDelay);
  SetUpDelegate();

  bool called = false;
  base::RunLoop run_loop;
  SetQuitClosure(run_loop.QuitClosure());

  ContentAnalysisDelegate::Data data;

  // Use a file path or text to validate the appearance of the dialog for both
  // types of scans.
  if (file_scan() && access_point() != DeepScanAccessPoint::PRINT) {
    CreateFilesForTest({"foo.doc"}, {"content"}, &data);
  } else {
    data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), text());
  }
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindLambdaForTesting(
          [this, &called](const ContentAnalysisDelegate::Data& data,
                          ContentAnalysisDelegate::Result& result) {
            for (bool paths_result : result.paths_results) {
              ASSERT_EQ(paths_result, success());
            }
            called = true;
          }),
      access_point());
  run_loop.Run();
  EXPECT_TRUE(called);
}

INSTANTIATE_TEST_SUITE_P(,
                         ContentAnalysisDialogAppearanceBrowserTest,
                         testing::Combine(
                             /*file_scan=*/testing::Bool(),
                             /*success=*/testing::Bool(),
                             /*access_point=*/
                             testing::Values(DeepScanAccessPoint::UPLOAD,
                                             DeepScanAccessPoint::DRAG_AND_DROP,
                                             DeepScanAccessPoint::PASTE,
                                             DeepScanAccessPoint::PRINT,
                                             DeepScanAccessPoint::ACTOR),
                             /*has_custom_rule_message=*/testing::Bool()));

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogCustomMessageBrowserTest, Test) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Setup policies to enable deep scanning, its UI and the responses to be
  // simulated.
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), FILE_ATTACHED,
      kBlockingScansForDlpAndMalwareWithCustomMessage);

  SetStatusCallbackResponse(
      safe_browsing::SimpleContentAnalysisResponseForTesting(
          success(), success(), has_custom_rule_message()));

  // Set up delegate test values.
  test::FakeContentAnalysisDelegate::SetResponseDelay(kSmallDelay);
  SetUpDelegate();

  bool called = false;
  base::RunLoop run_loop;
  SetQuitClosure(run_loop.QuitClosure());

  ContentAnalysisDelegate::Data data;

  // Use a file path or text to validate the appearance of the dialog for both
  // types of scans.
  if (file_scan() && access_point() != DeepScanAccessPoint::PRINT) {
    CreateFilesForTest({"foo.doc"}, {"content"}, &data);
  } else {
    data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), text());
  }
  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(
      browser()->GetProfile(), GURL(kTestUrl), &data,
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED));

  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindLambdaForTesting(
          [this, &called](const ContentAnalysisDelegate::Data& data,
                          ContentAnalysisDelegate::Result& result) {
            for (bool paths_result : result.paths_results) {
              ASSERT_EQ(paths_result, success());
            }
            called = true;
          }),
      access_point());
  run_loop.Run();
  EXPECT_TRUE(called);
}

INSTANTIATE_TEST_SUITE_P(,
                         ContentAnalysisDialogCustomMessageBrowserTest,
                         testing::Combine(
                             /*file_scan=*/testing::Bool(),
                             /*success=*/testing::Bool(),
                             /*access_point=*/
                             testing::Values(DeepScanAccessPoint::UPLOAD,
                                             DeepScanAccessPoint::DRAG_AND_DROP,
                                             DeepScanAccessPoint::PASTE,
                                             DeepScanAccessPoint::PRINT,
                                             DeepScanAccessPoint::ACTOR),
                             /*has_custom_rule_message=*/testing::Bool()));

class ContentAnalysisDialogPlainTests : public InProcessBrowserTest {
 public:
  ContentAnalysisDialogPlainTests() {
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(kNoDelay);
  }

  void OpenCallback() { ++times_open_called_; }

  void DiscardCallback() { ++times_discard_called_; }

 protected:
  class MockDelegate : public ContentAnalysisDelegateBase {
   public:
    ~MockDelegate() override = default;
    void BypassWarnings(
        std::optional<std::u16string> user_justification) override {}
    void Cancel(bool warning) override {}

    std::optional<std::u16string> GetCustomMessage() const override {
      return std::nullopt;
    }

    std::optional<GURL> GetCustomLearnMoreUrl() const override {
      return std::nullopt;
    }

    std::optional<std::vector<std::pair<gfx::Range, GURL>>>
    GetCustomRuleMessageRanges() const override {
      return std::nullopt;
    }

    bool BypassRequiresJustification() const override {
      return bypass_requires_justification_;
    }

    std::u16string GetBypassJustificationLabel() const override {
      return u"MOCK_BYPASS_JUSTIFICATION_LABEL";
    }

    std::optional<std::u16string> OverrideCancelButtonText() const override {
      return std::nullopt;
    }

    std::optional<std::u16string> GetFilename() const override {
      return std::nullopt;
    }

    void SetBypassRequiresJustification(bool value) {
      bypass_requires_justification_ = value;
    }

   private:
    bool bypass_requires_justification_ = false;
  };

  class MockCustomMessageDelegate : public ContentAnalysisDelegateBase {
   public:
    MockCustomMessageDelegate(const std::u16string& message, const GURL& url)
        : custom_message_(message), learn_more_url_(url) {}
    MockCustomMessageDelegate(
        const std::u16string& message,
        const std::vector<std::pair<gfx::Range, GURL>>& ranges)
        : custom_message_(message), custom_rule_message_ranges_(ranges) {}

    ~MockCustomMessageDelegate() override = default;

    void BypassWarnings(
        std::optional<std::u16string> user_justification) override {}
    void Cancel(bool warning) override {}

    std::optional<std::u16string> GetCustomMessage() const override {
      return custom_message_;
    }

    std::optional<GURL> GetCustomLearnMoreUrl() const override {
      return learn_more_url_;
    }

    std::optional<std::vector<std::pair<gfx::Range, GURL>>>
    GetCustomRuleMessageRanges() const override {
      return custom_rule_message_ranges_;
    }

    bool BypassRequiresJustification() const override {
      return bypass_requires_justification_;
    }
    std::u16string GetBypassJustificationLabel() const override {
      return u"MOCK_BYPASS_JUSTIFICATION_LABEL";
    }

    std::optional<std::u16string> OverrideCancelButtonText() const override {
      return std::nullopt;
    }

    std::optional<std::u16string> GetFilename() const override {
      return std::nullopt;
    }

    void SetBypassRequiresJustification(bool value) {
      bypass_requires_justification_ = value;
    }

   private:
    std::u16string custom_message_;
    GURL learn_more_url_;
    std::vector<std::pair<gfx::Range, GURL>> custom_rule_message_ranges_;
    bool bypass_requires_justification_ = false;
  };

  ContentAnalysisDialogController* CreateContentAnalysisDialog(
      std::unique_ptr<ContentAnalysisDelegateBase> delegate,
      FinalContentAnalysisResult result = FinalContentAnalysisResult::SUCCESS) {
    // This ctor ends up calling into constrained_window to show itself, in a
    // way that relinquishes its ownership. Because of this, new it here and
    // let it be deleted by the constrained_window code.
    return new ContentAnalysisDialogController(
        std::move(delegate), true,
        browser()->GetTabStripModel()->GetActiveWebContents(),
        DeepScanAccessPoint::DOWNLOAD, 0, result);
  }

  ContentAnalysisDialogDelegate* GetDialogDelegate(
      ContentAnalysisDialogController* controller) {
    return static_cast<ContentAnalysisDialogDelegate*>(
        controller->dialog_delegate_for_testing());
  }

  int times_open_called_ = 0;
  int times_discard_called_ = 0;
};

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests, TestCustomMessage) {
  std::unique_ptr<MockCustomMessageDelegate> delegate =
      std::make_unique<MockCustomMessageDelegate>(
          u"Test", GURL("https://www.example.com"));
  auto* controller = CreateContentAnalysisDialog(
      std::move(delegate), FinalContentAnalysisResult::SUCCESS);
  controller->ShowResult(FinalContentAnalysisResult::WARNING);

  auto* dialog = GetDialogDelegate(controller);
  EXPECT_TRUE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(), u"Test");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests, TestCustomRuleMessage) {
  std::unique_ptr<MockCustomMessageDelegate> delegate =
      std::make_unique<MockCustomMessageDelegate>(
          u"Test", std::vector{std::pair{gfx::Range(0, 3),
                                         GURL("https://www.example.com")}});
  auto* controller = CreateContentAnalysisDialog(
      std::move(delegate), FinalContentAnalysisResult::SUCCESS);
  controller->ShowResult(FinalContentAnalysisResult::WARNING);

  auto* dialog = GetDialogDelegate(controller);
  EXPECT_TRUE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(), u"Test");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestBypassJustification) {
  std::unique_ptr<MockDelegate> delegate = std::make_unique<MockDelegate>();
  delegate->SetBypassRequiresJustification(true);
  auto* controller = CreateContentAnalysisDialog(
      std::move(delegate), FinalContentAnalysisResult::SUCCESS);
  controller->ShowResult(FinalContentAnalysisResult::WARNING);

  auto* dialog = GetDialogDelegate(controller);
  EXPECT_FALSE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  dialog->GetBypassJustificationTextareaForTesting()->InsertOrReplaceText(
      u"test");
  EXPECT_TRUE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestBypassJustificationTooLongDisablesBypassButton) {
  std::unique_ptr<MockDelegate> delegate = std::make_unique<MockDelegate>();
  delegate->SetBypassRequiresJustification(true);
  auto* controller = CreateContentAnalysisDialog(
      std::move(delegate), FinalContentAnalysisResult::SUCCESS);
  controller->ShowResult(FinalContentAnalysisResult::WARNING);

  auto* dialog = GetDialogDelegate(controller);
  EXPECT_FALSE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  dialog->GetBypassJustificationTextareaForTesting()->InsertOrReplaceText(
      u"This is a very long string. In fact, it is over two hundred characters "
      u"long because that is the maximum length of a bypass justification that "
      u"can be entered by a user. When the justification is this long, the "
      u"user will not be able to submit it. The maximum length just happens to "
      u"be the same as a popular bird-based service's character limit.");
  EXPECT_FALSE(dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestOpenInDefaultPendingState) {
  auto* dialog = GetDialogDelegate(
      CreateContentAnalysisDialog(std::make_unique<MockDelegate>()));
  EXPECT_TRUE(dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(
      dialog->GetMessageForTesting()->GetText(),
      u"Checking this data with your organization's security policies...");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestOpenInWarningState) {
  auto* dialog = GetDialogDelegate(CreateContentAnalysisDialog(
      std::make_unique<MockDelegate>(), FinalContentAnalysisResult::WARNING));
  EXPECT_EQ(nullptr, dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(),
            u"This data or your device doesn’t meet some of your organization’s"
            u" security policies. Check with your admin on what needs to be "
            u"fixed.");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests, TestOpenInBlockState) {
  auto* dialog = GetDialogDelegate(CreateContentAnalysisDialog(
      std::make_unique<MockDelegate>(), FinalContentAnalysisResult::FAILURE));
  EXPECT_EQ(nullptr, dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(),
            u"This data or your device doesn’t meet some of your organization’s"
            u" security policies. Check with your admin on what needs to be "
            u"fixed.");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestOpenInFailClosedState) {
  auto* dialog = GetDialogDelegate(
      CreateContentAnalysisDialog(std::make_unique<MockDelegate>(),
                                  FinalContentAnalysisResult::FAIL_CLOSED));
  EXPECT_EQ(nullptr, dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(),
            u"Scan failed. This action is blocked by your administrator.");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestOpenInLargeFilesState) {
  auto* dialog = GetDialogDelegate(
      CreateContentAnalysisDialog(std::make_unique<MockDelegate>(),
                                  FinalContentAnalysisResult::LARGE_FILES));
  EXPECT_EQ(nullptr, dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(),
            u"Some of these files are too big for a security check. You can "
            u"upload files up to 50 MB.");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestOpenInEncryptedFilesState) {
  auto* dialog = GetDialogDelegate(
      CreateContentAnalysisDialog(std::make_unique<MockDelegate>(),
                                  FinalContentAnalysisResult::ENCRYPTED_FILES));
  EXPECT_EQ(nullptr, dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(),
            u"Some of these files are encrypted. Ask their owner to decrypt.");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestOpenInForceSaveToCloudState) {
  auto* dialog = GetDialogDelegate(CreateContentAnalysisDialog(
      std::make_unique<MockDelegate>(),
      FinalContentAnalysisResult::FORCE_SAVE_TO_CLOUD));
  EXPECT_EQ(nullptr, dialog->GetSideIconSpinnerForTesting());
  EXPECT_EQ(dialog->GetMessageForTesting()->GetText(),
            u"This file has sensitive data. Your organization "
            u"will let you save it to cloud storage or discard it");
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestWithDownloadsDelegateBypassWarning) {
  download::MockDownloadItem mock_download_item;
  auto* dialog =
      CreateContentAnalysisDialog(
          std::make_unique<ContentAnalysisDownloadsDelegate>(
              u"", u"", GURL(), true,
              base::BindOnce(&ContentAnalysisDialogPlainTests::OpenCallback,
                             base::Unretained(this)),
              base::BindOnce(&ContentAnalysisDialogPlainTests::DiscardCallback,
                             base::Unretained(this)),
              &mock_download_item,
              ContentAnalysisResponse::Result::TriggeredRule::
                  CustomRuleMessage(),
              u""),
          FinalContentAnalysisResult::WARNING)
          ->dialog_delegate_for_testing();

  EXPECT_EQ(0, times_open_called_);
  EXPECT_EQ(0, times_discard_called_);

  std::u16string test_user_justification = u"user's justification for bypass";
  dialog->SetJustificationForTesting(test_user_justification);
  dialog->AcceptDialogForTesting();
  EXPECT_EQ(1, times_open_called_);
  EXPECT_EQ(0, times_discard_called_);
  enterprise_connectors::ScanResult* stored_result =
      static_cast<enterprise_connectors::ScanResult*>(
          mock_download_item.GetUserData(
              enterprise_connectors::ScanResult::kKey));
  ASSERT_TRUE(stored_result);
  EXPECT_EQ(stored_result->user_justification, test_user_justification);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestWithDownloadsDelegateDiscardWarning) {
  auto* dialog =
      CreateContentAnalysisDialog(
          std::make_unique<ContentAnalysisDownloadsDelegate>(
              u"", u"", GURL(), false,
              base::BindOnce(&ContentAnalysisDialogPlainTests::OpenCallback,
                             base::Unretained(this)),
              base::BindOnce(&ContentAnalysisDialogPlainTests::DiscardCallback,
                             base::Unretained(this)),
              nullptr,
              ContentAnalysisResponse::Result::TriggeredRule::
                  CustomRuleMessage(),
              u""),
          FinalContentAnalysisResult::WARNING)
          ->dialog_delegate_for_testing();

  EXPECT_EQ(0, times_open_called_);
  EXPECT_EQ(0, times_discard_called_);

  dialog->CancelDialogForTesting();
  EXPECT_EQ(0, times_open_called_);
  EXPECT_EQ(1, times_discard_called_);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       TestWithDownloadsDelegateDiscardBlock) {
  auto* dialog =
      CreateContentAnalysisDialog(
          std::make_unique<ContentAnalysisDownloadsDelegate>(
              u"", u"", GURL(), false,
              base::BindOnce(&ContentAnalysisDialogPlainTests::OpenCallback,
                             base::Unretained(this)),
              base::BindOnce(&ContentAnalysisDialogPlainTests::DiscardCallback,
                             base::Unretained(this)),
              nullptr,
              ContentAnalysisResponse::Result::TriggeredRule::
                  CustomRuleMessage(),
              u""),
          FinalContentAnalysisResult::FAILURE)
          ->dialog_delegate_for_testing();

  EXPECT_EQ(0, times_open_called_);
  EXPECT_EQ(0, times_discard_called_);

  dialog->CancelDialogForTesting();
  EXPECT_EQ(0, times_open_called_);
  EXPECT_EQ(1, times_discard_called_);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       BypassJustificationLabelAndTextareaAccessibility) {
  std::unique_ptr<MockDelegate> delegate = std::make_unique<MockDelegate>();
  delegate->SetBypassRequiresJustification(true);
  auto* controller = CreateContentAnalysisDialog(
      std::move(delegate), FinalContentAnalysisResult::SUCCESS);
  controller->ShowResult(FinalContentAnalysisResult::WARNING);

  auto* dialog = GetDialogDelegate(controller);
  // We need the label and its `AXNodeData` to verify that the textarea's name
  // matches the name of the label, and that the textarea's labelledby id is
  // the accessible id of the label.
  auto* label = dialog->GetBypassJustificationLabelForTesting();
  EXPECT_TRUE(label);
  ui::AXNodeData label_data;
  label->GetViewAccessibility().GetAccessibleNodeData(&label_data);

  auto* textarea = dialog->GetBypassJustificationTextareaForTesting();
  EXPECT_TRUE(textarea);
  ui::AXNodeData textarea_data;
  textarea->GetViewAccessibility().GetAccessibleNodeData(&textarea_data);
  EXPECT_EQ(textarea_data.role, ax::mojom::Role::kTextField);
  EXPECT_EQ(textarea->GetViewAccessibility().GetCachedRole(),
            ax::mojom::Role::kTextField);
  EXPECT_EQ(
      textarea_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      label->GetViewAccessibility().GetCachedName());
  EXPECT_EQ(textarea_data.GetNameFrom(), ax::mojom::NameFrom::kRelatedElement);
  EXPECT_EQ(textarea_data.GetIntListAttribute(
                ax::mojom::IntListAttribute::kLabelledbyIds)[0],
            label_data.id);
  EXPECT_TRUE(textarea_data.HasState(ax::mojom::State::kEditable));
  EXPECT_FALSE(textarea_data.HasState(ax::mojom::State::kProtected));
  EXPECT_EQ(textarea_data.GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kActivate);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogPlainTests,
                       LatencyChangesAfterProlongedCount) {
  ContentAnalysisDialogController::SetDialogShownCountForTesting(0);
  EXPECT_EQ(ContentAnalysisDialogController::GetSuccessDialogTimeout(),
            base::Seconds(2));

  ContentAnalysisDialogController::SetDialogShownCountForTesting(1);
  EXPECT_EQ(ContentAnalysisDialogController::GetSuccessDialogTimeout(),
            base::Seconds(2));

  ContentAnalysisDialogController::SetDialogShownCountForTesting(2);
  EXPECT_EQ(ContentAnalysisDialogController::GetSuccessDialogTimeout(),
            base::Seconds(0));

  ContentAnalysisDialogController::SetDialogShownCountForTesting(0);
}

// Tests how the dialog lays out custom messages of different lengths, with
// `kEnterpriseCustomMessageImprovements` enabled or disabled.
class ContentAnalysisDialogLongCustomMessageTest
    : public ContentAnalysisDialogPlainTests,
      public testing::WithParamInterface<bool> {
 public:
  ContentAnalysisDialogLongCustomMessageTest() {
    scoped_feature_list_.InitWithFeatureState(
        kEnterpriseCustomMessageImprovements, scrollable_message());
  }

  bool scrollable_message() const { return GetParam(); }

  // Returns a message as long as the longest one an admin can set, 5,000
  // characters, ending with `kLinkText`.
  static std::u16string LongMessage() {
    std::u16string message;
    message.reserve(5000);
    for (int i = 0; i < 499; ++i) {
      message.append(u"Long text ");
    }
    message.append(kLinkText);
    CHECK_EQ(message.size(), 5000u);
    return message;
  }

  // Returns a delegate with `message`, with a link on the trailing
  // `kLinkText`.
  static std::unique_ptr<MockCustomMessageDelegate> CreateDelegate(
      const std::u16string& message,
      bool bypass_requires_justification = false) {
    CHECK(message.ends_with(kLinkText));
    auto delegate = std::make_unique<MockCustomMessageDelegate>(
        message,
        std::vector{std::pair{
            gfx::Range(message.size() - kLinkText.size(), message.size()),
            GURL("https://www.example.com")}});
    delegate->SetBypassRequiresJustification(bypass_requires_justification);
    return delegate;
  }

  // Shows a warning dialog with `message`, with a link on the trailing
  // `kLinkText`, and lays it out.
  ContentAnalysisDialogDelegate* ShowWarningDialog(
      const std::u16string& message,
      bool bypass_requires_justification = false) {
    auto* dialog = static_cast<ContentAnalysisDialogDelegate*>(
        CreateContentAnalysisDialog(
            CreateDelegate(message, bypass_requires_justification),
            FinalContentAnalysisResult::WARNING)
            ->dialog_delegate_for_testing());
    views::test::RunScheduledLayout(dialog->GetWidget());
    return dialog;
  }

  // Returns the maximum size the dialog host allows, enlarged by `widget`'s
  // top frame inset when provided to match
  // `constrained_window::UpdateWebContentsModalDialogPosition()`.
  gfx::Size GetMaxDialogSize(const views::Widget* widget = nullptr) {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    web_modal::WebContentsModalDialogHost* host =
        web_modal::WebContentsModalDialogManager::FromWebContents(web_contents)
            ->delegate()
            ->GetWebContentsModalDialogHost(web_contents);
    CHECK(host);
    gfx::Size max_size = host->GetMaximumDialogSize();
    if (widget && widget->non_client_view() &&
        widget->non_client_view()->frame_view()) {
      max_size.Enlarge(
          0, widget->non_client_view()->frame_view()->GetInsets().top());
    }
    return max_size;
  }

  // Makes the browser window tall enough to show the dialog at its uncapped
  // max message height, accounting for browser chrome and Wayland CSD insets,
  // capped by the display work area.
  void UseLargeBrowserWindow() {
    const gfx::Rect work_area =
        display::Screen::Get()
            ->GetDisplayNearestWindow(browser()->GetWindow()->GetNativeWindow())
            .work_area();
    const gfx::Rect current_bounds = browser()->GetWindow()->GetBounds();
    const gfx::Size host_size = GetMaxDialogSize();
    const int chrome_width =
        std::max(0, current_bounds.width() - host_size.width());
    const int chrome_height =
        std::max(0, current_bounds.height() - host_size.height());
    // Leave room for the dialog's header, padding, and buttons in addition to
    // MaxMessageHeight().
    constexpr int kNonMessageDialogHeightAllowance = 350;
    const gfx::Size target_size(
        std::min(work_area.width(),
                 std::max(1200, LargeWidth() + chrome_width)),
        std::min(work_area.height(), MaxMessageHeight() +
                                         kNonMessageDialogHeightAllowance +
                                         chrome_height));
    if (target_size.width() > current_bounds.width() ||
        target_size.height() > current_bounds.height()) {
      ui_test_utils::SetAndWaitForBounds(
          *browser(), gfx::Rect(work_area.origin(), target_size));
    }
  }

  // Makes the browser window as small as an 800x600 screen.
  void UseSmallBrowserWindow() {
    ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 800, 600));
  }

  // Expects the shown `dialog` to be inside the browser window and the
  // display's work area, with its buttons and justification field visible and
  // a few lines of the message showing.
  void ExpectDialogFitsInWindow(ContentAnalysisDialogDelegate* dialog) {
    views::Widget* widget = dialog->GetWidget();
    ASSERT_TRUE(widget);
    const gfx::Rect widget_bounds = widget->GetWindowBoundsInScreen();
    const gfx::Rect window_bounds = browser()->GetWindow()->GetBounds();
    EXPECT_TRUE(window_bounds.Contains(widget_bounds))
        << widget_bounds.ToString() << " not in " << window_bounds.ToString();
    const gfx::Rect work_area =
        display::Screen::Get()
            ->GetDisplayNearestWindow(widget->GetNativeWindow())
            .work_area();
    EXPECT_TRUE(work_area.Contains(widget_bounds))
        << widget_bounds.ToString() << " not in " << work_area.ToString();

    std::vector<views::View*> views_to_show = {dialog->GetCancelButton()};
    if (dialog->GetOkButton()) {
      views_to_show.push_back(dialog->GetOkButton());
    }
    if (dialog->GetBypassJustificationTextareaForTesting()) {
      views_to_show.push_back(
          dialog->GetBypassJustificationTextareaForTesting());
    }
    for (views::View* view : views_to_show) {
      ASSERT_TRUE(view);
      EXPECT_TRUE(view->IsDrawn());
      EXPECT_TRUE(widget_bounds.Contains(view->GetBoundsInScreen()))
          << view->GetBoundsInScreen().ToString() << " not in "
          << widget_bounds.ToString();
    }

    views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
    ASSERT_TRUE(scroll_view);
    EXPECT_GE(scroll_view->height(), 3 * kMessageLineHeight);
  }

  // Expects the message scroll view to be as tall as its max height, and the
  // max height to be the standard cap if the dialog fits in the browser window
  // with it, or otherwise lowered by just enough for the dialog to fit. Also
  // verifies the widget's actual laid-out bounds fit in the browser window.
  void ExpectMessageHeightFitsWindow(ContentAnalysisDialogDelegate* dialog) {
    views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
    ASSERT_TRUE(scroll_view);
    views::Widget* widget = dialog->GetWidget();
    ASSERT_TRUE(widget);
    const int dialog_height = widget->GetWindowBoundsInScreen().height();
    const int max_dialog_height = GetMaxDialogSize(widget).height();

    EXPECT_EQ(scroll_view->height(), scroll_view->GetMaxHeight());
    if (scroll_view->GetMaxHeight() == MaxMessageHeight()) {
      EXPECT_LE(dialog_height, max_dialog_height);
    } else {
      EXPECT_LT(scroll_view->GetMaxHeight(), MaxMessageHeight());
      EXPECT_EQ(dialog_height, max_dialog_height);
    }
    ExpectDialogFitsInWindow(dialog);
  }

  static int NormalWidth() {
    return views::LayoutProvider::Get()->GetDistanceMetric(
        views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH);
  }
  static int LargeWidth() {
    return views::LayoutProvider::Get()->GetDistanceMetric(
        views::DISTANCE_LARGE_MODAL_DIALOG_PREFERRED_WIDTH);
  }

  // The maximum height of the message scroll view.
  static int MaxMessageHeight() {
    return views::LayoutProvider::Get()->GetDistanceMetric(
        views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
  }

  // The width of the message column in a dialog of normal width: the dialog
  // width minus the side icon column and the trailing padding.
  static constexpr int kNormalMessageColumnWidth = 448 - 88 - 48;

  static constexpr std::u16string_view kLinkText = u"Learn more";

  // The line height of the message.
  static constexpr int kMessageLineHeight = 20;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       LongMessage) {
  UseLargeBrowserWindow();
  ContentAnalysisDialogDelegate* dialog = ShowWarningDialog(LongMessage());
  views::StyledLabel* message = dialog->GetMessageForTesting();
  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
  views::Widget* widget = dialog->GetWidget();
  ASSERT_TRUE(widget);

  if (!scrollable_message()) {
    // The message isn't in a scroll view and is laid out at its full height,
    // as before the feature.
    EXPECT_FALSE(scroll_view);
    EXPECT_FALSE(views::ScrollView::GetScrollViewForContents(message));
    EXPECT_EQ(dialog->fixed_width(), NormalWidth());
    EXPECT_EQ(message->height(), message->GetHeightForWidth(message->width()));
    EXPECT_GT(message->height(),
              views::LayoutProvider::Get()->GetDistanceMetric(
                  views::DISTANCE_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT));
    return;
  }

  ASSERT_TRUE(scroll_view);
  EXPECT_EQ(scroll_view, views::ScrollView::GetScrollViewForContents(message));

  // The dialog is shown with its final verdict, and the message would scroll
  // at the normal width, so it uses the large width. The message scrolls
  // inside a scroll view capped at the standard height of a scrollable area in
  // a modal dialog, or lower if needed to fit in the browser window.
  EXPECT_EQ(dialog->fixed_width(), LargeWidth());
  EXPECT_EQ(widget->client_view()->width(), LargeWidth());
  EXPECT_EQ(scroll_view->width(),
            LargeWidth() - (NormalWidth() - kNormalMessageColumnWidth));
  const int max_dialog_height = GetMaxDialogSize(widget).height();
  const int uncapped_dialog_height =
      widget->GetWindowBoundsInScreen().height() - scroll_view->height() +
      MaxMessageHeight();
  if (uncapped_dialog_height <= max_dialog_height) {
    EXPECT_EQ(scroll_view->GetMaxHeight(), MaxMessageHeight());
  } else {
    LOG(INFO) << "Display work area cannot fit uncapped dialog height ("
              << uncapped_dialog_height << " > " << max_dialog_height
              << "); skipping MaxMessageHeight() assertion.";
  }
  ExpectMessageHeightFitsWindow(dialog);
  EXPECT_GT(message->height(), MaxMessageHeight());
  EXPECT_TRUE(scroll_view->vertical_scroll_bar()->GetVisible());
  EXPECT_FALSE(scroll_view->horizontal_scroll_bar()->GetVisible());

  // The message fades out at the bottom, where there's more text.
  ASSERT_TRUE(scroll_view->layer());
  EXPECT_TRUE(scroll_view->layer()->HasGradientMask());

  // The message wraps to the width left next to the scroll bar, so no text is
  // cut off on the right.
  EXPECT_EQ(message->width(), scroll_view->GetVisibleRect().width());

  // The dialog height is bounded by the cap rather than by the message, and
  // both buttons are inside the dialog.
  const gfx::Rect widget_bounds = widget->GetWindowBoundsInScreen();
  EXPECT_LT(widget_bounds.height(), message->height());
  for (views::View* button :
       {static_cast<views::View*>(dialog->GetOkButton()),
        static_cast<views::View*>(dialog->GetCancelButton())}) {
    ASSERT_TRUE(button);
    EXPECT_TRUE(button->IsDrawn());
    EXPECT_TRUE(widget_bounds.Contains(button->GetBoundsInScreen()));
    EXPECT_FALSE(scroll_view->Contains(button));
  }

  // The message overflows, so the scroll view can be focused to scroll with
  // the keyboard. Views drops
  // non-focusable children of a focusable view from the accessibility tree, so
  // the scroll view takes the message as its name, and the label is ignored so
  // it isn't read twice where it would be kept (ChromeOS).
  // Browser tests can't rely on the widget being active, which focusing needs,
  // so key presses go straight to the scroll view.
  EXPECT_EQ(scroll_view->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
  EXPECT_TRUE(scroll_view->IsFocusable());
  ui::AXNodeData node_data;
  scroll_view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kIgnored));
  EXPECT_EQ(node_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            LongMessage());
  EXPECT_EQ(node_data.GetNameFrom(), ax::mojom::NameFrom::kRelatedElement);
  EXPECT_EQ(
      node_data.GetIntListAttribute(
          ax::mojom::IntListAttribute::kLabelledbyIds),
      std::vector<int32_t>{message->GetViewAccessibility().GetUniqueId()});
  EXPECT_TRUE(message->GetViewAccessibility().GetIsIgnored());
  EXPECT_EQ(scroll_view->CurrentOffset().y(), 0);
  EXPECT_TRUE(scroll_view->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_DOWN, ui::EF_NONE)));
  const float offset_after_key_press = scroll_view->CurrentOffset().y();
  EXPECT_GT(offset_after_key_press, 0);

  // The link at the end of the message still works, and scrolls into view the
  // way focusing it does.
  views::Link* link = message->GetFirstLinkForTesting();
  ASSERT_TRUE(link);
  link->ScrollViewToVisible();
  EXPECT_GT(scroll_view->CurrentOffset().y(), offset_after_key_press);
  EXPECT_TRUE(scroll_view->GetVisibleRect().Contains(link->bounds()));
  content::WebContentsAddedObserver new_tab_observer;
  message->ClickFirstLinkForTesting();
  EXPECT_EQ(GURL("https://www.example.com"),
            new_tab_observer.GetWebContents()->GetVisibleURL());
}

// A dialog that starts pending, with a short message, switches to the large
// width and scrolls the long message when the verdict comes back with it.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       PendingToLongMessage) {
  const std::u16string message = LongMessage();
  auto* controller =
      CreateContentAnalysisDialog(std::make_unique<MockCustomMessageDelegate>(
          message,
          std::vector{std::pair{
              gfx::Range(message.size() - kLinkText.size(), message.size()),
              GURL("https://www.example.com")}}));
  auto* dialog = static_cast<ContentAnalysisDialogDelegate*>(
      controller->dialog_delegate_for_testing());
  views::Widget* widget = dialog->GetWidget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(dialog->is_pending());
  EXPECT_EQ(dialog->fixed_width(), NormalWidth());

  controller->ShowResult(FinalContentAnalysisResult::WARNING);
  views::test::RunScheduledLayout(widget);
  ASSERT_TRUE(dialog->is_warning());

  if (!scrollable_message()) {
    EXPECT_EQ(dialog->fixed_width(), NormalWidth());
    return;
  }

  // The dialog switches to the large width, the message scrolls at the capped
  // height, and the buttons are still in the dialog.
  EXPECT_EQ(dialog->fixed_width(), LargeWidth());
  EXPECT_EQ(widget->client_view()->width(), LargeWidth());
  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  ExpectMessageHeightFitsWindow(dialog);
  EXPECT_TRUE(scroll_view->vertical_scroll_bar()->GetVisible());
  // The pending message fit, but the verdict's long message overflows, so the
  // scroll view becomes focusable and takes the new message as its name.
  EXPECT_EQ(scroll_view->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
  EXPECT_EQ(scroll_view->GetViewAccessibility().GetCachedName(), message);
  EXPECT_TRUE(
      dialog->GetMessageForTesting()->GetViewAccessibility().GetIsIgnored());
  const gfx::Rect widget_bounds = widget->GetWindowBoundsInScreen();
  for (views::View* button :
       {static_cast<views::View*>(dialog->GetOkButton()),
        static_cast<views::View*>(dialog->GetCancelButton())}) {
    ASSERT_TRUE(button);
    EXPECT_TRUE(button->IsDrawn());
    EXPECT_TRUE(widget_bounds.Contains(button->GetBoundsInScreen()));
  }
}

// A download block dialog that opens directly with its final verdict, as for
// a blocked download, uses the large width, scrolls a long message and keeps
// "Discard file" visible.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       DownloadBlockOpensWithLongMessage) {
  ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage rule;
  rule.add_message_segments()->set_text(base::UTF16ToUTF8(LongMessage()));
  download::MockDownloadItem item;
  auto* controller = new ContentAnalysisDialogController(
      std::make_unique<ContentAnalysisDownloadsDelegate>(
          u"file.txt", u"", GURL(), /*bypass_justification_required=*/false,
          base::DoNothing(), base::DoNothing(), &item, rule,
          l10n_util::GetStringFUTF16(
              IDS_DEEP_SCANNING_DIALOG_DOWNLOADS_SENSITIVE_DATA, u"file.txt")),
      /*is_cloud=*/true, browser()->GetTabStripModel()->GetActiveWebContents(),
      DeepScanAccessPoint::DOWNLOAD, /*files_count=*/1,
      FinalContentAnalysisResult::FAILURE, &item);
  auto* dialog = static_cast<ContentAnalysisDialogDelegate*>(
      controller->dialog_delegate_for_testing());
  views::Widget* widget = dialog->GetWidget();
  ASSERT_TRUE(widget);
  views::test::RunScheduledLayout(widget);
  ASSERT_TRUE(dialog->is_failure());

  views::MdTextButton* discard_button = dialog->GetCancelButton();
  ASSERT_TRUE(discard_button);
  EXPECT_EQ(discard_button->GetText(),
            l10n_util::GetStringUTF16(
                IDS_DEEP_SCANNING_DIALOG_DOWNLOADS_DISCARD_FILE_BUTTON));
  EXPECT_FALSE(dialog->GetOkButton());
  EXPECT_FALSE(dialog->GetLearnMoreLinkForTesting());

  if (!scrollable_message()) {
    EXPECT_EQ(dialog->fixed_width(), NormalWidth());
    return;
  }

  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  EXPECT_TRUE(scroll_view->vertical_scroll_bar()->GetVisible());
  ExpectMessageHeightFitsWindow(dialog);
  EXPECT_EQ(dialog->fixed_width(), LargeWidth());
  EXPECT_EQ(widget->client_view()->width(), LargeWidth());
  EXPECT_TRUE(discard_button->IsDrawn());
  EXPECT_TRUE(widget->GetWindowBoundsInScreen().Contains(
      discard_button->GetBoundsInScreen()));
}

// With the feature, the dialog has 16 DIP more space between the message area
// and the buttons.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       SpaceAboveButtons) {
  ContentAnalysisDialogDelegate* dialog = ShowWarningDialog(LongMessage());
  views::View* contents = dialog->GetContentsView();
  const int expected_padding = scrollable_message() ? 26 : 10;
  EXPECT_EQ(views::AsViewClass<views::BoxLayoutView>(contents)
                ->GetInsideBorderInsets()
                .bottom(),
            expected_padding);

  // The gap from the bottom of the message area to the buttons includes the
  // padding.
  const int message_area_bottom =
      contents->children().back()->GetBoundsInScreen().bottom();
  const int gap =
      dialog->GetCancelButton()->GetBoundsInScreen().y() - message_area_bottom;
  EXPECT_GE(gap, expected_padding);
  if (!scrollable_message()) {
    EXPECT_LT(gap, 26);
  }
}

// In a browser window as small as an 800x600 screen, a dialog shown with a
// long message lowers the message's max height so the dialog and its buttons
// fit in the window.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       LongMessageInSmallWindow) {
  UseSmallBrowserWindow();
  ContentAnalysisDialogDelegate* dialog = ShowWarningDialog(LongMessage());
  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
  if (!scrollable_message()) {
    EXPECT_FALSE(scroll_view);
    return;
  }

  ASSERT_TRUE(scroll_view);
  EXPECT_EQ(dialog->fixed_width(), LargeWidth());
  EXPECT_LT(scroll_view->GetMaxHeight(), MaxMessageHeight());
  ExpectMessageHeightFitsWindow(dialog);
  EXPECT_TRUE(scroll_view->vertical_scroll_bar()->GetVisible());
  EXPECT_EQ(scroll_view->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
  ExpectDialogFitsInWindow(dialog);
}

// A warning dialog with a long message and a justification field fits in a
// small browser window, with the justification field and buttons visible.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       LongMessageWithJustificationInSmallWindow) {
  UseSmallBrowserWindow();
  ContentAnalysisDialogDelegate* dialog =
      ShowWarningDialog(LongMessage(), /*bypass_requires_justification=*/true);
  ASSERT_TRUE(dialog->GetBypassJustificationTextareaForTesting());
  if (!scrollable_message()) {
    EXPECT_FALSE(dialog->GetMessageScrollViewForTesting());
    return;
  }

  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  EXPECT_LT(scroll_view->GetMaxHeight(), MaxMessageHeight());
  ExpectMessageHeightFitsWindow(dialog);
  EXPECT_TRUE(scroll_view->vertical_scroll_bar()->GetVisible());
  ExpectDialogFitsInWindow(dialog);
}

// A pending dialog in a small browser window that gets a long message with its
// verdict switches to the large width and fits in the window.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       PendingToLongMessageInSmallWindow) {
  UseSmallBrowserWindow();
  auto* controller = CreateContentAnalysisDialog(CreateDelegate(LongMessage()));
  auto* dialog = GetDialogDelegate(controller);
  views::Widget* widget = dialog->GetWidget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(dialog->is_pending());
  EXPECT_EQ(dialog->fixed_width(), NormalWidth());

  controller->ShowResult(FinalContentAnalysisResult::WARNING);
  views::test::RunScheduledLayout(widget);
  ASSERT_TRUE(dialog->is_warning());

  if (!scrollable_message()) {
    EXPECT_EQ(dialog->fixed_width(), NormalWidth());
    return;
  }

  EXPECT_EQ(dialog->fixed_width(), LargeWidth());
  EXPECT_EQ(widget->client_view()->width(), LargeWidth());
  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();
  ASSERT_TRUE(scroll_view);
  EXPECT_LT(scroll_view->GetMaxHeight(), MaxMessageHeight());
  ExpectMessageHeightFitsWindow(dialog);
  EXPECT_TRUE(scroll_view->vertical_scroll_bar()->GetVisible());
  EXPECT_EQ(scroll_view->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
  ExpectDialogFitsInWindow(dialog);
}

// A medium-long message that fits under MaxMessageHeight() at normal width
// still widens to LargeWidth() when FitDialogToWindow() shrinks the scroll
// view in a small window enough to make it scroll.
IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       MediumMessageWidensInSmallWindow) {
  UseSmallBrowserWindow();
  std::u16string message;
  for (int i = 0; i < 65; ++i) {
    message.append(u"Long text ");
  }
  message.append(kLinkText);

  ContentAnalysisDialogDelegate* dialog =
      ShowWarningDialog(message, /*bypass_requires_justification=*/true);
  if (!scrollable_message()) {
    EXPECT_EQ(dialog->fixed_width(), NormalWidth());
    return;
  }

  views::StyledLabel* label = dialog->GetMessageForTesting();
  ASSERT_TRUE(label);
  ASSERT_LT(label->GetHeightForWidth(kNormalMessageColumnWidth),
            MaxMessageHeight());

  views::Widget* widget = dialog->GetWidget();
  ASSERT_TRUE(widget);
  EXPECT_EQ(dialog->fixed_width(), LargeWidth());
  EXPECT_EQ(widget->client_view()->width(), LargeWidth());
  ExpectDialogFitsInWindow(dialog);
}

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogLongCustomMessageTest,
                       ShortMessage) {
  ContentAnalysisDialogDelegate* dialog =
      ShowWarningDialog(base::StrCat({u"Short message. ", kLinkText}));
  views::StyledLabel* message = dialog->GetMessageForTesting();
  views::ScrollView* scroll_view = dialog->GetMessageScrollViewForTesting();

  // A short message keeps the normal width either way.
  EXPECT_EQ(dialog->fixed_width(), NormalWidth());
  if (!scrollable_message()) {
    EXPECT_FALSE(scroll_view);
    return;
  }

  // A short message fits, so the scroll view is shorter than the cap (it is
  // only as tall as its table row, which the side icon can make taller than
  // the message) and shows no scroll bar. It isn't focusable and has no name,
  // so screen readers read the label as usual.
  ASSERT_TRUE(scroll_view);
  EXPECT_LT(scroll_view->height(), scroll_view->GetMaxHeight());
  EXPECT_GE(scroll_view->height(), message->height());
  EXPECT_FALSE(scroll_view->vertical_scroll_bar()->GetVisible());
  EXPECT_EQ(scroll_view->GetFocusBehavior(), views::View::FocusBehavior::NEVER);
  EXPECT_FALSE(scroll_view->GetViewAccessibility().IsAccessibilityFocusable());
  EXPECT_TRUE(scroll_view->GetViewAccessibility().GetCachedName().empty());
  ui::AXNodeData message_data;
  message->GetViewAccessibility().GetAccessibleNodeData(&message_data);
  EXPECT_FALSE(message_data.HasState(ax::mojom::State::kIgnored));
  EXPECT_EQ(
      message_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      message->GetText());
  EXPECT_FALSE(scroll_view->layer() && scroll_view->layer()->HasGradientMask());
  EXPECT_EQ(scroll_view->width(), kNormalMessageColumnWidth);
}

INSTANTIATE_TEST_SUITE_P(,
                         ContentAnalysisDialogLongCustomMessageTest,
                         /*scrollable_message=*/testing::Bool());

class ContentAnalysisDialogUiTest
    : public DialogBrowserTest,
      public testing::WithParamInterface<
          std::tuple<bool, bool, bool, FinalContentAnalysisResult>> {
 public:
  ContentAnalysisDialogUiTest() {
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(kNoDelay);
  }

  ContentAnalysisDialogUiTest(const ContentAnalysisDialogUiTest&) = delete;
  ContentAnalysisDialogUiTest& operator=(const ContentAnalysisDialogUiTest&) =
      delete;
  ~ContentAnalysisDialogUiTest() override = default;

  bool custom_message_provided() const { return std::get<0>(GetParam()); }
  bool custom_url_provided() const { return std::get<1>(GetParam()); }
  bool bypass_justification_enabled() const { return std::get<2>(GetParam()); }
  FinalContentAnalysisResult final_result() const {
    return std::get<3>(GetParam());
  }

  std::u16string get_custom_message() {
    return custom_message_provided() ? u"Admin comment" : u"";
  }

  GURL get_custom_url() {
    return custom_url_provided() ? GURL("http://learn-more-url.com/") : GURL();
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    auto delegate = std::make_unique<ContentAnalysisDownloadsDelegate>(
        u"File Name", get_custom_message(), get_custom_url(),
        bypass_justification_enabled(), base::DoNothing(), base::DoNothing(),
        nullptr,
        ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
        u"");

    // This ctor ends up calling into constrained_window to show itself, in a
    // way that relinquishes its ownership. Because of this, new it here and
    // let it be deleted by the constrained_window code.
    new ContentAnalysisDialogController(
        std::move(delegate), true,
        browser()->GetTabStripModel()->GetActiveWebContents(),
        DeepScanAccessPoint::DOWNLOAD, 1, final_result());
  }
};

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogUiTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ContentAnalysisDialogUiTest,
    testing::Combine(
        /*custom_message_exists*/ testing::Bool(),
        /*custom_url_exists*/ testing::Bool(),
        /*bypass_justification_enabled*/ testing::Bool(),
        testing::Values(FinalContentAnalysisResult::WARNING)));

// For non-WARNING results, we don't need to test every combination of
// custom messages and URLs. A single combination is sufficient to verify
// that the dialog UI renders correctly for these specific states.
INSTANTIATE_TEST_SUITE_P(
    DifferentResults,
    ContentAnalysisDialogUiTest,
    testing::Combine(
        /*custom_message_exists*/ testing::Values(true),
        /*custom_url_exists*/ testing::Values(true),
        /*bypass_justification_enabled*/ testing::Values(true),
        testing::Values(FinalContentAnalysisResult::FAILURE,
                        FinalContentAnalysisResult::FAIL_CLOSED,
                        FinalContentAnalysisResult::LARGE_FILES,
                        FinalContentAnalysisResult::ENCRYPTED_FILES)));

// Pixel tests for a block dialog with custom messages of different lengths,
// with `kEnterpriseCustomMessageImprovements` enabled.
enum class CustomMessageLength { kShort, kLong };

class ContentAnalysisDialogCustomMessagePixelTest
    : public DialogBrowserTest,
      public testing::WithParamInterface<CustomMessageLength> {
 public:
  ContentAnalysisDialogCustomMessagePixelTest() {
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(kNoDelay);
  }

  std::u16string GetCustomMessage() const {
    switch (GetParam()) {
      case CustomMessageLength::kShort:
        return u"Short custom message.";
      case CustomMessageLength::kLong: {
        std::u16string message;
        message.reserve(5000);
        for (int i = 0; i < 500; ++i) {
          message.append(u"Long text ");
        }
        return message;
      }
    }
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    auto delegate = std::make_unique<ContentAnalysisDownloadsDelegate>(
        u"File Name", GetCustomMessage(), GURL(),
        /*bypass_justification_required=*/false, base::DoNothing(),
        base::DoNothing(), nullptr,
        ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
        l10n_util::GetStringFUTF16(
            IDS_DEEP_SCANNING_DIALOG_DOWNLOADS_SENSITIVE_DATA, u"file.txt"));

    // The controller is deleted by the constrained_window code.
    new ContentAnalysisDialogController(
        std::move(delegate), true,
        browser()->GetTabStripModel()->GetActiveWebContents(),
        DeepScanAccessPoint::DOWNLOAD, 1, FinalContentAnalysisResult::FAILURE);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      kEnterpriseCustomMessageImprovements};
};

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogCustomMessagePixelTest,
                       InvokeUi_default) {
  set_baseline("8849869");
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ContentAnalysisDialogCustomMessagePixelTest,
    testing::Values(CustomMessageLength::kShort, CustomMessageLength::kLong),
    [](const testing::TestParamInfo<CustomMessageLength>& info) {
      return info.param == CustomMessageLength::kShort ? "ShortMessage"
                                                       : "LongMessage";
    });

class ContentAnalysisDialogCustomRuleMessageUiTest
    : public ContentAnalysisDialogUiTest {
 public:
  ContentAnalysisDialogCustomRuleMessageUiTest() {
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(kNoDelay);
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage
        custom_rule_message = CreateSampleCustomRuleMessage(
            u"Admin rule message", get_custom_url().GetContent());
    auto delegate = std::make_unique<ContentAnalysisDownloadsDelegate>(
        u"File Name", get_custom_message(), get_custom_url(),
        bypass_justification_enabled(), base::DoNothing(), base::DoNothing(),
        nullptr, custom_rule_message, u"");

    // This ctor ends up calling into constrained_window to show itself, in a
    // way that relinquishes its ownership. Because of this, new it here and
    // let it be deleted by the constrained_window code.
    new ContentAnalysisDialogController(
        std::move(delegate), true,
        browser()->GetTabStripModel()->GetActiveWebContents(),
        DeepScanAccessPoint::DOWNLOAD, 1, final_result());
  }

 private:
  base::test::ScopedFeatureList scoped_features;
};

IN_PROC_BROWSER_TEST_P(ContentAnalysisDialogCustomRuleMessageUiTest,
                       InvokeUi_default) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ContentAnalysisDialogCustomRuleMessageUiTest,
    testing::Combine(
        /*custom_message_exists*/ testing::Bool(),
        /*custom_url_exists*/ testing::Bool(),
        /*bypass_justification_enabled*/ testing::Bool(),
        testing::Values(FinalContentAnalysisResult::WARNING)));

// For non-WARNING results, we don't need to test every combination of
// custom messages and URLs. A single combination is sufficient to verify
// that the dialog UI renders correctly for these specific states.
INSTANTIATE_TEST_SUITE_P(
    DifferentResults,
    ContentAnalysisDialogCustomRuleMessageUiTest,
    testing::Combine(
        /*custom_message_exists*/ testing::Values(true),
        /*custom_url_exists*/ testing::Values(true),
        /*bypass_justification_enabled*/ testing::Values(true),
        testing::Values(FinalContentAnalysisResult::FAILURE,
                        FinalContentAnalysisResult::FAIL_CLOSED,
                        FinalContentAnalysisResult::LARGE_FILES,
                        FinalContentAnalysisResult::ENCRYPTED_FILES)));

class ContentAnalysisDialogDownloadObserverTest
    : public test::DeepScanningBrowserTestBase,
      public ContentAnalysisDialogController::TestObserver {
 public:
  ContentAnalysisDialogDownloadObserverTest() {
    ContentAnalysisDialogController::SetObserverForTesting(this);
  }

  void ConstructorCalled(ContentAnalysisDialogDelegateBase* dialog,
                         base::TimeTicks timestamp) override {
    ctor_called_ = true;
  }

  void ViewsFirstShown(ContentAnalysisDialogDelegateBase* dialog,
                       base::TimeTicks timestamp) override {
    std::move(views_first_shown_closure_).Run();
  }

  void DestructorCalled(ContentAnalysisDialogDelegateBase* dialog) override {
    std::move(dtor_called_closure_).Run();
  }

 protected:
  bool ctor_called_ = false;
  base::OnceClosure views_first_shown_closure_;
  base::OnceClosure dtor_called_closure_;
};

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       DownloadOpened) {
  download::MockDownloadItem mock_download_item;
  base::RunLoop show_run_loop;
  views_first_shown_closure_ = show_run_loop.QuitClosure();

  new ContentAnalysisDialogController(
      std::make_unique<ContentAnalysisDownloadsDelegate>(
          u"", u"", GURL(), true,
          /* open_file_callback */ base::DoNothing(),
          /* discard_callback */ base::DoNothing(), &mock_download_item,
          ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
          u""),
      true, browser()->GetTabStripModel()->GetActiveWebContents(),
      DeepScanAccessPoint::DOWNLOAD, /* file_count */ 1,
      FinalContentAnalysisResult::WARNING, &mock_download_item);

  show_run_loop.Run();

  EXPECT_TRUE(ctor_called_);

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();

  mock_download_item.NotifyObserversDownloadOpened();
  dtor_run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       DownloadUpdated) {
  download::MockDownloadItem mock_download_item;
  base::RunLoop show_run_loop;
  views_first_shown_closure_ = show_run_loop.QuitClosure();

  new ContentAnalysisDialogController(
      std::make_unique<ContentAnalysisDownloadsDelegate>(
          u"", u"", GURL(), true,
          /* open_file_callback */ base::DoNothing(),
          /* discard_callback */ base::DoNothing(), &mock_download_item,
          ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
          u""),
      true, browser()->GetTabStripModel()->GetActiveWebContents(),
      DeepScanAccessPoint::DOWNLOAD, /* file_count */ 1,
      FinalContentAnalysisResult::WARNING, &mock_download_item);

  show_run_loop.Run();

  EXPECT_TRUE(ctor_called_);

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();

  // Randomly updating the download should not close the dialog.
  EXPECT_CALL(mock_download_item, GetDangerType())
      .WillOnce(testing::Return(download::DOWNLOAD_DANGER_TYPE_ASYNC_SCANNING));
  mock_download_item.NotifyObserversDownloadUpdated();
  EXPECT_FALSE(dtor_run_loop.AnyQuitCalled());

  // Updating the download with a user validation results in the dialog closing.
  EXPECT_CALL(mock_download_item, GetDangerType())
      .WillOnce(testing::Return(download::DOWNLOAD_DANGER_TYPE_USER_VALIDATED));
  mock_download_item.NotifyObserversDownloadUpdated();
  dtor_run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       DownloadDestroyed) {
  auto mock_download_item = std::make_unique<download::MockDownloadItem>();
  base::RunLoop show_run_loop;
  views_first_shown_closure_ = show_run_loop.QuitClosure();

  new ContentAnalysisDialogController(
      std::make_unique<ContentAnalysisDownloadsDelegate>(
          u"", u"", GURL(), true,
          /* open_file_callback */ base::DoNothing(),
          /* discard_callback */ base::DoNothing(), mock_download_item.get(),
          ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
          u""),
      true, browser()->GetTabStripModel()->GetActiveWebContents(),
      DeepScanAccessPoint::DOWNLOAD, /* file_count */ 1,
      FinalContentAnalysisResult::WARNING, mock_download_item.get());

  show_run_loop.Run();

  EXPECT_TRUE(ctor_called_);

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();

  mock_download_item.reset();
  dtor_run_loop.Run();
}

// Regression test: the controller must delete itself if its WebContents is
// destroyed while the scan is pending and before the delayed dialog is shown.
IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       WebContentsDestroyedBeforeDialogShown) {
  ContentAnalysisDialogController::SetShowDialogDelayForTesting(base::Hours(1));
  download::MockDownloadItem mock_download_item;
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  new ContentAnalysisDialogController(
      std::make_unique<ContentAnalysisDownloadsDelegate>(
          u"", u"", GURL(), true,
          /* open_file_callback */ base::DoNothing(),
          /* discard_callback */ base::DoNothing(), &mock_download_item,
          ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
          u""),
      true, contents, DeepScanAccessPoint::DOWNLOAD, /* file_count */ 1,
      FinalContentAnalysisResult::SUCCESS);

  EXPECT_TRUE(ctor_called_);

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();

  // Add a tab to keep the browser alive, then close the scanned one.
  ASSERT_TRUE(
      AddTabAtIndex(0, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  contents->Close();
  dtor_run_loop.Run();
}

// Creates a controller for a pending upload scan of `contents`.
ContentAnalysisDialogController* CreatePendingUploadController(
    content::WebContents* contents,
    download::DownloadItem* download_item,
    bool allow_input_until_dialog_shown) {
  return new ContentAnalysisDialogController(
      std::make_unique<ContentAnalysisDownloadsDelegate>(
          u"", u"", GURL(), true,
          /* open_file_callback */ base::DoNothing(),
          /* discard_callback */ base::DoNothing(), download_item,
          ContentAnalysisResponse::Result::TriggeredRule::CustomRuleMessage(),
          u""),
      /*is_cloud=*/true, contents, DeepScanAccessPoint::UPLOAD,
      /*files_count=*/1, FinalContentAnalysisResult::SUCCESS,
      /*download_item=*/nullptr, allow_input_until_dialog_shown);
}

// By default, input is ignored from the start of the scan, before the delayed
// pending dialog is shown.
IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       InputIgnoredBeforeDialogShown) {
  ContentAnalysisDialogController::SetShowDialogDelayForTesting(base::Hours(1));
  download::MockDownloadItem mock_download_item;
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  auto* controller = CreatePendingUploadController(
      contents, &mock_download_item, /*allow_input_until_dialog_shown=*/false);
  EXPECT_TRUE(ctor_called_);
  EXPECT_TRUE(contents->ShouldIgnoreInputEventsForTesting());

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();
  controller->ShowResult(FinalContentAnalysisResult::SUCCESS);
  dtor_run_loop.Run();
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());
}

// With `allow_input_until_dialog_shown`, input is only ignored once the
// delayed pending dialog is shown.
IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       AllowInputUntilDialogShown) {
  ContentAnalysisDialogController::SetShowDialogDelayForTesting(kSmallDelay);
  download::MockDownloadItem mock_download_item;
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  base::RunLoop show_run_loop;
  views_first_shown_closure_ = show_run_loop.QuitClosure();

  auto* controller = CreatePendingUploadController(
      contents, &mock_download_item, /*allow_input_until_dialog_shown=*/true);
  EXPECT_TRUE(ctor_called_);
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());

  show_run_loop.Run();
  EXPECT_TRUE(controller->dialog_delegate_for_testing()->is_pending());
  EXPECT_TRUE(contents->ShouldIgnoreInputEventsForTesting());

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();
  controller->dialog_delegate_for_testing()->CancelDialogForTesting();
  dtor_run_loop.Run();
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());
}

// With `allow_input_until_dialog_shown`, input is never ignored if the scan
// succeeds before the delayed pending dialog is shown.
IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogDownloadObserverTest,
                       AllowInputUntilDialogShownSuccessBeforeDialog) {
  ContentAnalysisDialogController::SetShowDialogDelayForTesting(base::Hours(1));
  download::MockDownloadItem mock_download_item;
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  bool shown = false;
  views_first_shown_closure_ =
      base::BindLambdaForTesting([&shown]() { shown = true; });

  auto* controller = CreatePendingUploadController(
      contents, &mock_download_item, /*allow_input_until_dialog_shown=*/true);
  EXPECT_TRUE(ctor_called_);
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());

  base::RunLoop dtor_run_loop;
  dtor_called_closure_ = dtor_run_loop.QuitClosure();
  controller->ShowResult(FinalContentAnalysisResult::SUCCESS);
  EXPECT_FALSE(contents->ShouldIgnoreInputEventsForTesting());
  dtor_run_loop.Run();
  EXPECT_FALSE(shown);
}

using ContentAnalysisDialogCopyJustificationBrowserTest =
    test::DeepScanningBrowserTestBase;

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogCopyJustificationBrowserTest,
                       ShowJustificationDialogAndCancel) {
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), "copy text");
  data.settings.tags["dlp"].requires_justification = true;
  class TestDelegate
      : public enterprise_connectors::test::FakeContentAnalysisDelegate {
   public:
    using FakeContentAnalysisDelegate::FakeContentAnalysisDelegate;
    bool BypassRequiresJustification() const override { return true; }
  };

  base::RunLoop run_loop;
  bool callback_called = false;

  auto* delegate = new TestDelegate(
      run_loop.QuitClosure(),
      base::BindRepeating([](const std::string&, const base::FilePath&) {
        return enterprise_connectors::test::FakeContentAnalysisDelegate::
            SuccessfulResponse({"dlp"});
      }),
      "dm_token", browser()->GetTabStripModel()->GetActiveWebContents(),
      std::move(data),
      base::BindLambdaForTesting(
          [&callback_called](
              const enterprise_connectors::ContentAnalysisDelegate::Data& data,
              enterprise_connectors::ContentAnalysisDelegate::Result& result) {
            callback_called = true;
            ASSERT_EQ(result.text_results.size(), 1u);
            // Verify that cancelling the dialog correctly blocks the data.
            EXPECT_FALSE(result.text_results[0]);
          }),
      enterprise_connectors::DeepScanAccessPoint::COPY);

  auto* controller = enterprise_connectors::ContentAnalysisDialogController::
      ShowForCopyJustification(
          browser()->GetTabStripModel()->GetActiveWebContents(),
          base::WrapUnique(delegate));
  auto* active_dialog = controller->dialog_delegate_for_testing();

  ASSERT_TRUE(active_dialog);
  EXPECT_TRUE(active_dialog->is_warning());

  // Cancel the dialog.
  active_dialog->CancelDialogForTesting();
  run_loop.Run();
  EXPECT_TRUE(callback_called);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogCopyJustificationBrowserTest,
                       ShowJustificationDialogAndTriggerAccept) {
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), "copy text");
  data.settings.tags["dlp"].requires_justification = true;

  class TestDelegate
      : public enterprise_connectors::test::FakeContentAnalysisDelegate {
   public:
    using FakeContentAnalysisDelegate::FakeContentAnalysisDelegate;
    bool BypassRequiresJustification() const override { return true; }
    void BypassWarnings(
        std::optional<std::u16string> user_justification) override {
      std::fill(GetResultForTesting().text_results.begin(),
                GetResultForTesting().text_results.end(), true);
      RunCallbackForTesting();
    }
  };

  bool callback_called = false;
  base::RunLoop run_loop;
  auto* delegate = new TestDelegate(
      run_loop.QuitClosure(),
      base::BindRepeating([](const std::string&, const base::FilePath&) {
        return enterprise_connectors::test::FakeContentAnalysisDelegate::
            SuccessfulResponse({"dlp"});
      }),
      "dm_token", browser()->GetTabStripModel()->GetActiveWebContents(),
      std::move(data),
      base::BindLambdaForTesting(
          [&callback_called](
              const enterprise_connectors::ContentAnalysisDelegate::Data& data,
              enterprise_connectors::ContentAnalysisDelegate::Result& result) {
            callback_called = true;
            ASSERT_EQ(result.text_results.size(), 1u);
            EXPECT_TRUE(result.text_results[0]);
          }),
      enterprise_connectors::DeepScanAccessPoint::COPY);

  auto* controller = enterprise_connectors::ContentAnalysisDialogController::
      ShowForCopyJustification(
          browser()->GetTabStripModel()->GetActiveWebContents(),
          base::WrapUnique(delegate));
  auto* active_dialog = static_cast<ContentAnalysisDialogDelegate*>(
      controller->dialog_delegate_for_testing());

  ASSERT_TRUE(active_dialog);
  EXPECT_TRUE(active_dialog->is_warning());
  EXPECT_FALSE(
      active_dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  active_dialog->SetJustificationForTesting(u"My justification text");
  EXPECT_TRUE(
      active_dialog->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // Accept the dialog.
  active_dialog->AcceptDialogForTesting();
  run_loop.Run();
  EXPECT_TRUE(callback_called);
}

class ContentAnalysisDialogCopyJustificationUiTest : public DialogBrowserTest {
 public:
  ContentAnalysisDialogCopyJustificationUiTest() {
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(kNoDelay);
  }

  void ShowUi(const std::string& name) override {
    delegate_ = std::make_unique<MockDelegate>();
    delegate_->SetBypassRequiresJustification(true);
    ContentAnalysisDialogController::ShowForCopyJustification(
        browser()->GetTabStripModel()->GetActiveWebContents(),
        std::move(delegate_));
  }

  void DismissUi() override {
    web_modal::WebContentsModalDialogManager* manager =
        web_modal::WebContentsModalDialogManager::FromWebContents(
            browser()->GetTabStripModel()->GetActiveWebContents());
    if (manager) {
      manager->CloseAllDialogs();
    }
  }

 protected:
  class MockDelegate : public ContentAnalysisDelegateBase {
   public:
    ~MockDelegate() override = default;
    void BypassWarnings(
        std::optional<std::u16string> user_justification) override {}
    void Cancel(bool warning) override {}

    std::optional<std::u16string> GetCustomMessage() const override {
      return std::nullopt;
    }
    std::optional<GURL> GetCustomLearnMoreUrl() const override {
      return std::nullopt;
    }
    std::optional<std::vector<std::pair<gfx::Range, GURL>>>
    GetCustomRuleMessageRanges() const override {
      return std::nullopt;
    }
    bool BypassRequiresJustification() const override {
      return bypass_requires_justification_;
    }
    std::u16string GetBypassJustificationLabel() const override {
      return l10n_util::GetStringUTF16(
          IDS_DEEP_SCANNING_DIALOG_COPY_BYPASS_JUSTIFICATION_LABEL);
    }
    std::optional<std::u16string> OverrideCancelButtonText() const override {
      return std::nullopt;
    }
    std::optional<std::u16string> GetFilename() const override {
      return std::nullopt;
    }
    void SetBypassRequiresJustification(bool value) {
      bypass_requires_justification_ = value;
    }

   private:
    bool bypass_requires_justification_ = false;
  };

  std::unique_ptr<MockDelegate> delegate_;
};

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogCopyJustificationUiTest, InvokeUi) {
  ShowAndVerifyUi();
}

}  // namespace enterprise_connectors
