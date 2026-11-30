// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_controller.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/memory/weak_ptr.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_view.h"
#include "chrome/browser/ui/autofill/email_verifier/mock_email_verification_popup_view.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/ui/popup_open_enums.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace views {
class Widget;
}

namespace autofill {
namespace {

using ::base::test::TestFuture;
using ::testing::Return;
using EmailVerificationPermissionUiStatus =
    AutofillClient::EmailVerificationPermissionUiStatus;

constexpr gfx::RectF kDefaultBounds(0, 0, 10, 10);
constexpr char16_t kDefaultEmail[] = u"user@example.com";

url::Origin DefaultOrigin() {
  return url::Origin::Create(GURL("https://issuer.com"));
}

class EmailVerificationPopupControllerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  EmailVerificationPopupControllerTest() = default;
  ~EmailVerificationPopupControllerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    controller_ =
        std::make_unique<EmailVerificationPopupController>(web_contents());
  }

  void TearDown() override {
    controller_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  EmailVerificationPopupController& controller() { return *controller_; }
  void ResetController() { controller_.reset(); }

  std::unique_ptr<MockEmailVerificationPopupView> SetupMockViewFactory() {
    auto mock_view = std::make_unique<MockEmailVerificationPopupView>();
    controller().set_view_factory_for_testing(base::BindRepeating(
        [](base::WeakPtr<MockEmailVerificationPopupView> view,
           base::WeakPtr<EmailVerificationPopupController> delegate,
           views::Widget* parent_widget, const url::Origin& issuer_origin,
           const gfx::Image& issuer_logo, const std::u16string& email,
           base::OnceCallback<void(bool)> callback,
           base::RepeatingClosure on_settings_link_clicked)
            -> base::WeakPtr<EmailVerificationPopupView> {
          view->set_decision_callback(std::move(callback));
          view->set_settings_link_callback(std::move(on_settings_link_clicked));
          return view->GetWeakPtr();
        },
        mock_view->GetWeakPtr()));
    return mock_view;
  }

 private:
  std::unique_ptr<EmailVerificationPopupController> controller_;
};

// Tests that the controller initializes in a non-loading state and provides
// correct AutofillPopupViewDelegate default properties.
TEST_F(EmailVerificationPopupControllerTest, InitialStateAndDelegateGetters) {
  EXPECT_FALSE(controller().is_loading());
  EXPECT_EQ(controller().anchor_type(), PopupAnchorType::kField);
  EXPECT_EQ(controller().GetElementTextDirection(),
            base::i18n::TextDirection::UNKNOWN_DIRECTION);
  EXPECT_EQ(controller().GetWebContents(), web_contents());
  EXPECT_EQ(controller().container_view(),
            web_contents()->GetContentNativeView());
  EXPECT_TRUE(controller().element_bounds().IsEmpty());
}

// Tests that calling Show invokes the view factory, retains the element bounds,
// and leaves the callback pending until the user interacts.
TEST_F(EmailVerificationPopupControllerTest, ShowInvokesViewFactory) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_EQ(controller().element_bounds(), kDefaultBounds);
  EXPECT_FALSE(controller().is_loading());
  EXPECT_FALSE(future.IsReady());

  // Dismiss to clean up cleanly before test tear down.
  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
}

// Tests that `HasFocus()` reports whether the popup view has focus while it is
// showing, and returns false when no popup is showing.
TEST_F(EmailVerificationPopupControllerTest, HasFocusReflectsViewFocus) {
  EXPECT_FALSE(controller().HasFocus());

  std::unique_ptr<MockEmailVerificationPopupView> mock_view =
      SetupMockViewFactory();
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, base::DoNothing(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, IsActive)
      .WillOnce(Return(true))
      .WillOnce(Return(false));
  EXPECT_TRUE(controller().HasFocus());
  EXPECT_FALSE(controller().HasFocus());

  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
  EXPECT_FALSE(controller().HasFocus());
}

