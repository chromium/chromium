// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shortcuts/shortcut_icon_generator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/web_apps/progress_delay.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_flow_dialog_delegate.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_options_view.h"
#include "chrome/browser/ui/views/web_apps/web_app_views_utils.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_pref_guardrails.h"
#include "chrome/browser/web_applications/web_app_screenshot_fetcher.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/vector_icons/vector_icons.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/installable/ml_install_operation_tracker.h"
#include "components/webapps/browser/installable/ml_installability_promoter.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/text_elider.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/dialog_test.h"
#include "ui/views/test/mock_activation_controller.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace web_app {

namespace {

int GetTimesToAcceptDialog(const std::string& name, InstallOsType os_type) {
  if (name == "Intro") {
    return 0;
  } else if (name == "InstallOptions") {
    return 1;
  } else if (name == "Progress") {
    // Adjust the click count for `kOther` because the `InstallOptions` step is
    // skipped on this OS.
    return os_type == InstallOsType::kOther ? 1 : 2;
  } else if (name == "Successful") {
    return os_type == InstallOsType::kOther ? 1 : 2;
  }

  NOTREACHED();
}

// The number of times the dialog could be accepted before the dialog closes.
const int kAcceptsBeforeClosure = 3;

}  // namespace

class TestWebAppScreenshotFetcher : public WebAppScreenshotFetcher {
 public:
  TestWebAppScreenshotFetcher() = default;
  ~TestWebAppScreenshotFetcher() override = default;

  void GetScreenshot(
      int index,
      base::OnceCallback<void(SkBitmap bitmap,
                              std::optional<std::u16string> label)> callback)
      override {
    // Green "screenshot" image for test.
    SkBitmap bitmap;
    bitmap.allocN32Pixels(sizes_[index].width(), sizes_[index].height());
    bitmap.eraseColor(SK_ColorGREEN);
    std::move(callback).Run(std::move(bitmap),
                            std::u16string(u"Test Screenshot"));
  }

  const std::vector<gfx::Size>& GetScreenshotSizes() override { return sizes_; }

  base::WeakPtr<WebAppScreenshotFetcher> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  std::vector<gfx::Size> sizes_ = {gfx::Size(400, 300), gfx::Size(400, 300),
                                   gfx::Size(400, 300)};
  base::WeakPtrFactory<TestWebAppScreenshotFetcher> weak_ptr_factory_{this};
};

using WebAppInstallDialogTestParams =
    std::tuple<InstallOsType, InstallDialogType>;

class WebAppInstallDialogBrowserTest
    : public DialogBrowserTest,
      public testing::WithParamInterface<WebAppInstallDialogTestParams> {
 public:
  WebAppInstallDialogBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kWebAppInstallDialogWinPin);
  }
  WebAppInstallDialogBrowserTest(const WebAppInstallDialogBrowserTest&) =
      delete;
  WebAppInstallDialogBrowserTest& operator=(
      const WebAppInstallDialogBrowserTest&) = delete;

  void SetUp() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_ =
        std::make_unique<views::test::MockActivationController>();
#endif
    DialogBrowserTest::SetUp();
  }

  void TearDownOnMainThread() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_.reset();
