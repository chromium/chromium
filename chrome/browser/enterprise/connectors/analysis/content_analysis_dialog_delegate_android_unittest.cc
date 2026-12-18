// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_android.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/enterprise/connectors/core/content_analysis_delegate_base.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/fake_modal_dialog_manager_bridge.h"
#include "ui/android/modal_dialog_wrapper.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace enterprise_connectors {

namespace {

class FakeContentAnalysisDelegate : public ContentAnalysisDelegateBase {
 public:
  FakeContentAnalysisDelegate() = default;
  ~FakeContentAnalysisDelegate() override = default;

  void BypassWarnings(
      std::optional<std::u16string> user_justification) override {}

  void Cancel(bool warning) override {}

  std::optional<std::u16string> GetCustomMessage() const override {
    return custom_message_;
  }

  std::optional<GURL> GetCustomLearnMoreUrl() const override {
    return std::nullopt;
  }

  std::optional<std::vector<std::pair<gfx::Range, GURL>>>
  GetCustomRuleMessageRanges() const override {
    return std::nullopt;
  }

  bool BypassRequiresJustification() const override {
    return requires_justification_;
  }

  std::u16string GetBypassJustificationLabel() const override {
    return u"Justification";
  }

  std::optional<std::u16string> OverrideCancelButtonText() const override {
    return std::nullopt;
  }

  std::optional<std::u16string> GetFilename() const override {
    return std::nullopt;
  }

  void set_custom_message(std::optional<std::u16string> message) {
    custom_message_ = std::move(message);
  }

  void set_requires_justification(bool requires_justification) {
    requires_justification_ = requires_justification;
  }

 private:
  std::optional<std::u16string> custom_message_;
  bool requires_justification_ = false;
};

// Exposes protected methods for unit testing.
class TestDialogDelegate : public ContentAnalysisDialogDelegateAndroid {
 public:
  using ContentAnalysisDialogDelegateAndroid::
      ContentAnalysisDialogDelegateAndroid;
  using ContentAnalysisDialogDelegateAndroid::GetAndroidDialogMessage;
  using ContentAnalysisDialogDelegateAndroid::GetDialogButtons;
  using ContentAnalysisDialogDelegateAndroid::GetDialogTitle;
  using ContentAnalysisDialogDelegateAndroid::OnDismissed;
};

class CountingDialogDelegate : public TestDialogDelegate {
 public:
  using TestDialogDelegate::TestDialogDelegate;
  void MaybeReshowDialog() override {
    ++reshow_calls_;
    TestDialogDelegate::MaybeReshowDialog();
  }
  int reshow_calls() const { return reshow_calls_; }

 private:
  int reshow_calls_ = 0;
};

}  // namespace

class ContentAnalysisDialogDelegateAndroidTest
    : public ChromeRenderViewHostTestHarness {};

class ContentAnalysisDialogDelegateAndroidPasteTest
    : public ContentAnalysisDialogDelegateAndroidTest,
      public testing::WithParamInterface<DeepScanAccessPoint> {};

INSTANTIATE_TEST_SUITE_P(All,
                         ContentAnalysisDialogDelegateAndroidPasteTest,
                         testing::Values(DeepScanAccessPoint::PASTE));

TEST_F(ContentAnalysisDialogDelegateAndroidTest,
       JustificationStoredWhileHidden) {
  FakeContentAnalysisDelegate delegate;
  delegate.set_requires_justification(true);
  ContentAnalysisDialogDelegateAndroid dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, DeepScanAccessPoint::PASTE, /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);
  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::WARNING);

  dialog_delegate.SetJustificationForTesting(u"valid reason");
  EXPECT_EQ(dialog_delegate.GetJustification(), u"valid reason");

  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::FAILURE);
  EXPECT_EQ(dialog_delegate.GetJustification(), std::nullopt);
}