// Tests that calling Show with a `nullptr` WebContents resolves callback with
// kOther.
TEST_F(EmailVerificationPopupControllerTest,
       ShowWithNullWebContentsResolvesCallbackWithOther) {
  auto controller = std::make_unique<EmailVerificationPopupController>(
      /*web_contents=*/nullptr);

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller->Show(kDefaultBounds, DefaultOrigin(), gfx::Image(), kDefaultEmail,
                   future.GetCallback(), base::DoNothing(), base::DoNothing());

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kOther);
}

// Tests that if view creation fails, Show resolves callback with kOther.
TEST_F(EmailVerificationPopupControllerTest,
       ShowEarlyReturnWhenViewFactoryFailsResolvesCallback) {
  controller().set_view_factory_for_testing(base::BindRepeating(
      [](base::WeakPtr<EmailVerificationPopupController>, views::Widget*,
         const url::Origin&, const gfx::Image&, const std::u16string&,
         base::OnceCallback<void(bool)>,
         base::RepeatingClosure) -> base::WeakPtr<EmailVerificationPopupView> {
        return base::WeakPtr<EmailVerificationPopupView>();
      }));

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kOther);
}

// Tests that confirming the prompt (clicking Verify) transitions the popup view
// to loading, sets is_loading to true, and resolves the callback with kAllowed.
TEST_F(EmailVerificationPopupControllerTest,
       ConfirmPromptTransitionsToLoadingAndResolvesAllowed) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, ShowLoadingState);
  EXPECT_CALL(*mock_view, Hide).Times(0);
  mock_view->RunDecisionCallback(true);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kAllowed);
  EXPECT_TRUE(controller().is_loading());

  // Clean up the active loading view.
  testing::Mock::VerifyAndClearExpectations(mock_view.get());
  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
  EXPECT_FALSE(controller().is_loading());
}

// Tests that canceling the prompt (clicking Don't allow) hides the view,
// resets is_loading to false, and resolves callback with kDeclined.
TEST_F(EmailVerificationPopupControllerTest,
       CancelPromptHidesViewAndResolvesDeclined) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, Hide);
  mock_view->RunDecisionCallback(false);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kDeclined);
  EXPECT_FALSE(controller().is_loading());
}

// Tests that user interaction on the WebContents (clicking outside) while the
// prompt is showing hides the view and resolves callback with kUserAborted.
TEST_F(EmailVerificationPopupControllerTest,
       UserInteractionDismissesWhenNotLoading) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, Hide);
  blink::WebMouseEvent mouse_event;
  controller().DidGetUserInteraction(mouse_event);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kUserAborted);
  EXPECT_FALSE(controller().is_loading());
}

// Tests that user interaction on the WebContents while the prompt is loading
// is ignored so that the spinner remains visible.
TEST_F(EmailVerificationPopupControllerTest,
       UserInteractionIgnoredWhenLoading) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, ShowLoadingState);
  mock_view->RunDecisionCallback(true);
  EXPECT_TRUE(controller().is_loading());

  EXPECT_CALL(*mock_view, Hide).Times(0);
  blink::WebMouseEvent mouse_event;
  controller().DidGetUserInteraction(mouse_event);
  EXPECT_TRUE(controller().is_loading());

  testing::Mock::VerifyAndClearExpectations(mock_view.get());
  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
}

// Tests that user interaction when no view is open is a safe no-op.
TEST_F(EmailVerificationPopupControllerTest, UserInteractionIgnoredWhenNoView) {
  blink::WebMouseEvent mouse_event;
  controller().DidGetUserInteraction(mouse_event);
  EXPECT_FALSE(controller().is_loading());
}