#endif
    DialogBrowserTest::TearDownOnMainThread();
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    InstallOsType os_type = GetOsType();
    InstallDialogType dialog_type = GetDialogType();
    auto install_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(start_url_);
    install_info->title = u"Test App";
    auto icon = ::shortcuts::GenerateBitmap(kIconSize, u"A");
    install_info->icon_bitmaps.any[kIconSize] = icon;
    install_info->trusted_icon_bitmaps.any[kIconSize] = icon;
    install_info->description = u"This is a test app";

    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         "WebAppInstallFlowDialog");

    auto* promoter = webapps::MLInstallabilityPromoter::FromWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents());
    auto install_tracker = promoter->RegisterCurrentInstallForWebContents(
        webapps::WebappInstallSource::MENU_BROWSER_TAB);

    std::optional<ui::ImageModel> folder_image_model;
    std::optional<std::u16string> folder_label;
    // TODO(crbug.com/513311056): Mac uses the folder icon from the OS. Because
    // screenshot tests are only built on Windows, we have to use a placeholder
    // or skip these tests. We should explore the options for making Mac tests
    // more robust.
    if (os_type == InstallOsType::kMac) {
      folder_image_model = ui::ImageModel::FromVectorIcon(
          vector_icons::kFolderChromeRefreshOldIcon, ui::kColorIcon,
          kLargeImageSize);
      folder_label = folder_label_override_.value_or(u"Test Folder");
    }

    delegate_ = WebAppInstallFlowDialogDelegate::Show(
        browser()->GetTabStripModel()->GetActiveWebContents(),
        std::move(install_info), std::move(install_tracker),
        base::BindOnce(&WebAppInstallDialogBrowserTest::OnDialogCompleted,
                       weak_ptr_factory_.GetWeakPtr()),
        PwaInProductHelpState::kNotShown,
        dialog_type == InstallDialogType::kDetailed
            ? screenshot_fetcher_.GetWeakPtr()
            : base::WeakPtr<WebAppScreenshotFetcher>(),
        /*show_initiating_origin=*/false, dialog_type, os_type,
        std::make_unique<ProgressDelay>(/*delay_time=*/base::Seconds(0),
                                        /*steps=*/1),
        folder_image_model, folder_label);

    views::Widget* widget = waiter.WaitIfNeededAndGet();
    ASSERT_NE(nullptr, widget);
    widget_ = widget->GetWeakPtr();
    std::vector<std::string> parts = base::SplitString(
        name, "_", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    std::vector<int> parts_to_accept_times;
    // Map the separate parts into their "number of times to accept".
    // "Successful" -> [2]
    for (const std::string& part : parts) {
      parts_to_accept_times.push_back(GetTimesToAcceptDialog(part, os_type));
    }

    int total_accepts = std::accumulate(parts_to_accept_times.begin(),
                                        parts_to_accept_times.end(), 0);
    // The number of times Accept is clicked should not exceed the minimum
    // amount.
    ASSERT_LE(total_accepts, kAcceptsBeforeClosure);

    // Accept the dialog according to GetTimesToAcceptDialog.
    for (int part_times : parts_to_accept_times) {
      for (int i = 0; i < part_times; ++i) {
        ASSERT_TRUE(widget_);
        widget_->widget_delegate()->AsDialogDelegate()->AcceptDialog();
      }
    }

    if (name.contains("Successful")) {
      // Ensure the mock installation completes so we can reach the Success
      // step.
      CompleteInstall(true);

      // Wait for the dialog to reach the Successful step.
      ASSERT_TRUE(base::test::RunUntil([&]() {
        return delegate_ && delegate_->GetCurrentStepForTesting() ==
                                InstallDialogStep::kSuccessful;
      }));
    }
  }

  void OnDialogCompleted(
      bool accepted,
      std::unique_ptr<WebAppInstallInfo> install_info,
      WebAppInstallationAcceptanceResultCallback result_callback) {
    dialog_accepted_ = accepted;
    dialog_install_info_ = std::move(install_info);
    install_result_callback_ = std::move(result_callback);
    tab_count_at_dialog_completion_ = browser()->GetTabStripModel()->count();
    if (on_dialog_completed_closure_) {
      std::move(on_dialog_completed_closure_).Run();
    }
  }

  void CompleteInstall(bool success) {
    std::move(install_result_callback_).Run(success, base::DoNothing());
  }

  // Presses the "Learn more" button of the currently shown dialog and verifies
  // that the installation was declined before the help page was opened in a
  // new foreground tab, and that the dialog was closed.
  void PressLearnMoreAndExpectDeclineBeforeHelpPage() {
    ASSERT_TRUE(widget_);
    ASSERT_EQ(browser()->GetTabStripModel()->count(), 1);
    views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());

    views::View* learn_more_view =
        views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
            WebAppInstallFlowDialogDelegate::kLearnMoreButtonId,
            views::ElementTrackerViews::GetContextForWidget(widget_.get()));
    ASSERT_TRUE(learn_more_view);

    ui_test_utils::TabAddedWaiter tab_added_waiter(browser());
    // Key events are not subject to the dialog's input event activation
    // protection, unlike mouse events dispatched right after the dialog is
    // shown.
    ui::KeyEvent key_event(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                           ui::EF_NONE);
    views::test::ButtonTestApi(
        views::AsViewClass<views::Button>(learn_more_view))
        .NotifyClick(key_event);

    // The installation is declined synchronously, while the installing tab
    // was still the only tab, i.e. before the help page was opened.
    EXPECT_EQ(dialog_accepted_, false);
    EXPECT_EQ(tab_count_at_dialog_completion_, 1);

    content::WebContents* help_page = tab_added_waiter.Wait();
    ASSERT_TRUE(help_page);
    EXPECT_EQ(help_page->GetVisibleURL(),
              GURL(chrome::kInstallDialogFlowLearnMoreURL));
    EXPECT_EQ(help_page, browser()->GetTabStripModel()->GetActiveWebContents());
    destruction_waiter.Wait();
  }

 protected:
  InstallOsType GetOsType() { return std::get<0>(GetParam()); }
  InstallDialogType GetDialogType() { return std::get<1>(GetParam()); }
  std::optional<bool> dialog_accepted_;
  std::unique_ptr<WebAppInstallInfo> dialog_install_info_;
  WebAppInstallationAcceptanceResultCallback install_result_callback_;
  base::OnceClosure on_dialog_completed_closure_;
  // The number of tabs in `browser()` at the time `OnDialogCompleted()` ran.
  std::optional<int> tab_count_at_dialog_completion_;
  TestWebAppScreenshotFetcher screenshot_fetcher_;
  base::WeakPtr<views::Widget> widget_ = nullptr;
  base::WeakPtr<WebAppInstallFlowDialogDelegate> delegate_ = nullptr;
  GURL start_url_{"https://example.com"};
  std::optional<std::u16string> folder_label_override_;

 private:
  base::test::ScopedFeatureList feature_list_;
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  std::unique_ptr<views::test::MockActivationController> activation_controller_;
#endif
  base::WeakPtrFactory<WebAppInstallDialogBrowserTest> weak_ptr_factory_{this};
};

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogBrowserTest, InvokeUi_Intro) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogBrowserTest,
                       InvokeUi_InstallOptions) {
  if (std::get<0>(GetParam()) == InstallOsType::kOther) {
    GTEST_SKIP() << "InstallOptions step does not exist for kOther";
  }
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogBrowserTest, InvokeUi_Progress) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogBrowserTest, InvokeUi_Successful) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    /* prefix */,
    WebAppInstallDialogBrowserTest,
    testing::Combine(testing::Values(InstallOsType::kWin,
                                     InstallOsType::kMac,
                                     InstallOsType::kCros,
                                     InstallOsType::kOther),
                     testing::Values(InstallDialogType::kSimple,
                                     InstallDialogType::kDetailed,
                                     InstallDialogType::kDiy)),
    [](const testing::TestParamInfo<WebAppInstallDialogTestParams>& info) {
      std::string os_type = base::ToString(std::get<0>(info.param));
      std::string dialog_type = base::ToString(std::get<1>(info.param));
      return os_type + "_" + dialog_type;
    });