TEST_F(ContentAnalysisDialogDelegateAndroidTest,
       OnDismissedRoutesDismissalCauses) {
  using CloseReason = ContentAnalysisDialogDelegateBase::CloseReason;
  using DismissalCause = ui::ModalDialogWrapper::DismissalCause;

  struct TestCase {
    std::optional<FinalContentAnalysisResult> result;
    DismissalCause cause;
    std::optional<CloseReason> expected_reason;
    // Whether the dialog is closed from a posted task instead of synchronously.
    bool posted = false;
  };

  const TestCase kCases[] = {
      {FinalContentAnalysisResult::WARNING,
       DismissalCause::POSITIVE_BUTTON_CLICKED, CloseReason::kAccepted},
      {FinalContentAnalysisResult::FORCE_SAVE_TO_CLOUD,
       DismissalCause::POSITIVE_BUTTON_CLICKED, CloseReason::kAccepted},
      {std::nullopt, DismissalCause::POSITIVE_BUTTON_CLICKED,
       CloseReason::kCancelled},
      {FinalContentAnalysisResult::SUCCESS,
       DismissalCause::POSITIVE_BUTTON_CLICKED, CloseReason::kCancelled},
      {FinalContentAnalysisResult::FAILURE,
       DismissalCause::POSITIVE_BUTTON_CLICKED, CloseReason::kCancelled},
      {FinalContentAnalysisResult::WARNING,
       DismissalCause::NEGATIVE_BUTTON_CLICKED, CloseReason::kCancelled},
      {FinalContentAnalysisResult::WARNING, DismissalCause::DISMISSED_BY_NATIVE,
       CloseReason::kCancelled},
      {FinalContentAnalysisResult::WARNING, DismissalCause::NAVIGATE_BACK,
       CloseReason::kCancelled},
      {FinalContentAnalysisResult::WARNING, DismissalCause::TAB_SWITCHED,
       std::nullopt},
      {FinalContentAnalysisResult::WARNING, DismissalCause::ACTIVITY_DESTROYED,
       std::nullopt},
      {FinalContentAnalysisResult::WARNING,
       DismissalCause::NOT_ATTACHED_TO_WINDOW, CloseReason::kCancelled,
       /*posted=*/true},
      {FinalContentAnalysisResult::WARNING, DismissalCause::NAVIGATE,
       std::nullopt},
      {FinalContentAnalysisResult::WARNING, DismissalCause::TAB_DESTROYED,
       CloseReason::kOther},
      {FinalContentAnalysisResult::WARNING,
       DismissalCause::WEB_CONTENTS_DESTROYED, CloseReason::kOther},
  };

  for (const auto& tc : kCases) {
    FakeContentAnalysisDelegate delegate;
    TestDialogDelegate dialog_delegate(
        &delegate,
        base::BindRepeating(
            &ContentAnalysisDialogDelegateAndroidTest::web_contents,
            base::Unretained(this)),
        /*is_cloud=*/true, DeepScanAccessPoint::PASTE, /*files_count=*/0,
        tc.result.value_or(FinalContentAnalysisResult::SUCCESS));
    if (tc.result.has_value()) {
      dialog_delegate.UpdateStateFromFinalResult(*tc.result);
    }

    std::optional<CloseReason> close_reason;
    dialog_delegate.ShowDialog(
        base::BindOnce([](std::optional<CloseReason>* out,
                          CloseReason reason) { *out = reason; },
                       &close_reason));
    dialog_delegate.OnDismissed(tc.cause);

    if (tc.posted) {
      // The dialog isn't closed synchronously, since this dismissal can be
      // reported while the dialog is still being shown.
      EXPECT_EQ(close_reason, std::nullopt) << static_cast<int>(tc.cause);
    }
    task_environment()->RunUntilIdle();

    EXPECT_EQ(close_reason, tc.expected_reason) << static_cast<int>(tc.cause);
    EXPECT_EQ(dialog_delegate.IsDialogShowing(),
              !tc.expected_reason.has_value())
        << static_cast<int>(tc.cause);
  }
}

TEST_F(ContentAnalysisDialogDelegateAndroidTest,
       NotAttachedToWindowBlocksQueuedReshow) {
  using CloseReason = ContentAnalysisDialogDelegateBase::CloseReason;
  using DismissalCause = ui::ModalDialogWrapper::DismissalCause;

  FakeContentAnalysisDelegate delegate;
  CountingDialogDelegate dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, DeepScanAccessPoint::PASTE, /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);

  std::optional<CloseReason> close_reason;
  dialog_delegate.ShowDialog(
      base::BindOnce([](std::optional<CloseReason>* out,
                        CloseReason reason) { *out = reason; },
                     &close_reason));
  ASSERT_EQ(dialog_delegate.reshow_calls(), 1);

  // Confirm that becoming visible reshows the hidden dialog.
  web_contents()->WasHidden();
  web_contents()->WasShown();
  task_environment()->RunUntilIdle();
  ASSERT_EQ(dialog_delegate.reshow_calls(), 2);

  // Queue a reshow before `NOT_ATTACHED_TO_WINDOW` posts a close, and verify
  // subsequent visibility changes do not queue another reshow either.
  web_contents()->WasHidden();
  web_contents()->WasShown();
  dialog_delegate.OnDismissed(DismissalCause::NOT_ATTACHED_TO_WINDOW);
  EXPECT_EQ(close_reason, std::nullopt);
  web_contents()->WasHidden();
  web_contents()->WasShown();

  task_environment()->RunUntilIdle();
  EXPECT_EQ(dialog_delegate.reshow_calls(), 2);
  EXPECT_EQ(close_reason, CloseReason::kCancelled);
  EXPECT_FALSE(dialog_delegate.IsDialogShowing());
}