// Tests mapping of SuggestionHidingReason to
// EmailVerificationPermissionUiStatus when the popup is not loading.
TEST_F(EmailVerificationPopupControllerTest, HideReasonsMappingWhenNotLoading) {
  const struct {
    SuggestionHidingReason reason;
    EmailVerificationPermissionUiStatus expected_status;
  } kTestCases[] = {
      {SuggestionHidingReason::kUserAborted,
       EmailVerificationPermissionUiStatus::kUserAborted},
      {SuggestionHidingReason::kFocusChanged,
       EmailVerificationPermissionUiStatus::kUserAborted},
      {SuggestionHidingReason::kEndEditing,
       EmailVerificationPermissionUiStatus::kUserAborted},
      {SuggestionHidingReason::kTabGone,
       EmailVerificationPermissionUiStatus::kTabGone},
      {SuggestionHidingReason::kWidgetChanged,
       EmailVerificationPermissionUiStatus::kWidgetChanged},
      {SuggestionHidingReason::kOverlappingWithAnotherPrompt,
       EmailVerificationPermissionUiStatus::kOverlappingPrompt},
      {SuggestionHidingReason::kOverlappingWithPictureInPictureWindow,
       EmailVerificationPermissionUiStatus::kOverlappingPrompt},
      {SuggestionHidingReason::kContextMenuOpened,
       EmailVerificationPermissionUiStatus::kOverlappingPrompt},
      {SuggestionHidingReason::kContentAreaMoved,
       EmailVerificationPermissionUiStatus::kOther},
      {SuggestionHidingReason::kRendererEvent,
       EmailVerificationPermissionUiStatus::kOther},
      {SuggestionHidingReason::kInsufficientSpace,
       EmailVerificationPermissionUiStatus::kOther},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "Reason: " << static_cast<int>(test_case.reason));
    auto mock_view = SetupMockViewFactory();

    TestFuture<EmailVerificationPermissionUiStatus> future;
    controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                      kDefaultEmail, future.GetCallback(), base::DoNothing(),
                      base::DoNothing());

    EXPECT_CALL(*mock_view, Hide);
    controller().Hide(test_case.reason);

    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(future.Get(), test_case.expected_status);
  }
}

// Tests that transient hide reasons are suppressed while in the loading state.
TEST_F(EmailVerificationPopupControllerTest,
       LoadingStateSuppressesTransientHideReasons) {
  const SuggestionHidingReason kTransientReasons[] = {
      SuggestionHidingReason::kUserAborted,
      SuggestionHidingReason::kFocusChanged,
      SuggestionHidingReason::kEndEditing,
      SuggestionHidingReason::kWidgetChanged,
      SuggestionHidingReason::kContentAreaMoved,
      SuggestionHidingReason::kElementOutsideOfContentArea,
      SuggestionHidingReason::kRendererEvent,
      SuggestionHidingReason::kInsufficientSpace,
      SuggestionHidingReason::kOverlappingWithAnotherPrompt,
      SuggestionHidingReason::kOverlappingWithPictureInPictureWindow,
      SuggestionHidingReason::kContextMenuOpened,
  };

  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, ShowLoadingState);
  EXPECT_CALL(*mock_view, Hide).Times(0);
  mock_view->RunDecisionCallback(true);
  EXPECT_TRUE(controller().is_loading());

  for (SuggestionHidingReason reason : kTransientReasons) {
    controller().Hide(reason);
    EXPECT_TRUE(controller().is_loading());
  }

  // Explicit dismissal closes the view.
  testing::Mock::VerifyAndClearExpectations(mock_view.get());
  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
  EXPECT_FALSE(controller().is_loading());
}