using WebAppInstallDialogClosedTest = WebAppInstallDialogBrowserTest;

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest, CancelInIntro) {
  base::HistogramTester histogram_tester;
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  widget_->widget_delegate()->AsDialogDelegate()->CancelDialog();
  destruction_waiter.Wait();
  EXPECT_EQ(dialog_accepted_, false);
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kCancelButtonClicked, 1);
  histogram_tester.ExpectTotalCount("WebApp.InstallFlow.SuccessStepAction", 0);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest, CancelInSuccess) {
  base::HistogramTester histogram_tester;
  ShowUi("Successful");
  ASSERT_TRUE(widget_);
  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  widget_->widget_delegate()->AsDialogDelegate()->CancelDialog();
  destruction_waiter.Wait();
  EXPECT_EQ(dialog_accepted_, true);
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kAcceptButtonClicked, 1);
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallFlow.SuccessStepAction",
      GetOsType() == InstallOsType::kMac
          ? InstallFlowSuccessStepAction::kShowInFinderClicked
          : InstallFlowSuccessStepAction::kCloseClicked,
      1);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest, Success) {
  base::HistogramTester histogram_tester;
  // Accept through all the dialog steps
  // kInstallDialog -> kInstallerOptions -> kProgress -> kSuccessful
  ShowUi("Successful");
  ASSERT_TRUE(widget_);
  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  widget_->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  destruction_waiter.Wait();
  EXPECT_EQ(dialog_accepted_, true);
  EXPECT_TRUE(dialog_install_info_);
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kAcceptButtonClicked, 1);
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallFlow.SuccessStepAction",
      InstallFlowSuccessStepAction::kOpenAppClicked, 1);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       CloseInProgressRecordsAcceptCloseReasonOnlyOnce) {
  base::HistogramTester histogram_tester;
  ShowUi("Progress");
  ASSERT_TRUE(widget_);
  EXPECT_EQ(dialog_accepted_, true);
  auto* promoter = webapps::MLInstallabilityPromoter::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(promoter);
  EXPECT_TRUE(promoter->HasCurrentInstall());
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kAcceptButtonClicked, 1);

  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  widget_->Close();
  destruction_waiter.Wait();

  EXPECT_FALSE(promoter->HasCurrentInstall());
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kAcceptButtonClicked, 1);
  histogram_tester.ExpectTotalCount("WebApp.InstallFlow.SuccessStepAction", 0);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       SynchronousInstallFailureClosesDialog) {
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  ASSERT_TRUE(delegate_);

  auto* dialog_delegate = widget_->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);
  if (GetOsType() != InstallOsType::kOther) {
    dialog_delegate->AcceptDialog();
    ASSERT_TRUE(delegate_);
    EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
              InstallDialogStep::kInstallerOptions);
  }

  auto* promoter = webapps::MLInstallabilityPromoter::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(promoter);
  EXPECT_TRUE(promoter->HasCurrentInstall());

  on_dialog_completed_closure_ =
      base::BindLambdaForTesting([&]() { CompleteInstall(/*success=*/false); });

  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  dialog_delegate->AcceptDialog();
  EXPECT_FALSE(delegate_);
  if (widget_) {
    EXPECT_TRUE(widget_->IsClosed());
    // Verify `already_started_close_` stayed true so repeat accept calls do not
    // dereference the destroyed `DialogModel`.
    dialog_delegate->AcceptDialog();
  }
  destruction_waiter.Wait();

  EXPECT_EQ(dialog_accepted_, true);
  EXPECT_FALSE(promoter->HasCurrentInstall());
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       SynchronousInstallSuccessAdvancesToSuccessfulStep) {
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  ASSERT_TRUE(delegate_);

  auto* dialog_delegate = widget_->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);
  if (GetOsType() != InstallOsType::kOther) {
    dialog_delegate->AcceptDialog();
    ASSERT_TRUE(delegate_);
    EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
              InstallDialogStep::kInstallerOptions);
  }

  bool reparent_called = false;
  on_dialog_completed_closure_ = base::BindLambdaForTesting([&]() {
    std::move(install_result_callback_)
        .Run(/*success=*/true,
             base::BindLambdaForTesting([&]() { reparent_called = true; }));
  });

  dialog_delegate->AcceptDialog();
  ASSERT_TRUE(widget_);
  ASSERT_FALSE(widget_->IsClosed());
  ASSERT_TRUE(delegate_);
  EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
            InstallDialogStep::kSuccessful);
  ASSERT_TRUE(dialog_delegate->GetOkButton());
  EXPECT_TRUE(dialog_delegate->GetOkButton()->GetVisible());
  ASSERT_TRUE(dialog_delegate->GetCancelButton());
  EXPECT_TRUE(dialog_delegate->GetCancelButton()->GetVisible());
  EXPECT_FALSE(views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
      WebAppInstallFlowDialogDelegate::kLearnMoreButtonId,
      views::ElementTrackerViews::GetContextForWidget(widget_.get()),
      /*require_visible=*/true));
  EXPECT_FALSE(reparent_called);

  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  dialog_delegate->AcceptDialog();
  destruction_waiter.Wait();

  EXPECT_TRUE(reparent_called);
}

// Regression tests for crbug.com/570729142. "Learn more" opens the help page in
// a new foreground tab, which hides the installing tab and closes this
// tab-modal dialog. The dialog must decline the installation *before* that tab
// is opened, otherwise the pending install command aborts itself on the tab
// switch and the decline never reaches it.
IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest, LearnMoreInIntro) {
  ShowUi("Intro");
  PressLearnMoreAndExpectDeclineBeforeHelpPage();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       LearnMoreInInstallOptions) {
  if (GetOsType() == InstallOsType::kOther) {
    GTEST_SKIP() << "InstallOptions step does not exist for kOther";
  }
  ShowUi("InstallOptions");
  PressLearnMoreAndExpectDeclineBeforeHelpPage();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       FocusAndAccessibilityAcrossSteps) {
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  ASSERT_TRUE(delegate_);
  auto* dialog_delegate = widget_->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);
  views::FocusManager* focus_manager = widget_->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
            InstallDialogStep::kInstallDialog);
  if (GetDialogType() == InstallDialogType::kDiy) {
    EXPECT_TRUE(
        views::IsViewClass<views::Textfield>(focus_manager->GetFocusedView()));
  } else {
    EXPECT_EQ(focus_manager->GetFocusedView(),
              dialog_delegate->GetCancelButton());
  }

  EXPECT_EQ(
      dialog_delegate->GetOkButton()->GetViewAccessibility().GetCachedName(),
      l10n_util::GetStringUTF16(GetOsType() == InstallOsType::kOther
                                    ? IDS_INSTALL
                                    : IDS_WEB_APP_INSTALL_FLOW_NEXT));

  views::test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());

  // For OS types that show the installer options step, accepting the intro step
  // transitions to `kInstallerOptions`, politely announces the step title,
  // relabels the primary button to "Install", and focuses the Cancel button.
  if (GetOsType() != InstallOsType::kOther) {
    dialog_delegate->AcceptDialog();
    EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
              InstallDialogStep::kInstallerOptions);
    EXPECT_EQ(focus_manager->GetFocusedView(),
              dialog_delegate->GetCancelButton());
    EXPECT_EQ(
        dialog_delegate->GetOkButton()->GetViewAccessibility().GetCachedName(),
        l10n_util::GetStringUTF16(IDS_INSTALL));
    EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kFocus,
                                  dialog_delegate->GetCancelButton()),
              1);
    EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kFocus), 1);
#if !BUILDFLAG(IS_MAC)
    EXPECT_GE(ax_counter.GetCount(ax::mojom::Event::kLiveRegionChanged), 1);
#endif

    ax_counter.ResetAllCounts();
  }

  // Accepting the dialog now transitions to `kProgress`. Because all dialog
  // buttons are hidden during installation progress, focus inside the dialog is
  // cleared (no `kFocus` event is fired) and the "Installing app..." status is
  // announced politely via a live region.
  dialog_delegate->AcceptDialog();
  EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
            InstallDialogStep::kProgress);
  EXPECT_EQ(focus_manager->GetFocusedView(), nullptr);
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kFocus), 0);
  // On macOS, `RootView::AnnounceTextAs` posts a native NSAccessibility
  // announcement notification directly instead of updating the polite live
  // region view, so `kLiveRegionChanged` is only emitted on non-Mac platforms.
#if !BUILDFLAG(IS_MAC)
  EXPECT_GE(ax_counter.GetCount(ax::mojom::Event::kLiveRegionChanged), 1);
#endif

  // Once installation finishes and the progress animation completes, the dialog
  // transitions to `kSuccessful`, politely announces the success title, and
  // focuses the primary ("Open tab in app") button.
  ax_counter.ResetAllCounts();
  CompleteInstall(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return delegate_ && delegate_->GetCurrentStepForTesting() ==
                            InstallDialogStep::kSuccessful;
  }));

  EXPECT_EQ(focus_manager->GetFocusedView(), dialog_delegate->GetOkButton());
  EXPECT_EQ(
      dialog_delegate->GetOkButton()->GetViewAccessibility().GetCachedName(),
      l10n_util::GetStringUTF16(IDS_WEB_APP_INSTALL_SUCCESS_OPEN_APP));
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kFocus,
                                dialog_delegate->GetOkButton()),
            1);
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kFocus), 1);
#if !BUILDFLAG(IS_MAC)
  EXPECT_GE(ax_counter.GetCount(ax::mojom::Event::kLiveRegionChanged), 1);