TEST_F(ContentAnalysisDialogDelegateAndroidTest,
       NavigateStaysHiddenUntilUncommittedNavigationFinishes) {
  FakeContentAnalysisDelegate delegate;
  CountingDialogDelegate dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, DeepScanAccessPoint::PASTE, /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);
  dialog_delegate.ShowDialog(base::DoNothing());
  ASSERT_EQ(dialog_delegate.reshow_calls(), 1);

  // `NAVIGATE` keeps the dialog hidden; a committed navigation does not reshow.
  dialog_delegate.OnDismissed(ui::ModalDialogWrapper::DismissalCause::NAVIGATE);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(dialog_delegate.reshow_calls(), 1);

  NavigateAndCommit(GURL("https://committed.example/"));
  task_environment()->RunUntilIdle();
  EXPECT_EQ(dialog_delegate.reshow_calls(), 1);

  // An uncommitted navigation triggers a reshow.
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), GURL("https://uncommitted.example/"), net::ERR_ABORTED);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(dialog_delegate.reshow_calls(), 2);
}

TEST_P(ContentAnalysisDialogDelegateAndroidPasteTest,
       PasteDialogTextsAndButtons) {
  FakeContentAnalysisDelegate delegate;
  TestDialogDelegate dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, GetParam(), /*files_count=*/0,
      FinalContentAnalysisResult::SUCCESS);

  // PENDING
  EXPECT_TRUE(dialog_delegate.GetDialogTitle().empty());
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_PENDING_MESSAGE));
  auto buttons = dialog_delegate.GetDialogButtons();
  EXPECT_TRUE(buttons.cancel_text.empty());
  EXPECT_TRUE(buttons.accept_text.empty());
  EXPECT_FALSE(buttons.accept_enabled);

  // SUCCESS
  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::SUCCESS);
  EXPECT_TRUE(dialog_delegate.GetDialogTitle().empty());
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(),
            l10n_util::GetPluralStringFUTF16(
                IDS_DEEP_SCANNING_DIALOG_SUCCESS_MESSAGE, 0));
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_TRUE(buttons.cancel_text.empty());
  EXPECT_TRUE(buttons.accept_text.empty());
  EXPECT_FALSE(buttons.accept_enabled);

  // WARNING
  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::WARNING);
  EXPECT_EQ(dialog_delegate.GetDialogTitle(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_TITLE));
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_LABEL));
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_EQ(buttons.cancel_text,
            l10n_util::GetStringUTF16(
                IDS_DEEP_SCANNING_DIALOG_CANCEL_WARNING_BUTTON));
  EXPECT_EQ(buttons.accept_text,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_CONTINUE_BUTTON));
  EXPECT_TRUE(buttons.accept_enabled);

  // FAILURE
  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::FAILURE);
  EXPECT_EQ(
      dialog_delegate.GetDialogTitle(),
      l10n_util::GetStringUTF16(IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION));
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(),
            l10n_util::GetPluralStringFUTF16(
                IDS_DEEP_SCANNING_DIALOG_UPLOAD_FAILURE_MESSAGE, 0));
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_EQ(buttons.cancel_text, l10n_util::GetStringUTF16(IDS_CLOSE));
  EXPECT_TRUE(buttons.accept_text.empty());
  EXPECT_FALSE(buttons.accept_enabled);

  // FAIL_CLOSED
  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::FAIL_CLOSED);
  EXPECT_EQ(
      dialog_delegate.GetDialogTitle(),
      l10n_util::GetStringUTF16(IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION));
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(),
            l10n_util::GetStringUTF16(
                IDS_DEEP_SCANNING_DIALOG_UPLOAD_FAIL_CLOSED_MESSAGE));
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_EQ(buttons.cancel_text, l10n_util::GetStringUTF16(IDS_CLOSE));
  EXPECT_TRUE(buttons.accept_text.empty());
  EXPECT_FALSE(buttons.accept_enabled);
}