// Tests that fatal hide reasons (e.g. kTabGone, kAttachInterstitialPage,
// kViewDestroyed) are NOT suppressed even while in the loading state.
TEST_F(EmailVerificationPopupControllerTest,
       LoadingStateDoesNotSuppressFatalHideReasons) {
  const SuggestionHidingReason kFatalReasons[] = {
      SuggestionHidingReason::kTabGone,
      SuggestionHidingReason::kAttachInterstitialPage,
      SuggestionHidingReason::kViewDestroyed,
  };

  for (SuggestionHidingReason reason : kFatalReasons) {
    SCOPED_TRACE(testing::Message()
                 << "Fatal Reason: " << static_cast<int>(reason));
    auto mock_view = SetupMockViewFactory();

    TestFuture<EmailVerificationPermissionUiStatus> future;
    controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                      kDefaultEmail, future.GetCallback(), base::DoNothing(),
                      base::DoNothing());

    EXPECT_CALL(*mock_view, ShowLoadingState);
    mock_view->RunDecisionCallback(true);
    EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kAllowed);
    EXPECT_TRUE(controller().is_loading());

    EXPECT_CALL(*mock_view, Hide);
    controller().Hide(reason);
    EXPECT_FALSE(controller().is_loading());
  }
}

// Tests that calling Dismiss while a popup is showing resolves callback with
// kOther and hides the view.
TEST_F(EmailVerificationPopupControllerTest, DismissWhileShowingResolvesOther) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kOther);
  EXPECT_FALSE(controller().is_loading());
}

// Tests that calling Dismiss while a popup is loading hides the view and resets
// is_loading to false.
TEST_F(EmailVerificationPopupControllerTest, DismissWhileLoadingResetsLoading) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, ShowLoadingState);
  mock_view->RunDecisionCallback(true);
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kAllowed);
  EXPECT_TRUE(controller().is_loading());

  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
  EXPECT_FALSE(controller().is_loading());
}

// Tests that calling Dismiss when no popup is open is a safe no-op.
TEST_F(EmailVerificationPopupControllerTest, DismissWhenClosedIsNoOp) {
  controller().Dismiss();
  EXPECT_FALSE(controller().is_loading());
}

// Tests that calling Show while a previous popup is open resolves the first
// popup's callback with kOther, hides the first view, and displays the new
// popup.
TEST_F(EmailVerificationPopupControllerTest,
       OverlappingShowWhileShowingReplacesPopup) {
  auto first_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> first_future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, first_future.GetCallback(),
                    base::DoNothing(), base::DoNothing());

  auto second_view = SetupMockViewFactory();
  EXPECT_CALL(*first_view, Hide);

  TestFuture<EmailVerificationPermissionUiStatus> second_future;
  controller().Show(gfx::RectF(20, 20, 10, 10), DefaultOrigin(), gfx::Image(),
                    u"second@example.com", second_future.GetCallback(),
                    base::DoNothing(), base::DoNothing());
  EXPECT_EQ(controller().element_bounds(), gfx::RectF(20, 20, 10, 10));

  ASSERT_TRUE(first_future.IsReady());
  EXPECT_EQ(first_future.Get(), EmailVerificationPermissionUiStatus::kOther);
  EXPECT_FALSE(second_future.IsReady());

  EXPECT_CALL(*second_view, Hide);
  controller().Dismiss();
  EXPECT_TRUE(second_future.IsReady());
  EXPECT_EQ(second_future.Get(), EmailVerificationPermissionUiStatus::kOther);
}

// Tests that calling Show while a popup is actively in the loading state
// rejects the overlapping request with kOverlappingPrompt and preserves the
// active loading popup.
TEST_F(EmailVerificationPopupControllerTest,
       OverlappingShowWhileLoadingRejected) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> first_future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, first_future.GetCallback(),
                    base::DoNothing(), base::DoNothing());

  EXPECT_CALL(*mock_view, ShowLoadingState);
  mock_view->RunDecisionCallback(true);
  EXPECT_EQ(first_future.Get(), EmailVerificationPermissionUiStatus::kAllowed);
  EXPECT_TRUE(controller().is_loading());

  // Attempt overlapping Show while still loading.
  EXPECT_CALL(*mock_view, Hide).Times(0);
  TestFuture<EmailVerificationPermissionUiStatus> second_future;
  controller().Show(gfx::RectF(20, 20, 10, 10), DefaultOrigin(), gfx::Image(),
                    u"second@example.com", second_future.GetCallback(),
                    base::DoNothing(), base::DoNothing());

  EXPECT_EQ(second_future.Get(),
            EmailVerificationPermissionUiStatus::kOverlappingPrompt);
  EXPECT_TRUE(controller().is_loading());
  EXPECT_EQ(controller().element_bounds(), kDefaultBounds);

  // Clean up first popup.
  testing::Mock::VerifyAndClearExpectations(mock_view.get());
  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();
}