#endif
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       InactiveBrowserStaysInactiveOnSuccess) {
  ShowUi("Progress");
  ASSERT_TRUE(widget_);
  ASSERT_TRUE(delegate_);
  EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
            InstallDialogStep::kProgress);

  views::Widget* top_level_widget = widget_->GetTopLevelWidget();
  ASSERT_TRUE(top_level_widget);
  views::FocusManager* focus_manager = widget_->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  auto* dialog_delegate = widget_->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);

  // Show another top-level widget to deactivate `top_level_widget`
  // (`Widget::Deactivate()` is not implemented on macOS).
  views::Widget other_widget;
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(0, 0, 200, 200);
#if BUILDFLAG(IS_CHROMEOS)
  params.context = top_level_widget->GetNativeWindow();
#endif
  other_widget.Init(std::move(params));
  other_widget.Show();
  ASSERT_FALSE(top_level_widget->IsActive());

  CompleteInstall(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return delegate_ && delegate_->GetCurrentStepForTesting() ==
                            InstallDialogStep::kSuccessful;
  }));

  EXPECT_FALSE(top_level_widget->IsActive());
  EXPECT_EQ(focus_manager->GetFocusedView(), nullptr);
  EXPECT_EQ(focus_manager->GetStoredFocusView(),
            dialog_delegate->GetOkButton());
  other_widget.CloseNow();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogClosedTest,
                       AcceptFiresInstalledPwaEventForSimpleAndDetailed) {
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  ASSERT_TRUE(delegate_);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget_.get());
  auto* element_tracker = ui::ElementTracker::GetElementTracker();
  EXPECT_NE(element_tracker->GetFirstMatchingElement(
                WebAppInstallFlowDialogDelegate::kInstallButton, context),
            nullptr);

  int event_count = 0;
  ui::ElementIdentifier event_element_id;
  auto subscription = element_tracker->AddCustomEventCallback(
      WebAppInstallFlowDialogDelegate::kInstalledPWAEventId, context,
      base::BindLambdaForTesting([&](ui::TrackedElement* element) {
        ++event_count;
        event_element_id = element->identifier();
      }));

  auto* dialog_delegate = widget_->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(dialog_delegate);

  if (GetOsType() != InstallOsType::kOther) {
    // Advancing from Intro to InstallOptions must keep `kInstallButton` tracked
    // in the same context and must not fire the installed event yet.
    dialog_delegate->AcceptDialog();
    EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
              InstallDialogStep::kInstallerOptions);
    EXPECT_NE(element_tracker->GetFirstMatchingElement(
                  WebAppInstallFlowDialogDelegate::kInstallButton, context),
              nullptr);
    EXPECT_EQ(event_count, 0);
  }

  // Accepting the final confirmation step triggers OnAccept(), which fires
  // `kInstalledPWAEventId` on `kInstallButton` for `kSimple` and `kDetailed`.
  dialog_delegate->AcceptDialog();
  EXPECT_EQ(delegate_->GetCurrentStepForTesting(),
            InstallDialogStep::kProgress);

  const bool expect_event = GetDialogType() == InstallDialogType::kSimple ||
                            GetDialogType() == InstallDialogType::kDetailed;
  EXPECT_EQ(event_count, expect_event ? 1 : 0);
  if (expect_event) {
    EXPECT_EQ(event_element_id,
              WebAppInstallFlowDialogDelegate::kInstallButton);
  }
}

INSTANTIATE_TEST_SUITE_P(
    /** prefix */,
    WebAppInstallDialogClosedTest,
    testing::Combine(testing::Values(InstallOsType::kOther,
                                     InstallOsType::kMac,
                                     InstallOsType::kCros,
                                     InstallOsType::kWin),
                     testing::Values(InstallDialogType::kSimple,
                                     InstallDialogType::kDetailed,
                                     InstallDialogType::kDiy)),
    [](const testing::TestParamInfo<WebAppInstallDialogTestParams>& info) {
      std::string os_type = base::ToString(std::get<0>(info.param));
      std::string dialog_type = base::ToString(std::get<1>(info.param));
      return os_type + "_" + dialog_type;
    });

class WebAppInstallDialogCheckboxTest : public WebAppInstallDialogBrowserTest {
 public:
  WebAppInstallDialogCheckboxTest() {
    checkbox_feature_list_.InitAndDisableFeature(
        features::kWebAppInstallDialogWinPin);
  }

 protected:
  WebAppInstallOptionsView* NavigateToAndGetOptionsView() {
    ShowUi("InstallOptions");
    EXPECT_TRUE(widget_);

    views::View* options_view =
        views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
            WebAppInstallFlowDialogDelegate::kOptionsViewId,
            views::ElementTrackerViews::GetContextForWidget(widget_.get()));
    EXPECT_TRUE(options_view);
    if (!options_view) {
      return nullptr;
    }
    return static_cast<WebAppInstallOptionsView*>(options_view);
  }

  void CompleteInstallationAndVerifyDialogAccepted() {
    // Accept the dialog until the installation is completed (InstallOptions ->
    // Progress -> Successful).
    widget_->widget_delegate()->AsDialogDelegate()->AcceptDialog();
    widget_->widget_delegate()->AsDialogDelegate()->AcceptDialog();

    // Close the dialog.
    views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
    widget_->widget_delegate()->AsDialogDelegate()->AcceptDialog();
    destruction_waiter.Wait();

    EXPECT_EQ(dialog_accepted_, true);
    ASSERT_TRUE(dialog_install_info_);
  }

  bool IsWin() { return GetOsType() == InstallOsType::kWin; }
  bool IsCros() { return GetOsType() == InstallOsType::kCros; }

 private:
  base::test::ScopedFeatureList checkbox_feature_list_;
};

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogCheckboxTest,
                       VerifyCrosCheckboxUnchecked) {
  if (!IsCros()) {
    GTEST_SKIP() << "Pin to shelf checkbox only works on CrOS";
  }
  WebAppInstallOptionsView* options_view = NavigateToAndGetOptionsView();
  ASSERT_TRUE(options_view);
  options_view->SetPinToShelfCheckedForTesting(false);
  CompleteInstallationAndVerifyDialogAccepted();
  EXPECT_EQ(dialog_install_info_->add_to_quick_launch_bar, false);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogCheckboxTest,
                       VerifyCrosCheckboxChecked) {
  if (!IsCros()) {
    GTEST_SKIP() << "Pin to shelf checkbox only works on CrOS";
  }
  WebAppInstallOptionsView* options_view = NavigateToAndGetOptionsView();
  ASSERT_TRUE(options_view);
  options_view->SetPinToShelfCheckedForTesting(true);
  CompleteInstallationAndVerifyDialogAccepted();
  EXPECT_EQ(dialog_install_info_->add_to_quick_launch_bar, true);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogCheckboxTest,
                       VerifyWinCheckboxNotPresent) {
  if (!IsWin()) {
    GTEST_SKIP() << "Creating desktop shortcut and pinning to task bar only "
                    "works for Windows";
  }
  WebAppInstallOptionsView* options_view = NavigateToAndGetOptionsView();
  ASSERT_TRUE(options_view);

  views::View* checkbox =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          WebAppInstallOptionsView::kPinToTaskbarCheckboxId,
          views::ElementTrackerViews::GetContextForWidget(widget_.get()));
  EXPECT_FALSE(checkbox);

  CompleteInstallationAndVerifyDialogAccepted();
  EXPECT_EQ(dialog_install_info_->add_to_quick_launch_bar, false);
}