TEST_P(ContentAnalysisDialogDelegateAndroidPasteTest,
       PendingCancelButtonEnabledByFeature) {
  base::test::ScopedFeatureList scoped_feature_list{
      kEnablePendingDialogCancelButtonAndroid};
  FakeContentAnalysisDelegate delegate;
  TestDialogDelegate dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, GetParam(), /*files_count=*/0,
      FinalContentAnalysisResult::SUCCESS);

  auto buttons = dialog_delegate.GetDialogButtons();
  EXPECT_EQ(
      buttons.cancel_text,
      l10n_util::GetStringUTF16(IDS_DEEP_SCANNING_DIALOG_CANCEL_UPLOAD_BUTTON));
  EXPECT_TRUE(buttons.accept_text.empty());
  EXPECT_FALSE(buttons.accept_enabled);
}

TEST_P(ContentAnalysisDialogDelegateAndroidPasteTest,
       PasteCustomMessageOverridesDefault) {
  FakeContentAnalysisDelegate delegate;
  const std::u16string custom_message = u"Custom admin message";
  delegate.set_custom_message(custom_message);

  TestDialogDelegate dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, GetParam(), /*files_count=*/0,
      FinalContentAnalysisResult::SUCCESS);

  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::WARNING);
  EXPECT_EQ(dialog_delegate.GetDialogTitle(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_WARN_TITLE));
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(), custom_message);

  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::FAILURE);
  EXPECT_EQ(
      dialog_delegate.GetDialogTitle(),
      l10n_util::GetStringUTF16(IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION));
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(), custom_message);

  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::FAIL_CLOSED);
  EXPECT_EQ(
      dialog_delegate.GetDialogTitle(),
      l10n_util::GetStringUTF16(IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION));
  EXPECT_EQ(dialog_delegate.GetAndroidDialogMessage(), custom_message);
}

TEST_P(ContentAnalysisDialogDelegateAndroidPasteTest,
       PasteWarningJustificationGatesAcceptButton) {
  FakeContentAnalysisDelegate delegate;
  delegate.set_requires_justification(true);

  TestDialogDelegate dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, GetParam(), /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);
  dialog_delegate.UpdateStateFromFinalResult(
      FinalContentAnalysisResult::WARNING);

  auto buttons = dialog_delegate.GetDialogButtons();
  EXPECT_FALSE(buttons.accept_enabled);

  dialog_delegate.SetJustificationForTesting(u"valid reason");
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_TRUE(buttons.accept_enabled);

  dialog_delegate.SetJustificationForTesting(u"");
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_FALSE(buttons.accept_enabled);

  dialog_delegate.SetJustificationForTesting(std::u16string(
      ContentAnalysisDialogDelegateBase::kMaxBypassJustificationLength + 1,
      u'a'));
  buttons = dialog_delegate.GetDialogButtons();
  EXPECT_FALSE(buttons.accept_enabled);
}

TEST_F(ContentAnalysisDialogDelegateAndroidTest,
       CanShowDialogRequiresTabAndModalDialogManager) {
  FakeContentAnalysisDelegate delegate;
  std::unique_ptr<TabAndroid> tab =
      TabAndroid::CreateForTesting(profile(), 1, CreateTestWebContents());
  ContentAnalysisDialogDelegateAndroid dialog_delegate(
      &delegate,
      base::BindRepeating(&TabAndroid::web_contents,
                          base::Unretained(tab.get())),
      /*is_cloud=*/true, DeepScanAccessPoint::PASTE, /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);

  // Detached tab: cannot show without a window.
  EXPECT_FALSE(dialog_delegate.CanShowDialog());

  // Attached to a window without a ModalDialogManager: cannot show.
  auto window = ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(tab->web_contents()->GetNativeView());
  EXPECT_FALSE(dialog_delegate.CanShowDialog());

  // Once the window has a ModalDialogManager, a tab can show a dialog, while a
  // WebContents without a TabAndroid still cannot.
  auto fake_modal_dialog_manager =
      ui::FakeModalDialogManagerBridge::CreateForTab(
          window->get(), /*use_empty_java_presenter=*/true);
  EXPECT_TRUE(dialog_delegate.CanShowDialog());

  window->get()->AddChild(web_contents()->GetNativeView());
  ContentAnalysisDialogDelegateAndroid tabless_dialog_delegate(
      &delegate,
      base::BindRepeating(
          &ContentAnalysisDialogDelegateAndroidTest::web_contents,
          base::Unretained(this)),
      /*is_cloud=*/true, DeepScanAccessPoint::PASTE, /*files_count=*/0,
      FinalContentAnalysisResult::WARNING);
  EXPECT_FALSE(tabless_dialog_delegate.CanShowDialog());

  web_contents()->GetNativeView()->RemoveFromParent();
  tab->web_contents()->GetNativeView()->RemoveFromParent();
}

}  // namespace enterprise_connectors
