// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_controller.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_android.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/content_analysis_delegate_base.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace enterprise_connectors {

namespace {

// Counts the user decisions reported to `FakeDelegate`. Lives in the test
// fixture since the delegate is owned and destroyed by the controller.
struct DelegateCalls {
  int cancel_count = 0;
  int bypass_count = 0;
};

class FakeDelegate : public ContentAnalysisDelegateBase {
 public:
  explicit FakeDelegate(DelegateCalls* calls) : calls_(calls) {}
  ~FakeDelegate() override = default;

  void BypassWarnings(
      std::optional<std::u16string> user_justification) override {
    ++calls_->bypass_count;
  }

  void Cancel(bool warning) override { ++calls_->cancel_count; }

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

  bool BypassRequiresJustification() const override { return false; }

  std::u16string GetBypassJustificationLabel() const override {
    return std::u16string();
  }

  std::optional<std::u16string> OverrideCancelButtonText() const override {
    return std::nullopt;
  }

  std::optional<std::u16string> GetFilename() const override {
    return std::nullopt;
  }

 private:
  raw_ptr<DelegateCalls> calls_;
};

}  // namespace

// Tests `ContentAnalysisDialogDelegateAndroid` with its real Java counterpart
// and the activity's real `ModalDialogManager`, in particular that dismissals
// which aren't user decisions (tab switches, navigation starts) hide and
// re-create the Java dialog without notifying the controller.
class ContentAnalysisDialogAndroidBrowserTest
    : public AndroidBrowserTest,
      public ContentAnalysisDialogController::TestObserver {
 public:
  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    // The controller closes the dialog whenever the primary page of its tab
    // changes, so make sure the initial load of the active tab is over before
    // any dialog is shown.
    ASSERT_TRUE(content::NavigateToURL(
        GetTabListInterface()->GetActiveTab()->GetContents(),
        embedded_test_server()->GetURL("/title1.html")));
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(
        base::TimeDelta());
    ContentAnalysisDialogController::SetObserverForTesting(this);
  }

  void TearDownOnMainThread() override {
    if (controller_) {
      controller_->CancelDialogAndDelete();
    }
    ContentAnalysisDialogController::SetObserverForTesting(nullptr);
    ContentAnalysisDialogController::SetShowDialogDelayForTesting(
        base::Seconds(1));
    AndroidBrowserTest::TearDownOnMainThread();
  }

  // ContentAnalysisDialogController::TestObserver:
  void DestructorCalled(ContentAnalysisDialogDelegateBase* dialog) override {
    controller_ = nullptr;
  }

 protected:
  // Shows the dialog on top of `contents` right away. The returned delegate is
  // valid as long as `controller_` is non-null.
  ContentAnalysisDialogDelegateAndroid* ShowDialog(
      content::WebContents* contents,
      FinalContentAnalysisResult result = FinalContentAnalysisResult::SUCCESS) {
    controller_ = new ContentAnalysisDialogController(
        std::make_unique<FakeDelegate>(&calls_), /*is_cloud=*/true, contents,
        DeepScanAccessPoint::PASTE, /*files_count=*/0, result);
    return static_cast<ContentAnalysisDialogDelegateAndroid*>(
        controller_->dialog_delegate_for_testing());
  }

  static bool HasJavaDialog(ContentAnalysisDialogDelegateAndroid* dialog) {
    return !dialog->java_bridge_for_testing().is_null();
  }

  static bool IsJavaDialog(ContentAnalysisDialogDelegateAndroid* dialog,
                           const base::android::JavaRef<jobject>& java_dialog) {
    return base::android::AttachCurrentThread()->IsSameObject(
        dialog->java_bridge_for_testing().obj(), java_dialog.obj());
  }

  // Null once the controller has deleted itself.
  raw_ptr<ContentAnalysisDialogController> controller_ = nullptr;
  DelegateCalls calls_;
};

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogAndroidBrowserTest,
                       TabSwitchHidesAndReshowsDialog) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  tabs::TabInterface* dialog_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(dialog_tab);
  tabs::TabInterface* other_tab =
      tab_list->OpenTab(GURL(url::kAboutBlankURL), tab_list->GetTabCount(),
                        /*foreground=*/false);
  ASSERT_TRUE(other_tab);
  ASSERT_EQ(tab_list->GetActiveTab(), dialog_tab);

  ContentAnalysisDialogDelegateAndroid* dialog =
      ShowDialog(dialog_tab->GetContents());
  ASSERT_TRUE(controller_);
  ASSERT_TRUE(dialog->IsDialogShowing());
  ASSERT_TRUE(HasJavaDialog(dialog));

  // Switching to another tab makes `TabModalLifetimeHandler` dismiss the Java
  // dialog, which must not be reported as a user decision.
  tab_list->ActivateTab(other_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !controller_ || !HasJavaDialog(dialog); }));
  ASSERT_TRUE(controller_);
  EXPECT_TRUE(dialog->IsDialogShowing());
  EXPECT_EQ(calls_.cancel_count, 0);
  EXPECT_EQ(calls_.bypass_count, 0);

  // Switching back re-creates the Java dialog.
  tab_list->ActivateTab(dialog_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !controller_ || HasJavaDialog(dialog); }));
  ASSERT_TRUE(controller_);
  EXPECT_TRUE(dialog->IsDialogShowing());
  EXPECT_EQ(calls_.cancel_count, 0);
  EXPECT_EQ(calls_.bypass_count, 0);

  // Dismissing the re-created dialog is a cancellation.
  dialog->CancelDialogForTesting();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !controller_; }));
  EXPECT_EQ(calls_.cancel_count, 1);
  EXPECT_EQ(calls_.bypass_count, 0);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogAndroidBrowserTest,
                       NavigationReshowsDialogUntilCommit) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  content::WebContents* contents = tab_list->GetActiveTab()->GetContents();
  const GURL initial_url = contents->GetLastCommittedURL();
  ASSERT_EQ(initial_url, embedded_test_server()->GetURL("/title1.html"));

  ContentAnalysisDialogDelegateAndroid* dialog = ShowDialog(contents);
  ASSERT_TRUE(controller_);
  ASSERT_TRUE(HasJavaDialog(dialog));
  base::android::ScopedJavaGlobalRef<jobject> first_java_dialog(
      dialog->java_bridge_for_testing());

  // A navigation that starts but never commits dismisses the Java dialog,
  // which is then shown again with a new Java dialog.
  content::TestNavigationObserver observer(contents);
  contents->GetController().LoadURL(
      embedded_test_server()->GetURL("/nocontent"), content::Referrer(),
      ui::PAGE_TRANSITION_TYPED, std::string());
  observer.Wait();
  EXPECT_EQ(contents->GetLastCommittedURL(), initial_url);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !controller_ ||
           (HasJavaDialog(dialog) && !IsJavaDialog(dialog, first_java_dialog));
  }));
  ASSERT_TRUE(controller_);
  EXPECT_TRUE(dialog->IsDialogShowing());
  EXPECT_EQ(calls_.cancel_count, 0);
  EXPECT_EQ(calls_.bypass_count, 0);

  // A navigation that commits closes the dialog without a user decision.
  ASSERT_TRUE(content::NavigateToURL(
      contents, embedded_test_server()->GetURL("/title2.html")));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !controller_; }));
  EXPECT_EQ(calls_.cancel_count, 0);
  EXPECT_EQ(calls_.bypass_count, 0);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogAndroidBrowserTest,
                       TabCloseClosesDialogWithoutDecision) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  tabs::TabInterface* dialog_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(dialog_tab);
  // Keep another tab around so closing `dialog_tab` doesn't close the last tab.
  ASSERT_TRUE(tab_list->OpenTab(GURL(url::kAboutBlankURL),
                                tab_list->GetTabCount(),
                                /*foreground=*/false));
  ASSERT_EQ(tab_list->GetActiveTab(), dialog_tab);

  ContentAnalysisDialogDelegateAndroid* dialog =
      ShowDialog(dialog_tab->GetContents());
  ASSERT_TRUE(controller_);
  ASSERT_TRUE(HasJavaDialog(dialog));

  // Closing the tab destroys the controller without the user having made a
  // decision, so neither a cancellation nor a bypass is reported.
  tab_list->CloseTab(dialog_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !controller_; }));
  EXPECT_EQ(calls_.cancel_count, 0);
  EXPECT_EQ(calls_.bypass_count, 0);
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisDialogAndroidBrowserTest,
                       AcceptWarningBypasses) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  ContentAnalysisDialogDelegateAndroid* dialog =
      ShowDialog(tab_list->GetActiveTab()->GetContents(),
                 FinalContentAnalysisResult::WARNING);
  ASSERT_TRUE(controller_);
  ASSERT_TRUE(dialog->is_warning());
  ASSERT_TRUE(HasJavaDialog(dialog));

  dialog->AcceptDialogForTesting();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !controller_; }));
  EXPECT_EQ(calls_.cancel_count, 0);
  EXPECT_EQ(calls_.bypass_count, 1);
}

}  // namespace enterprise_connectors
