// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/input_method/editor_mediator.h"

#include <memory>
#include <optional>

#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ash/input_method/editor_geolocation_mock_provider.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/manta/manta_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/ash/mako/mako_bubble_coordinator.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chromeos/ash/components/editor_menu/public/cpp/editor_mode.h"
#include "chromeos/constants/chromeos_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/text_input_target.h"
#include "ui/base/ime/fake_text_input_client.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

namespace ash::input_method {
namespace {

// Tests how the text input client that editor output may be inserted into is
// tied to the editor UI. These need the real editor WebUI, so they cannot be
// unit tests.
class EditorMediatorInsertionTargetBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    Profile* profile = chrome_test_utils::GetProfile(this);
    mediator_ = std::make_unique<EditorMediator>(
        g_browser_process->GetFeatures()->application_locale_storage(), profile,
        manta::MantaServiceFactory::GetForProfile(profile),
        std::make_unique<EditorGeolocationMockProvider>("us"));
    mediator_->OverrideEditorModeForTesting(
        chromeos::editor_menu::EditorMode::kWrite);

    text_input_client_ = std::make_unique<ui::FakeTextInputClient>(
        IMEBridge::Get()->GetInputContextHandler()->GetInputMethod(),
        ui::FakeTextInputClient::Options{.type = ui::TEXT_INPUT_TYPE_TEXT});
    text_input_client_->Focus();
  }

  void TearDownOnMainThread() override {
    text_input_client_.reset();
    mediator_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  EditorMediator& mediator() { return *mediator_; }
  ui::TextInputClient* text_input_client() { return text_input_client_.get(); }

  // Simulates the user starting an editor request from the text input client.
  // Returns the widget of the UI opened for the request.
  views::Widget* StartEditorRequest() {
    views::Widget* widget = nullptr;
    views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
    observer.set_initialized_callback(base::BindLambdaForTesting(
        [&](views::Widget* initialized) { widget = initialized; }));
    mediator_->CacheContext();
    mediator_->HandleTrigger(/*preset_query_id=*/std::nullopt,
                             /*freeform_text=*/std::nullopt);
    EXPECT_TRUE(mediator_->mako_bubble_coordinator_for_testing().IsShowingUI());
    EXPECT_TRUE(widget);
    return widget;
  }

 private:
  base::test::ScopedFeatureList feature_list_{chromeos::features::kOrcaDogfood};
  std::unique_ptr<EditorMediator> mediator_;
  std::unique_ptr<ui::FakeTextInputClient> text_input_client_;
};

IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       TargetIsKeptWhileEditorUIIsShown) {
  StartEditorRequest();

  EXPECT_EQ(mediator().TakeInsertionTarget().get(), text_input_client());
}

IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       TargetIsClearedWhenEditorUIIsClosedWithoutInsertion) {
  views::Widget* widget = StartEditorRequest();
  ASSERT_TRUE(widget);
  views::test::WidgetDestroyedWaiter widget_destroyed(widget);

  // The user aborts the session without inserting any result.
  mediator().CloseUI();
  widget_destroyed.Wait();

  EXPECT_FALSE(mediator().insertion_target_for_testing());
}

IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       ReplacedEditorUIClosingDoesNotClearNewTarget) {
  views::Widget* previous_widget = StartEditorRequest();
  ASSERT_TRUE(previous_widget);
  views::test::WidgetDestroyedWaiter previous_widget_destroyed(previous_widget);

  // The user starts another request while the editor UI is shown, so the
  // editor UI is replaced by a new one. The previous UI closing must not clear
  // the target of the new request.
  StartEditorRequest();
  previous_widget_destroyed.Wait();

  EXPECT_EQ(mediator().TakeInsertionTarget().get(), text_input_client());
}

IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       ClosingEditorUIOfPreviousRequestKeepsNewTarget) {
  views::Widget* widget = StartEditorRequest();
  ASSERT_TRUE(widget);
  views::test::WidgetDestroyedWaiter widget_destroyed(widget);

  // The user starts a new request, e.g. opens QuickInsert, and then the editor
  // UI of the previous request is closed.
  mediator().CacheContext();
  mediator().CloseUI();
  widget_destroyed.Wait();

  EXPECT_EQ(mediator().insertion_target_for_testing().get(),
            text_input_client());
}

IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       ClosingConsentUIForgetsTarget) {
  mediator().OverrideEditorModeForTesting(
      chromeos::editor_menu::EditorMode::kConsentNeeded);
  views::Widget* widget = StartEditorRequest();
  ASSERT_TRUE(widget);
  views::test::WidgetDestroyedWaiter widget_destroyed(widget);

  // The user closes the consent UI without approving.
  mediator().CloseUI();
  widget_destroyed.Wait();

  EXPECT_FALSE(mediator().insertion_target_for_testing());
}

// The editor service may ask to open the editor UI (after the consent is
// approved in the consent UI). Unless the user started the request, no text is
// accepted.
IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       EditorUIOpenedByServiceAloneDoesNotAcceptInsertion) {
  mediator().CacheContext();

  mediator().ContinueEditingAfterConsent();
  ASSERT_TRUE(mediator().mako_bubble_coordinator_for_testing().IsShowingUI());

  EXPECT_FALSE(mediator().TakeInsertionTarget());
}

IN_PROC_BROWSER_TEST_F(EditorMediatorInsertionTargetBrowserTest,
                       EditorUIOpenedAfterConsentAcceptsInsertion) {
  mediator().OverrideEditorModeForTesting(
      chromeos::editor_menu::EditorMode::kConsentNeeded);
  StartEditorRequest();
  EXPECT_FALSE(mediator().TakeInsertionTarget());

  // The user approves the consent in the consent UI.
  mediator().OverrideEditorModeForTesting(
      chromeos::editor_menu::EditorMode::kWrite);
  mediator().ContinueEditingAfterConsent();
  ASSERT_TRUE(mediator().mako_bubble_coordinator_for_testing().IsShowingUI());

  EXPECT_EQ(mediator().TakeInsertionTarget().get(), text_input_client());
}

}  // namespace
}  // namespace ash::input_method