// Tests that if ViewDestroyed is called directly, the callback is resolved with
// kViewDestroyedDirectly.
TEST_F(EmailVerificationPopupControllerTest,
       ViewDestroyedDirectlyResolvesCallback) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  controller().ViewDestroyed();
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(),
            EmailVerificationPermissionUiStatus::kViewDestroyedDirectly);
}

// Tests that calling ViewDestroyed while a popup is loading resets is_loading
// to false and ensures subsequent Dismiss calls are safe no-ops.
TEST_F(EmailVerificationPopupControllerTest,
       ViewDestroyedWhileLoadingResetsLoading) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, ShowLoadingState);
  mock_view->RunDecisionCallback(true);
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kAllowed);
  EXPECT_TRUE(controller().is_loading());

  // Since the native view is destroyed directly, Hide() is not called on the
  // view.
  EXPECT_CALL(*mock_view, Hide).Times(0);
  controller().ViewDestroyed();
  EXPECT_FALSE(controller().is_loading());

  // Subsequent dismissal is a safe no-op.
  controller().Dismiss();
  EXPECT_FALSE(controller().is_loading());
}

// Tests that destroying the controller while a popup is showing hides the view
// and resolves callback with kOther.
TEST_F(EmailVerificationPopupControllerTest,
       ControllerDestructionWhileShowingResolvesCallback) {
  auto mock_view = SetupMockViewFactory();

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    base::DoNothing());

  EXPECT_CALL(*mock_view, Hide);
  ResetController();

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kOther);
}

// Tests that clicking the settings link invokes the callback and ignores stale
// clicks after the popup is dismissed.
TEST_F(EmailVerificationPopupControllerTest,
       SettingsLinkClickInvokesCallbackAndIgnoresStaleClicksAfterDismiss) {
  auto mock_view = SetupMockViewFactory();
  base::MockCallback<base::RepeatingClosure> on_settings_link_clicked;

  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, base::DoNothing(), base::DoNothing(),
                    on_settings_link_clicked.Get());

  EXPECT_CALL(on_settings_link_clicked, Run).Times(1);
  mock_view->RunSettingsLinkCallback();

  EXPECT_CALL(*mock_view, Hide);
  controller().Dismiss();

  // Stale clicks after HideImpl() invalidates weak pointers must be ignored.
  EXPECT_CALL(on_settings_link_clicked, Run).Times(0);
  mock_view->RunSettingsLinkCallback();
}

// Tests that synchronously dismissing the popup inside the settings link
// callback (e.g. when opening settings switches tabs) is safe.
TEST_F(EmailVerificationPopupControllerTest,
       SettingsLinkClickSafeOnReentrantDismiss) {
  auto mock_view = SetupMockViewFactory();
  base::MockCallback<base::RepeatingClosure> on_settings_link_clicked;

  TestFuture<EmailVerificationPermissionUiStatus> future;
  controller().Show(kDefaultBounds, DefaultOrigin(), gfx::Image(),
                    kDefaultEmail, future.GetCallback(), base::DoNothing(),
                    on_settings_link_clicked.Get());

  EXPECT_CALL(on_settings_link_clicked, Run).WillOnce([&]() {
    controller().Hide(SuggestionHidingReason::kTabGone);
  });
  EXPECT_CALL(*mock_view, Hide);
  mock_view->RunSettingsLinkCallback();

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), EmailVerificationPermissionUiStatus::kTabGone);
}

}  // namespace
}  // namespace autofill