INSTANTIATE_TEST_SUITE_P(
    /* prefix */,
    WebAppInstallDialogCheckboxTest,
    testing::Combine(testing::Values(InstallOsType::kCros, InstallOsType::kWin),
                     testing::Values(InstallDialogType::kSimple,
                                     InstallDialogType::kDetailed,
                                     InstallDialogType::kDiy)),
    [](const testing::TestParamInfo<WebAppInstallDialogTestParams>& info) {
      std::string os_type = base::ToString(std::get<0>(info.param));
      std::string dialog_type = base::ToString(std::get<1>(info.param));
      return os_type + "_" + dialog_type;
    });

class WebAppInstallDialogCheckboxEnabledTest
    : public WebAppInstallDialogCheckboxTest {
 public:
  WebAppInstallDialogCheckboxEnabledTest() {
    feature_list_.InitAndEnableFeature(features::kWebAppInstallDialogWinPin);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogCheckboxEnabledTest,
                       VerifyWinCheckboxUnchecked) {
  if (!IsWin()) {
    GTEST_SKIP() << "Creating desktop shortcut and pinning to task bar only "
                    "works for Windows";
  }
  WebAppInstallOptionsView* options_view = NavigateToAndGetOptionsView();
  ASSERT_TRUE(options_view);
  options_view->SetAddDesktopShortcutCheckedForTesting(false);
  options_view->SetPinToTaskBarCheckedForTesting(false);
  CompleteInstallationAndVerifyDialogAccepted();
  EXPECT_EQ(dialog_install_info_->add_to_desktop, false);
  EXPECT_EQ(dialog_install_info_->add_to_quick_launch_bar, false);
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogCheckboxEnabledTest,
                       VerifyWinCheckboxChecked) {
  if (!IsWin()) {
    GTEST_SKIP() << "Creating desktop shortcut and pinning to task bar only "
                    "works for Windows";
  }
  WebAppInstallOptionsView* options_view = NavigateToAndGetOptionsView();
  ASSERT_TRUE(options_view);
  options_view->SetAddDesktopShortcutCheckedForTesting(true);
  options_view->SetPinToTaskBarCheckedForTesting(true);
  CompleteInstallationAndVerifyDialogAccepted();
  EXPECT_EQ(dialog_install_info_->add_to_desktop, true);
  EXPECT_EQ(dialog_install_info_->add_to_quick_launch_bar, true);
}

INSTANTIATE_TEST_SUITE_P(
    /* prefix */,
    WebAppInstallDialogCheckboxEnabledTest,
    testing::Combine(testing::Values(InstallOsType::kWin),
                     testing::Values(InstallDialogType::kSimple,
                                     InstallDialogType::kDetailed,
                                     InstallDialogType::kDiy)),
    [](const testing::TestParamInfo<WebAppInstallDialogTestParams>& info) {
      std::string os_type = base::ToString(std::get<0>(info.param));
      std::string dialog_type = base::ToString(std::get<1>(info.param));
      return os_type + "_" + dialog_type;
    });

class WebAppInstallDialogIllustrationTest
    : public WebAppInstallDialogBrowserTest {};

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogIllustrationTest,
                       IllustrationVerticalSpacing) {
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  views::BubbleDialogDelegate* bubble_delegate =
      widget_->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_NE(bubble_delegate, nullptr);
  views::BubbleFrameView* frame_view = bubble_delegate->GetBubbleFrameView();
  ASSERT_NE(frame_view, nullptr);

  if (GetDialogType() == InstallDialogType::kDetailed) {
    EXPECT_EQ(frame_view->GetHeaderViewForTesting(), nullptr);
  } else {
    views::View* header_view = frame_view->GetHeaderViewForTesting();
    ASSERT_NE(header_view, nullptr);
    auto* header_image = views::AsViewClass<views::ImageView>(header_view);
    ASSERT_NE(header_image, nullptr);

    const gfx::ImageSkia illustration = header_image->GetImage();
    ASSERT_FALSE(illustration.isNull());
    EXPECT_EQ(illustration.size(), gfx::Size(248, 136));
    const gfx::Rect image_bounds = header_image->GetImageBounds();
    EXPECT_EQ(image_bounds.size(), illustration.size());

    gfx::Canvas canvas(illustration.size(), /*image_scale=*/1.0f,
                       /*is_opaque=*/false);
    canvas.DrawImageInt(illustration, 0, 0);
    const SkBitmap bitmap = canvas.GetBitmap();
    int min_y = bitmap.height();
    int max_y = -1;
    for (int y = 0; y < bitmap.height(); ++y) {
      for (int x = 0; x < bitmap.width(); ++x) {
        if (SkColorGetA(bitmap.getColor(x, y)) > 0) {
          min_y = std::min(min_y, y);
          max_y = std::max(max_y, y);
        }
      }
    }
    ASSERT_LE(min_y, max_y);
    // The illustration canvas includes 20dp of top padding (shifting the
    // original artwork down from ~y=11 to ~y=31) while keeping bottom clearance
    // so the shadow stroke is not clipped.
    EXPECT_GE(min_y, 30);
    EXPECT_GE(bitmap.height() - 1 - max_y, 6);

    const gfx::Rect title_bounds = views::View::ConvertRectToTarget(
        frame_view->title(), frame_view, frame_view->title()->GetLocalBounds());
    const gfx::Rect header_image_bounds = views::View::ConvertRectToTarget(
        header_image, frame_view, image_bounds);
    const int top_visual_margin =
        (header_image_bounds.y() - frame_view->GetContentsBounds().y()) + min_y;
    const int bottom_visual_margin =
        (bitmap.height() - 1 - max_y) +
        (title_bounds.y() - header_image_bounds.bottom());
    // UX spec places the original 120dp illustration box 20dp below the dialog
    // top (20dp + 11dp internal top padding = 31dp) and 16dp above the title
    // (7dp remaining transparent 1x rows below the shadow stroke in the
    // 248x136 asset + `INSETS_DIALOG_TITLE.top()`).
    const int expected_bottom_visual_margin =
        views::LayoutProvider::Get()
            ->GetInsetsMetric(views::INSETS_DIALOG_TITLE)
            .top() +
        7;
    EXPECT_NEAR(top_visual_margin, 31, 1)
        << "min_y=" << min_y << " max_y=" << max_y
        << " top_visual_margin=" << top_visual_margin
        << " bottom_visual_margin=" << bottom_visual_margin;
    EXPECT_NEAR(bottom_visual_margin, expected_bottom_visual_margin, 1)
        << "min_y=" << min_y << " max_y=" << max_y
        << " top_visual_margin=" << top_visual_margin
        << " bottom_visual_margin=" << bottom_visual_margin;
  }

  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  widget_->widget_delegate()->AsDialogDelegate()->CancelDialog();
  destruction_waiter.Wait();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogIllustrationTest,
                       CancelButtonUsesTonalStyle) {
  ShowUi("Intro");
  ASSERT_TRUE(widget_);
  views::DialogDelegate* dialog_delegate =
      widget_->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(dialog_delegate, nullptr);

  EXPECT_EQ(dialog_delegate->GetDefaultDialogButton(),
            static_cast<int>(ui::mojom::DialogButton::kCancel));
  ASSERT_NE(dialog_delegate->GetCancelButton(), nullptr);
  ASSERT_NE(dialog_delegate->GetOkButton(), nullptr);
  EXPECT_EQ(dialog_delegate->GetCancelButton()->GetStyle(),
            ui::ButtonStyle::kTonal);
  EXPECT_EQ(dialog_delegate->GetOkButton()->GetStyle(),
            ui::ButtonStyle::kTonal);

  views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
  dialog_delegate->CancelDialog();
  destruction_waiter.Wait();
}

