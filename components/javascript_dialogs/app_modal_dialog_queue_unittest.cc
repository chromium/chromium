// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/javascript_dialogs/app_modal_dialog_queue.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_manager.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace javascript_dialogs {
namespace {

// A view, a la what is returned by AppModalDialogManager::AppModalViewFactory,
// to own an AppModalDialogController.
class FakeView final : public AppModalDialogView {
 public:
  explicit FakeView(std::unique_ptr<AppModalDialogController> controller)
      : controller_(std::move(controller)) {}

  void ShowAppModalDialog() final { is_showing_ = true; }

  void ActivateAppModalDialog() final {}

  // Real views notify their controller that the dialog was dismissed when they
  // are closed.
  void CloseAppModalDialog() final {
    ASSERT_TRUE(controller_);
    controller_->OnCancel(/*suppress_js_messages=*/false);
  }

  void AcceptAppModalDialog() final {
    ASSERT_TRUE(controller_);
    controller_->OnAccept(/*prompt_text=*/u"",
                          /*suppress_js_messages=*/false);
  }

  void CancelAppModalDialog() final {
    ASSERT_TRUE(controller_);
    controller_->OnCancel(/*suppress_js_messages=*/false);
  }

  // This implementation mimics `JavaScriptAppModalDialogCocoa`, which returns
  // true iff `ShowAppModalDialog()` was called. This is useful so the test can
  // verify the method was called.
  //
  // In comparison, `AppModalDialogViewAndroid` returns true unconditionally,
  // and `AppModalDialogViewViews` returns true iff the widget is visible.
  bool IsShowing() const final { return is_showing_; }

 private:
  std::unique_ptr<AppModalDialogController> controller_;
  bool is_showing_ = false;
};

class TestDialogControllerBase : public AppModalDialogController {
 public:
  explicit TestDialogControllerBase(
      bool* was_destroyed = nullptr,
      content::JavaScriptDialogManager::DialogClosedCallback callback =
          base::DoNothing())
      : AppModalDialogController(nullptr,
                                 &extra_data_,
                                 u"test",
                                 content::JAVASCRIPT_DIALOG_TYPE_ALERT,
                                 u"msg",
                                 u"",
                                 false,
                                 false,
                                 false,
                                 std::move(callback)),
        was_destroyed_(was_destroyed) {}

  ~TestDialogControllerBase() override {
    if (was_destroyed_) {
      *was_destroyed_ = true;
    }
  }

 private:
  ExtraDataMap extra_data_;
  raw_ptr<bool> was_destroyed_ = nullptr;
};

// A dialog controller whose ShowModalDialog() sets `view_` to the fake owning
// view, allowing CompleteDialog() to trigger ShowNextDialog() on destruction.
class TestDialogController : public TestDialogControllerBase {
 public:
  TestDialogController(bool* was_shown,
                       bool* was_destroyed,
                       std::unique_ptr<FakeView>* owning_view,
                       content::JavaScriptDialogManager::DialogClosedCallback
                           callback = base::DoNothing())
      : TestDialogControllerBase(was_destroyed, std::move(callback)),
        was_shown_(was_shown),
        owning_view_(owning_view) {}

  void ShowModalDialog(
      std::unique_ptr<AppModalDialogController> controller) override {
    if (was_shown_) {
      *was_shown_ = true;
    }
    *owning_view_ = std::make_unique<FakeView>(std::move(controller));
    view_ = owning_view_->get();

    // TODO(crbug.com/597339904): This mimics the production code. The test
    // should actually call the production `ShowModalDialog()`, and only replace
    // the view factory.
    view_->ShowAppModalDialog();
  }

  void TriggerComplete() { CompleteDialog(); }

 private:
  raw_ptr<bool> was_shown_ = nullptr;
  raw_ptr<std::unique_ptr<FakeView>> owning_view_ = nullptr;
};

// A dialog controller that fails the test if shown. Used to verify that
// CancelAllDialogs() prevents queued dialogs from being displayed.
class FailIfShownDialogController final : public TestDialogControllerBase {
 public:
  using TestDialogControllerBase::TestDialogControllerBase;