// Illustration placement is independent of `InstallOsType`.
INSTANTIATE_TEST_SUITE_P(
    /* prefix */,
    WebAppInstallDialogIllustrationTest,
    testing::Combine(testing::Values(InstallOsType::kOther),
                     testing::Values(InstallDialogType::kSimple,
                                     InstallDialogType::kDetailed,
                                     InstallDialogType::kDiy)),
    [](const testing::TestParamInfo<WebAppInstallDialogTestParams>& info) {
      return base::ToString(std::get<1>(info.param));
    });

namespace {

class WebAppInstallDialogBehaviorTest : public InProcessBrowserTest {
 protected:
  views::Widget* ShowInstallDialog(
      InstallDialogType dialog_type,
      std::u16string title = u"Test App",
      PwaInProductHelpState iph_state = PwaInProductHelpState::kNotShown,
      GURL start_url = GURL("https://example.com")) {
    auto install_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    install_info->title = std::move(title);
    SkBitmap icon = ::shortcuts::GenerateBitmap(kIconSize, u"A");
    install_info->icon_bitmaps.any[kIconSize] = icon;
    install_info->trusted_icon_bitmaps.any[kIconSize] = icon;
    install_info->description = u"This is a test app";
    install_info->is_diy_app = (dialog_type == InstallDialogType::kDiy);

    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         "WebAppInstallFlowDialog");
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker =
        webapps::MLInstallabilityPromoter::FromWebContents(web_contents)
            ->RegisterCurrentInstallForWebContents(
                webapps::WebappInstallSource::MENU_BROWSER_TAB);

    WebAppInstallFlowDialogDelegate::Show(
        web_contents, std::move(install_info), std::move(install_tracker),
        base::BindLambdaForTesting(
            [this](bool accepted, std::unique_ptr<WebAppInstallInfo> info,
                   WebAppInstallationAcceptanceResultCallback result_callback) {
              dialog_accepted_ = accepted;
              dialog_install_info_ = std::move(info);
              install_result_callback_ = std::move(result_callback);
            }),
        iph_state, /*screenshot_fetcher=*/nullptr,
        /*show_initiating_origin=*/false, dialog_type, InstallOsType::kOther,
        std::make_unique<ProgressDelay>(base::Seconds(0), /*steps=*/1),
        std::nullopt, std::nullopt);

    return waiter.WaitIfNeededAndGet();
  }

  std::optional<bool> dialog_accepted_;
  std::unique_ptr<WebAppInstallInfo> dialog_install_info_;
  WebAppInstallationAcceptanceResultCallback install_result_callback_;
};

IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       CancelledDialogReportsIphIgnored) {
  const GURL start_url("https://example2.com");
  views::Widget* widget =
      ShowInstallDialog(InstallDialogType::kSimple, u"Test App",
                        PwaInProductHelpState::kShown, start_url);
  ASSERT_NE(widget, nullptr);
  EXPECT_FALSE(dialog_accepted_.has_value());

  views::test::WidgetDestroyedWaiter destroyed_waiter(widget);
  views::test::CancelDialog(widget);
  destroyed_waiter.Wait();
  EXPECT_EQ(dialog_accepted_, false);

  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  webapps::AppId app_id =
      GenerateAppId(/*manifest_id_path=*/std::nullopt, start_url);
  EXPECT_EQ(GetIntWebAppPref(pref_service, app_id,
                             kIphPrefNames.not_accepted_count_name),
            1);
  EXPECT_TRUE(GetTimeWebAppPref(pref_service, app_id,
                                kIphPrefNames.last_ignore_time_name)
                  .has_value());
  const base::DictValue& dict =
      pref_service->GetDict(prefs::kWebAppsAppAgnosticIphState);
  EXPECT_EQ(dict.FindInt(kIphPrefNames.not_accepted_count_name), 1);
  EXPECT_TRUE(dict.contains(kIphPrefNames.last_ignore_time_name));
}

IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       AcceptDialogResetIphCounters) {
  const GURL start_url("https://example2.com");
  webapps::AppId app_id =
      GenerateAppId(/*manifest_id_path=*/std::nullopt, start_url);
  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  WebAppPrefGuardrails::GetForDesktopInstallIph(pref_service)
      .RecordIgnore(app_id, base::Time::Now());

  views::Widget* widget =
      ShowInstallDialog(InstallDialogType::kSimple, u"Test App",
                        PwaInProductHelpState::kShown, start_url);
  ASSERT_NE(widget, nullptr);
  EXPECT_FALSE(dialog_accepted_.has_value());

  widget->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  EXPECT_EQ(dialog_accepted_, true);

  EXPECT_EQ(GetIntWebAppPref(pref_service, app_id,
                             kIphPrefNames.not_accepted_count_name),
            0);
  EXPECT_EQ(pref_service->GetDict(prefs::kWebAppsAppAgnosticIphState)
                .FindInt(kIphPrefNames.not_accepted_count_name),
            0);

  // Closing the dialog after acceptance (while on `kProgress`) must not record
  // an ignore via `MeasureMetricsOnDialogClose()`.
  views::test::WidgetDestroyedWaiter destroyed_waiter(widget);
  widget->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();

  EXPECT_EQ(GetIntWebAppPref(pref_service, app_id,
                             kIphPrefNames.not_accepted_count_name),
            0);
  EXPECT_EQ(pref_service->GetDict(prefs::kWebAppsAppAgnosticIphState)
                .FindInt(kIphPrefNames.not_accepted_count_name),
            0);
}

IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       WidgetDestroyedOnNavigation) {
  views::Widget* widget = ShowInstallDialog(InstallDialogType::kSimple);
  ASSERT_NE(widget, nullptr);

  base::HistogramTester histograms;
  views::test::WidgetDestroyedWaiter destroy_waiter(widget);
  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(
      browser(), GURL(url::kAboutBlankURL), /*number_of_navigations=*/1);
  destroy_waiter.Wait();

  EXPECT_EQ(dialog_accepted_, false);
  histograms.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kCloseButtonClicked, 1);
  histograms.ExpectUniqueSample("WebApp.InstallFlow.DropOffStep",
                                InstallDialogStep::kInstallDialog, 1);
}

IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       WidgetDestroyedOnWebContentsInvisible) {
  views::Widget* widget = ShowInstallDialog(InstallDialogType::kSimple);
  ASSERT_NE(widget, nullptr);

  base::HistogramTester histograms;
  views::test::WidgetDestroyedWaiter destroy_waiter(widget);
  content::WebContents::CreateParams params(browser()->GetProfile());
  browser()->GetTabStripModel()->AppendWebContents(
      content::WebContents::Create(params), /*foreground=*/true);
  destroy_waiter.Wait();

  EXPECT_EQ(dialog_accepted_, false);
  histograms.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kCloseButtonClicked, 1);
  histograms.ExpectUniqueSample("WebApp.InstallFlow.DropOffStep",
                                InstallDialogStep::kInstallDialog, 1);
}

IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       WidgetDestroyedOnWebContentsDestroyed) {
  views::Widget* widget = ShowInstallDialog(InstallDialogType::kSimple);
  ASSERT_NE(widget, nullptr);

  base::HistogramTester histograms;
  views::test::WidgetDestroyedWaiter destroy_waiter(widget);
  browser()->GetTabStripModel()->GetActiveWebContents()->Close();
  destroy_waiter.Wait();

  EXPECT_EQ(dialog_accepted_, false);
  histograms.ExpectUniqueSample(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kCloseButtonClicked, 1);
  histograms.ExpectUniqueSample("WebApp.InstallFlow.DropOffStep",
                                InstallDialogStep::kInstallDialog, 1);
}

// Intentionally differs from legacy
// `WebAppDiyInstallDialogBrowserTest.InvokeUi_empty_name`: legacy
// `ShowDiyAppInstallDialog()` fell back to `UrlIdentity::CreateFromUrl()` when
// `title` was empty and allowed accepting, whereas
// `WebAppInstallFlowDialogDelegate::Show()` has no fallback and disables the OK
// button instead (relying on `WebAppDataRetriever` to fall back to
// `start_url.spec()` when a page has no title).
IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       DiyEmptyTitleDisablesOkButton) {
  views::Widget* widget =
      ShowInstallDialog(InstallDialogType::kDiy, /*title=*/u"");
  ASSERT_NE(widget, nullptr);

  auto* dialog_delegate = widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(dialog_delegate, nullptr);
  EXPECT_FALSE(
      dialog_delegate->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // For DIY dialogs, `BubbleDialogModelHost` binds `kIntroViewId` directly to
  // the focusable `views::Textfield`.
  views::Textfield* textfield =
      views::ElementTrackerViews::GetInstance()
          ->GetFirstMatchingViewAs<views::Textfield>(
              WebAppInstallFlowDialogDelegate::kIntroViewId,
              views::ElementTrackerViews::GetContextForWidget(widget));
  ASSERT_NE(textfield, nullptr);

  // Whitespace-only text keeps the OK button disabled.
  textfield->InsertOrReplaceText(u"   ");
  EXPECT_FALSE(
      dialog_delegate->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // Non-empty text enables the OK button.
  textfield->SelectAll(false);
  textfield->InsertOrReplaceText(u"My DIY App");
  EXPECT_TRUE(
      dialog_delegate->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // Clearing text disables the OK button again.
  EXPECT_TRUE(
      textfield->DeleteRange(gfx::Range(0, textfield->GetText().size())));
  EXPECT_TRUE(textfield->GetText().empty());
  EXPECT_FALSE(
      dialog_delegate->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
}

IN_PROC_BROWSER_TEST_F(WebAppInstallDialogBehaviorTest,
                       DiyWhitespaceTitleTrimmedOnAccept) {
  views::Widget* widget =
      ShowInstallDialog(InstallDialogType::kDiy, u"       trimmed app    ");
  ASSERT_NE(widget, nullptr);

  auto* dialog_delegate = widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(dialog_delegate, nullptr);
  EXPECT_TRUE(
      dialog_delegate->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  dialog_delegate->AcceptDialog();
  EXPECT_EQ(dialog_accepted_, true);
  ASSERT_TRUE(dialog_install_info_);
  EXPECT_EQ(dialog_install_info_->title, u"trimmed app");
}

}  // namespace

// Regression tests for origin formatting, directionality, and elision in the
// install options step (crbug.com/578335203). Kept as a separate fixture from
// `WebAppInstallDialogBrowserTest` so it does not match the Skia Gold CI
// filter.
class WebAppInstallDialogOriginTest : public WebAppInstallDialogBrowserTest {
 protected:
  views::Label* GetOriginLabel(ui::ElementIdentifier id) {
    EXPECT_TRUE(widget_);
    if (!widget_) {
      return nullptr;
    }
    widget_->LayoutRootViewIfNecessary();
    views::Label* origin_label =
        views::ElementTrackerViews::GetInstance()
            ->GetFirstMatchingViewAs<views::Label>(
                id,
                views::ElementTrackerViews::GetContextForWidget(widget_.get()),
                /*require_visible=*/true);
    EXPECT_NE(origin_label, nullptr);
    return origin_label;
  }

  void ExpectOriginLabel(views::Label* label,
                         std::u16string_view expected_text) {
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(label->GetText(), expected_text);
    EXPECT_EQ(label->GetDirectionalityMode(),
              gfx::DirectionalityMode::DIRECTIONALITY_AS_URL);
    EXPECT_EQ(label->GetTextDirectionForTesting(), base::i18n::LEFT_TO_RIGHT);
    EXPECT_EQ(label->GetElideBehavior(), gfx::ELIDE_HEAD);
    EXPECT_FALSE(label->GetMultiLine());
  }

  void ExpectOptionsLayoutWithinDialogBounds(views::Label* origin_label) {
    ASSERT_TRUE(widget_);
    ASSERT_NE(origin_label, nullptr);
    widget_->LayoutRootViewIfNecessary();

    views::View* options_view =
        views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
            WebAppInstallFlowDialogDelegate::kOptionsViewId,
            views::ElementTrackerViews::GetContextForWidget(widget_.get()),
            /*require_visible=*/true);
    ASSERT_NE(options_view, nullptr);

    EXPECT_LE(origin_label->width(),
              WebAppInstallOptionsView::kMaxColumnLabelWidth);
    ASSERT_FALSE(options_view->children().empty());
    views::View* row_view = options_view->children().front();
    ASSERT_EQ(row_view->children().size(), 3u);
    EXPECT_TRUE(options_view->GetContentsBounds().Contains(row_view->bounds()));
    for (const views::View* child : row_view->children()) {
      EXPECT_EQ(child->GetVisibleBounds(), child->GetLocalBounds());
    }
  }

  void CloseDialog() {
    ASSERT_TRUE(widget_);
    views::test::WidgetDestroyedWaiter destruction_waiter(widget_.get());
    widget_->widget_delegate()->AsDialogDelegate()->CancelDialog();
    destruction_waiter.Wait();
    widget_.reset();
    delegate_.reset();
  }
};

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogOriginTest,
                       DistinctRtlIdnOriginsInInstallOptions) {
  // Distinct RTL IDN origins must render as distinct punycode strings.
  start_url_ = GURL("https://xn--ngbc5azd.eg/launch");
  ShowUi("InstallOptions");
  views::Label* origin_label_a =
      GetOriginLabel(WebAppInstallOptionsView::kOriginLabelId);
  ASSERT_NE(origin_label_a, nullptr);
  ExpectOriginLabel(origin_label_a, u"xn--ngbc5azd.eg");
  const std::u16string display_text_a(
      origin_label_a->GetDisplayTextForTesting());
  EXPECT_EQ(display_text_a, u"xn--ngbc5azd.eg");
  ExpectOptionsLayoutWithinDialogBounds(origin_label_a);
  CloseDialog();

  start_url_ = GURL("https://eg.xn--ngbc5azd/launch");
  ShowUi("InstallOptions");
  views::Label* origin_label_b =
      GetOriginLabel(WebAppInstallOptionsView::kOriginLabelId);
  ASSERT_NE(origin_label_b, nullptr);
  ExpectOriginLabel(origin_label_b, u"eg.xn--ngbc5azd");
  const std::u16string display_text_b(
      origin_label_b->GetDisplayTextForTesting());
  EXPECT_EQ(display_text_b, u"eg.xn--ngbc5azd");
  EXPECT_NE(display_text_a, display_text_b);
  ExpectOptionsLayoutWithinDialogBounds(origin_label_b);
  CloseDialog();

  // Multi-label mixed-RTL origin in an RTL UI locale: verify Intro and
  // InstallOptions keep LTR URL directionality and head-elide to preserve the
  // trailing registrable domain.
  base::i18n::ScopedRTLForTesting rtl_for_testing(/*rtl=*/true);
  ASSERT_TRUE(base::i18n::IsRTL());

  start_url_ =
      GURL("https://xn--mgb.google.com.xn--mgb.yen.summa.sbs/webapp.html");
  ShowUi("Intro");
  ExpectOriginLabel(GetOriginLabel(kSimpleInstallDialogAppInfoLabel),
                    u"xn--mgb.google.com.xn--mgb.yen.summa.sbs");

  ASSERT_TRUE(widget_);
  widget_->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  views::Label* mixed_rtl_label =
      GetOriginLabel(WebAppInstallOptionsView::kOriginLabelId);
  ASSERT_NE(mixed_rtl_label, nullptr);
  ExpectOriginLabel(mixed_rtl_label,
                    u"xn--mgb.google.com.xn--mgb.yen.summa.sbs");
  const std::u16string_view mixed_rtl_display =
      mixed_rtl_label->GetDisplayTextForTesting();
  EXPECT_TRUE(base::StartsWith(mixed_rtl_display, gfx::kEllipsisUTF16));
  EXPECT_TRUE(base::EndsWith(mixed_rtl_display, u"summa.sbs"));
  ExpectOptionsLayoutWithinDialogBounds(mixed_rtl_label);
  CloseDialog();
}

IN_PROC_BROWSER_TEST_P(WebAppInstallDialogOriginTest,
                       LongHostHeadElisionInInstallOptions) {
  // Long subdomain paired with a long localized Mac folder label must
  // head-elide while keeping all three columns within dialog bounds.
  folder_label_override_ = u"Aplicativos Canary do Google Chrome";
  start_url_ = GURL(
      "https://"
      "aaaaaaaaaaaaaaaaaaaaa-accounts-google-com-aaaaaaaaaaaaaaaaaaaaa."
      "attacker-evil.test/app");
  ShowUi("InstallOptions");
  views::Label* long_subdomain_label =
      GetOriginLabel(WebAppInstallOptionsView::kOriginLabelId);
  ASSERT_NE(long_subdomain_label, nullptr);
  ExpectOriginLabel(
      long_subdomain_label,
      u"aaaaaaaaaaaaaaaaaaaaa-accounts-google-com-aaaaaaaaaaaaaaaaaaaaa."
      u"attacker-evil.test");
  const std::u16string_view long_subdomain_display =
      long_subdomain_label->GetDisplayTextForTesting();
  EXPECT_TRUE(base::StartsWith(long_subdomain_display, gfx::kEllipsisUTF16));
  EXPECT_TRUE(base::EndsWith(long_subdomain_display, u"attacker-evil.test"));
  ExpectOptionsLayoutWithinDialogBounds(long_subdomain_label);
  folder_label_override_.reset();
  CloseDialog();

  // Long 63-char single-label domain must head-elide to preserve the TLD.
  start_url_ = GURL(
      "https://"
      "accounts-google-com-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.com/app");
  ShowUi("InstallOptions");
  views::Label* single_label_domain =
      GetOriginLabel(WebAppInstallOptionsView::kOriginLabelId);
  ASSERT_NE(single_label_domain, nullptr);
  ExpectOriginLabel(
      single_label_domain,
      u"accounts-google-com-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.com");
  const std::u16string_view single_label_display =
      single_label_domain->GetDisplayTextForTesting();
  EXPECT_TRUE(base::StartsWith(single_label_display, gfx::kEllipsisUTF16));
  EXPECT_TRUE(base::EndsWith(single_label_display, u".com"));
  ExpectOptionsLayoutWithinDialogBounds(single_label_domain);
  CloseDialog();
}

INSTANTIATE_TEST_SUITE_P(
    /* prefix */,
    WebAppInstallDialogOriginTest,
    testing::Combine(testing::Values(InstallOsType::kCros, InstallOsType::kMac),
                     testing::Values(InstallDialogType::kSimple)),
    [](const testing::TestParamInfo<WebAppInstallDialogTestParams>& info) {
      std::string os_type = base::ToString(std::get<0>(info.param));
      std::string dialog_type = base::ToString(std::get<1>(info.param));
      return os_type + "_" + dialog_type;
    });

}  // namespace web_app