  void ShowModalDialog(
      std::unique_ptr<AppModalDialogController> controller) final {
    ADD_FAILURE() << "Dialog must not be shown after CancelAllDialogs()";
  }
};

class AppModalDialogQueueTest : public testing::Test {
 protected:
  void TearDown() override {
    AppModalDialogQueue::GetInstance()->ResetForTesting();
  }
};

// A simplified TestDialogController that takes only a close callback instead of
// boolean flags.
class CallbackDialogController final : public TestDialogController {
 public:
  CallbackDialogController(
      std::unique_ptr<FakeView>* owning_view,
      content::JavaScriptDialogManager::DialogClosedCallback callback)
      : TestDialogController(/*was_shown=*/nullptr,
                             /*was_destroyed=*/nullptr,
                             owning_view,
                             std::move(callback)) {}
};

// Verifies that CancelAllDialogs() prevents queued dialogs from being shown
// when the active dialog completes during shutdown.
TEST_F(AppModalDialogQueueTest, CancelAllDialogsPreventsShowDuringShutdown) {
  auto* queue = AppModalDialogQueue::GetInstance();

  bool dialog1_shown = false;
  std::unique_ptr<FakeView> dialog1_view;
  bool dialog2_destroyed = false;

  auto dialog1 = std::make_unique<TestDialogController>(
      &dialog1_shown, /*was_destroyed=*/nullptr, &dialog1_view);
  auto* dialog1_ptr = dialog1.get();

  queue->AddDialog(std::move(dialog1));
  ASSERT_TRUE(dialog1_shown);
  ASSERT_TRUE(queue->HasActiveDialog());

  auto dialog2 =
      std::make_unique<FailIfShownDialogController>(&dialog2_destroyed);

  queue->AddDialog(std::move(dialog2));
  ASSERT_FALSE(dialog2_destroyed);

  // Without this call, dialog1->TriggerComplete() would show dialog2.
  queue->CancelAllDialogs();
  EXPECT_TRUE(dialog2_destroyed);

  dialog1_ptr->TriggerComplete();
  EXPECT_FALSE(queue->HasActiveDialog());

  dialog1_ptr->Invalidate();
}

TEST_F(AppModalDialogQueueTest, AddDialogDeletesAfterShutdown) {
  auto* queue = AppModalDialogQueue::GetInstance();

  queue->CancelAllDialogs();

  bool destroyed = false;
  auto dialog = std::make_unique<FailIfShownDialogController>(&destroyed);
  queue->AddDialog(std::move(dialog));

  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(queue->HasActiveDialog());
}

TEST_F(AppModalDialogQueueTest, ShowNextDialogDrainsQueueAfterShutdown) {
  auto* queue = AppModalDialogQueue::GetInstance();

  bool dialog1_shown = false;
  std::unique_ptr<FakeView> dialog1_view;

  auto dialog1 = std::make_unique<TestDialogController>(
      &dialog1_shown, /*was_destroyed=*/nullptr, &dialog1_view);
  auto* dialog1_ptr = dialog1.get();

  queue->AddDialog(std::move(dialog1));
  ASSERT_TRUE(dialog1_shown);

  bool destroyed2 = false;
  bool destroyed3 = false;
  queue->AddDialog(std::make_unique<FailIfShownDialogController>(&destroyed2));
  queue->AddDialog(std::make_unique<FailIfShownDialogController>(&destroyed3));

  queue->CancelAllDialogs();
  EXPECT_TRUE(destroyed2);
  EXPECT_TRUE(destroyed3);

  dialog1_ptr->TriggerComplete();
  EXPECT_FALSE(queue->HasActiveDialog());

  dialog1_ptr->Invalidate();
}

// Returns a DialogClosedCallback that re-entrantly cancels all dialogs for the
// test WebContents (nullptr), and records that it ran.
content::JavaScriptDialogManager::DialogClosedCallback
MakeReentrantCancelCallback(bool* callback_ran) {
  return base::BindOnce(
      [](bool* callback_ran, bool /*success*/,
         const std::u16string& /*user_input*/) {
        *callback_ran = true;
        // This invalidates the active dialog, whose view then dispatches
        // OnCancel -> CompleteDialog -> ShowNextDialog -> GetNextDialog, which
        // drains and destroys the invalidated dialogs still in the queue - one
        // of which is the dialog whose Invalidate() is running this callback.
        AppModalDialogManager::GetInstance()->CancelDialogs(
            /*web_contents=*/nullptr, /*reset_state=*/false);
      },
      callback_ran);
}

// Regression test for https://crbug.com/560439699: a queued dialog's closed
// callback re-entrantly cancels dialogs, which destroys the queued dialogs
// while AppModalDialogController::Invalidate() and the CancelDialogs() loop
// iterating the queue are still on the stack.
TEST_F(AppModalDialogQueueTest, ReentrantCancelDialogsDuringInvalidate) {
  auto* queue = AppModalDialogQueue::GetInstance();
  auto* manager = AppModalDialogManager::GetInstance();

  bool dialog1_shown = false;
  bool dialog1_destroyed = false;
  bool dialog2_destroyed = false;
  bool dialog3_destroyed = false;
  bool callback_ran = false;
  std::unique_ptr<FakeView> dialog1_view;

  queue->AddDialog(std::make_unique<TestDialogController>(
      &dialog1_shown, &dialog1_destroyed, &dialog1_view));
  ASSERT_TRUE(dialog1_shown);
  ASSERT_TRUE(queue->HasActiveDialog());

  queue->AddDialog(std::make_unique<TestDialogControllerBase>(
      &dialog2_destroyed, MakeReentrantCancelCallback(&callback_ran)));
  queue->AddDialog(
      std::make_unique<TestDialogControllerBase>(&dialog3_destroyed));

  manager->CancelDialogs(/*web_contents=*/nullptr, /*reset_state=*/false);

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(dialog2_destroyed);
  EXPECT_TRUE(dialog3_destroyed);
  EXPECT_FALSE(queue->HasActiveDialog());
  // The active dialog is owned by its view, so it outlives the cancellation.
  EXPECT_FALSE(dialog1_destroyed);
}

// Regression test for https://crbug.com/560439699: the same re-entrancy, but
// entered through AppModalDialogQueue::InvalidateAndClearQueuedDialogs(). The
// re-entrant ShowNextDialog() must not drain (and destroy) the dialogs that the
// outer invalidation loop is still walking over.
TEST_F(AppModalDialogQueueTest, ReentrantCancelDuringCancelAllDialogs) {
  auto* queue = AppModalDialogQueue::GetInstance();

  bool dialog1_shown = false;
  bool dialog1_destroyed = false;
  bool dialog2_destroyed = false;
  bool dialog3_destroyed = false;
  bool callback_ran = false;
  std::unique_ptr<FakeView> dialog1_view;

  queue->AddDialog(std::make_unique<TestDialogController>(
      &dialog1_shown, &dialog1_destroyed, &dialog1_view));
  ASSERT_TRUE(dialog1_shown);
  ASSERT_TRUE(queue->HasActiveDialog());

  queue->AddDialog(std::make_unique<TestDialogControllerBase>(
      &dialog2_destroyed, MakeReentrantCancelCallback(&callback_ran)));
  queue->AddDialog(
      std::make_unique<TestDialogControllerBase>(&dialog3_destroyed));

  queue->CancelAllDialogs();

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(dialog2_destroyed);
  EXPECT_TRUE(dialog3_destroyed);
  EXPECT_FALSE(queue->HasActiveDialog());
  // The active dialog is owned by its view, so it outlives the cancellation.
  EXPECT_FALSE(dialog1_destroyed);
}

// Methods that will close the active dialog.
enum class CloseMethod {
  kInvalidate,
  kOnAccept,
  kOnCancel,
  kOnClose,
};

// A test suite that specifies the exact order that the close callback is
// invoked and observable state changes when dialogs are closed by various
// methods. It mainly exists to document the flow of control, since it's hard to
// tell from the code, and detect changes that may have unexpected side effects.
//
// If this fails, a refactor has changed the observable behaviour: check if any
// production caller has a dependency on that behaviour (many layers have hidden
// dependencies), and update the test as needed.
class AppModalDialogQueueCloseMethodTest
    : public AppModalDialogQueueTest,
      public ::testing::WithParamInterface<CloseMethod> {
 protected:
  void SetUp() override {
    AppModalDialogQueueTest::SetUp();

    // Queue starts empty, with no active dialog.
    auto* queue = AppModalDialogQueue::GetInstance();
    ASSERT_TRUE(queue);
    ASSERT_FALSE(queue->HasActiveDialog());
    ASSERT_EQ(queue->active_dialog(), nullptr);
    ASSERT_EQ(queue->GetNumQueuedDialogsForTesting(), 0u);
  }

  // Closes `controller` using `CloseMethod`.
  void CloseWithMethod(
      AppModalDialogController* controller,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    // Should only be called while `controller` is active.
    ASSERT_TRUE(controller);
    ASSERT_TRUE(controller->view());
    switch (GetParam()) {
      case CloseMethod::kInvalidate:
        // This will call `FakeView::CloseAppModalDialog`, which closes the
        // dialog.
        controller->Invalidate();
        return;
      case CloseMethod::kOnAccept:
        controller->view()->AcceptAppModalDialog();
        return;
      case CloseMethod::kOnCancel:
        controller->view()->CancelAppModalDialog();
        return;
      case CloseMethod::kOnClose:
        controller->OnClose();
        return;
    }
    FAIL() << "Unrecognized CloseMethod: " << static_cast<int>(GetParam());
  }

  // Invalidates the active dialog (if any) and all queued dialogs. This must be
  // called before dialogs go out of scope to avoid CHECK's in the destructor.
  void InvalidateAllDialogs() {
    auto* queue = AppModalDialogQueue::GetInstance();
    ASSERT_TRUE(queue);
    queue->CancelAllDialogs();
    // Invalidate the active dialog last so there are no queued dialogs to show.
    if (queue->active_dialog()) {
      queue->active_dialog()->Invalidate();
    }
  }

  // Validates the observable state of a dialog that's showing. `expect_valid`
  // is false if the dialog is expected to be invalidated, but not yet closed.
  void ExpectDialogIsShowing(
      base::WeakPtr<AppModalDialogController> dialog,
      bool expect_valid = true,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    ASSERT_TRUE(dialog);

    EXPECT_EQ(dialog->IsValid(), expect_valid);
    ASSERT_TRUE(dialog->view());
    EXPECT_TRUE(dialog->view()->IsShowing());

    auto* queue = AppModalDialogQueue::GetInstance();
    ASSERT_TRUE(queue);
    EXPECT_TRUE(queue->HasActiveDialog());
    EXPECT_EQ(queue->active_dialog(), dialog.get());
  }

  // Validates the observable state of a dialog that was showing but is now
  // closed.
  void ExpectDialogNoLongerShowing(
      base::WeakPtr<AppModalDialogController> dialog,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    ASSERT_TRUE(dialog);

    // Dialog should always be invalidated before closing.
    EXPECT_FALSE(dialog->IsValid());
    EXPECT_EQ(dialog->view(), nullptr);

    // There may be no active dialog, or a different one.
    EXPECT_NE(AppModalDialogQueue::GetInstance()->active_dialog(),
              dialog.get());
  }

  // Validates the observable state of a dialog that has never been shown.
  // `expect_valid` is false if the dialog is expected to be invalidated.
  void ExpectDialogNeverShown(
      base::WeakPtr<AppModalDialogController> dialog,
      bool expect_valid = true,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    ASSERT_TRUE(dialog);

    EXPECT_EQ(dialog->IsValid(), expect_valid);
    EXPECT_EQ(dialog->view(), nullptr);

    // There may be no active dialog, or a different one.
    EXPECT_NE(AppModalDialogQueue::GetInstance()->active_dialog(),
              dialog.get());
  }

  // Validates the observable state of a dialog whose close callback is running.
  // `next_dialog` is the next dialog in the queue or nullptr if the queue is
  // empty.
  void ExpectCloseCallbackState(
      base::WeakPtr<AppModalDialogController> closing_dialog,
      base::WeakPtr<AppModalDialogController> next_dialog,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    // The closing dialog is owned by the view, so not yet deleted.
    ASSERT_TRUE(closing_dialog);

    switch (GetParam()) {
      case CloseMethod::kInvalidate:
      case CloseMethod::kOnClose:
        // These methods invoke the close callback before `ShowNextDialog()`,
        // so `closing_dialog` is still active but not valid.
        ExpectDialogIsShowing(closing_dialog, /*expect_valid=*/false);
        if (next_dialog) {
          // If there's another dialog in the queue, it's valid but not active.
          ExpectDialogNeverShown(next_dialog, /*expect_valid=*/true);
        }
        return;
      case CloseMethod::kOnAccept:
      case CloseMethod::kOnCancel:
        // These methods invoke the close callback after `ShowNextDialog()`, so
        // `next_dialog` (if any) is now active.
        ExpectDialogNoLongerShowing(closing_dialog);
        if (next_dialog) {
          ExpectDialogIsShowing(next_dialog);
        } else {
          auto* queue = AppModalDialogQueue::GetInstance();
          ASSERT_TRUE(queue);
          EXPECT_FALSE(queue->HasActiveDialog());
          EXPECT_EQ(queue->active_dialog(), nullptr);
        }
        return;
    }
    FAIL() << "Unrecognized CloseMethod: " << static_cast<int>(GetParam());
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         AppModalDialogQueueCloseMethodTest,
                         ::testing::Values(CloseMethod::kInvalidate,
                                           CloseMethod::kOnAccept,
                                           CloseMethod::kOnCancel,
                                           CloseMethod::kOnClose));

TEST_P(AppModalDialogQueueCloseMethodTest, SingleDialog) {
  auto* queue = AppModalDialogQueue::GetInstance();
  ASSERT_TRUE(queue);

  std::unique_ptr<FakeView> view;
  size_t callback_count = 0;
  base::WeakPtr<AppModalDialogController> dialog_ptr;
  auto dialog = std::make_unique<CallbackDialogController>(
      &view, base::BindLambdaForTesting([&](bool, const std::u16string&) {
        callback_count++;
        this->ExpectCloseCallbackState(dialog_ptr, /*next_dialog=*/nullptr);
      }));
  dialog_ptr = dialog->GetWeakPtr();

  // View isn't created until the dialog is first shown.
  EXPECT_FALSE(view);

  // First dialog added is shown immediately.
  ExpectDialogNeverShown(dialog_ptr);
  queue->AddDialog(std::move(dialog));
  ExpectDialogIsShowing(dialog_ptr);
  EXPECT_EQ(queue->GetNumQueuedDialogsForTesting(), 0u);

  // The view is created when the dialog is shown.
  EXPECT_TRUE(view);

  EXPECT_EQ(callback_count, 0u);
  CloseWithMethod(dialog_ptr.get());
  EXPECT_EQ(callback_count, 1u);

  // The active dialog is owned by its view, so it outlives the cancellation.
  ASSERT_TRUE(dialog_ptr);
  if (GetParam() == CloseMethod::kOnClose) {
    // `OnClose()` doesn't call `ShowNextDialog()` until the view deletes it, so
    // the state is the same as in the close callback.
    // TODO(crbug.com/597339904): Make `OnClose()` work like `OnAccept()`.
    ExpectCloseCallbackState(dialog_ptr, /*next_dialog=*/nullptr);
    view.reset();
    EXPECT_FALSE(dialog_ptr);
  } else {
    ExpectDialogNoLongerShowing(dialog_ptr);
  }

  // After the close callback runs (or the view is deleted), the dialog is
  // closed.
  EXPECT_FALSE(queue->HasActiveDialog());
  EXPECT_EQ(queue->active_dialog(), nullptr);
  EXPECT_EQ(queue->GetNumQueuedDialogsForTesting(), 0u);

  // Invalidate dialogs to avoid a crash if the above expectation fail.
  InvalidateAllDialogs();
}

TEST_P(AppModalDialogQueueCloseMethodTest, QueuedDialogs) {
  auto* queue = AppModalDialogQueue::GetInstance();
  ASSERT_TRUE(queue);

  std::unique_ptr<FakeView> view1;
  size_t callback_count1 = 0;
  base::WeakPtr<AppModalDialogController> dialog1_ptr;
  base::WeakPtr<AppModalDialogController> dialog2_ptr;
  auto dialog1 = std::make_unique<CallbackDialogController>(
      &view1, base::BindLambdaForTesting([&](bool, const std::u16string&) {
        callback_count1++;
        this->ExpectCloseCallbackState(dialog1_ptr,
                                       /*next_dialog=*/dialog2_ptr);
      }));
  dialog1_ptr = dialog1->GetWeakPtr();
  EXPECT_FALSE(view1);

  std::unique_ptr<FakeView> view2;
  auto dialog2 =
      std::make_unique<CallbackDialogController>(&view2, base::DoNothing());
  dialog2_ptr = dialog2->GetWeakPtr();
  EXPECT_FALSE(view2);

  // First dialog added is shown immediately.
  ExpectDialogNeverShown(dialog1_ptr);
  queue->AddDialog(std::move(dialog1));
  ExpectDialogIsShowing(dialog1_ptr);
  EXPECT_EQ(queue->GetNumQueuedDialogsForTesting(), 0u);

  // The view is created when the dialog is shown.
  EXPECT_TRUE(view1);

  // Queuing dialog 2 does not close dialog 1.
  ExpectDialogNeverShown(dialog2_ptr);
  queue->AddDialog(std::move(dialog2));
  ExpectDialogNeverShown(dialog2_ptr);
  ExpectDialogIsShowing(dialog1_ptr);
  EXPECT_EQ(queue->GetNumQueuedDialogsForTesting(), 1u);
  EXPECT_FALSE(view2);

  // Closing dialog 1 shows dialog 2.
  EXPECT_EQ(callback_count1, 0u);
  CloseWithMethod(dialog1_ptr.get());
  EXPECT_EQ(callback_count1, 1u);

  // The active dialog is owned by its view, so it outlives the cancellation.
  ASSERT_TRUE(dialog1_ptr);
  if (GetParam() == CloseMethod::kOnClose) {
    // `OnClose()` doesn't call `ShowNextDialog()` until the view deletes it, so
    // the state is the same as in the close callback.
    // TODO(crbug.com/597339904): Make `OnClose()` work like `OnAccept()`.
    ExpectCloseCallbackState(dialog1_ptr, /*next_dialog=*/dialog2_ptr);
    view1.reset();
    EXPECT_FALSE(dialog1_ptr);
  } else {
    // The active dialog still exists, but should be detached from its view.
    ExpectDialogNoLongerShowing(dialog1_ptr);
  }

  // After the close callback runs (or the view is deleted), dialog 1 is closed
  // and dialog 2 is active.
  ExpectDialogIsShowing(dialog2_ptr);
  EXPECT_EQ(queue->GetNumQueuedDialogsForTesting(), 0u);
  EXPECT_TRUE(view2);

  // Must invalidate `dialog2` before `view2` goes out of scope.
  InvalidateAllDialogs();
}

// `AppModalDialogViewViews::WindowClosing()` calls `OnClose()`
// unconditionally, even if the dialog is already closed. Simulate this by
// closing a dialog, then sending it `OnClose()` again, making sure the
// callback isn't invoked a second time.
TEST_P(AppModalDialogQueueCloseMethodTest, DuplicateOnClose) {
  auto* queue = AppModalDialogQueue::GetInstance();
  ASSERT_TRUE(queue);

  std::unique_ptr<FakeView> view1;
  size_t callback_count1 = 0;
  auto dialog1 = std::make_unique<CallbackDialogController>(
      &view1, base::BindLambdaForTesting(
                  [&](bool, const std::u16string&) { callback_count1++; }));
  base::WeakPtr<AppModalDialogController> dialog1_ptr = dialog1->GetWeakPtr();
  queue->AddDialog(std::move(dialog1));

  // Put two more dialogs in the queue: closing `dialog1` should invoke
  // `ShowNextDialog()` and show `dialog2`, but the second `OnClose()` should
  // NOT invoke `ShowNextDialog()` again. (Currently `OnClose()` doesn't
  // directly invoke `ShowNextDialog()` at all. This check is defensive in case
  // that changes.)
  std::unique_ptr<FakeView> view2;
  auto dialog2 =
      std::make_unique<CallbackDialogController>(&view2, base::DoNothing());
  base::WeakPtr<AppModalDialogController> dialog2_ptr = dialog2->GetWeakPtr();
  queue->AddDialog(std::move(dialog2));

  auto dialog3 = std::make_unique<FailIfShownDialogController>();
  queue->AddDialog(std::move(dialog3));

  EXPECT_EQ(callback_count1, 0u);
  CloseWithMethod(dialog1_ptr.get());
  EXPECT_EQ(callback_count1, 1u);

  ASSERT_TRUE(dialog1_ptr);
  dialog1_ptr->OnClose();
  EXPECT_EQ(callback_count1, 1u);

  // `OnClose()` doesn't call `ShowNextDialog()` until the view deletes it. Do
  // that now and ensure `ShowNextDialog()` was called only once, leaving
  // `dialog2` active, not `dialog3`.
  EXPECT_FALSE(dialog1_ptr->IsValid());
  view1.reset();
  ExpectDialogIsShowing(dialog2_ptr);

  InvalidateAllDialogs();
}

}  // namespace
}  // namespace javascript_dialogs
