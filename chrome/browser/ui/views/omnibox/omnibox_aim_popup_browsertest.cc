// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/permission_bubble/permission_prompt.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/views/omnibox/omnibox_aim_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_closer.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/pref_names.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/prefs/pref_service.h"
#include "components/variations/service/variations_service.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/actions/actions.h"
#include "ui/base/page_transition_types.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/test/test_utils.h"
#include "ui/gfx/geometry/point.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace {

std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
    content::BrowserContext* context) {
  auto service = std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
      *Profile::FromBrowserContext(context)->GetPrefs(),
      /*template_url_service=*/nullptr,
      /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr,
      AimEligibilityService::Configuration{});
  ON_CALL(*service, IsAimEligible()).WillByDefault(testing::Return(true));
  ON_CALL(*service, GetLocaleImpl())
      .WillByDefault(testing::Return(base::i18n::GetKnownLanguageTag("en-US")));
  return service;
}

}  // namespace

class OmniboxAimPopupBrowserTest : public InProcessBrowserTest {
 public:
  OmniboxAimPopupBrowserTest() {
    feature_list_.InitWithFeatures({omnibox::internal::kWebUIOmniboxAimPopup,
                                    omnibox::internal::kWebUIOmniboxPopup},
                                   {features::kWebUILocationBar});
  }

  void TriggerMenuClosed(OmniboxPopupWebUIBaseContent* content) {
    content->OnMenuClosed();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    g_browser_process->variations_service()->OverrideStoredPermanentCountry(
        "us");
  }


  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &OmniboxAimPopupBrowserTest::OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildMockAimEligibilityService));
  }

 protected:
  LocationBarView* location_bar() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->toolbar()
        ->location_bar_view();
  }

  OmniboxAimPopupWebUIContent* ShowPopupAndGetWebUIContent() {
    location_bar()
        ->GetOmniboxController()
        ->popup_state_manager()
        ->SetPopupState(OmniboxPopupState::kAim);
    auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
    EXPECT_TRUE(presenter);
    if (!presenter) {
      return nullptr;
    }
    presenter->Show();
    // Parallel `browser_tests` processes can take OS activation, which would
    // close the popup. Stop observing the widget so only the test's synthetic
    // activation changes reach the presenter.
    presenter->ResetWidgetObservationForTesting();
    auto* content =
        static_cast<OmniboxAimPopupWebUIContent*>(presenter->GetWebUIContent());
    EXPECT_TRUE(content);
    return content;
  }

  void DeactivatePresenterAndVerifyState(
      OmniboxPopupAimPresenter* presenter,
      OmniboxPopupState expected_state = OmniboxPopupState::kNone) {
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              expected_state);
  }

  void VerifyFocusRestoredToWebUIInput(OmniboxPopupAimPresenter* presenter,
                                       OmniboxAimPopupWebUIContent* content) {
    // Wait until focus is redirected from the location bar to the popup's
    // WebUI content view in Views.
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return presenter->GetWebUIContent()->HasFocus(); }));

    // Wait until the Mojo IPC reaches the WebUI DOM and focuses the input
    // element inside the shadow root.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(
                 content->GetWebContents(),
                 "(function() {"
                 "  const app = document.querySelector('omnibox-aim-app');"
                 "  const box = app && app.shadowRoot && "
                 "              "
                 "app.shadowRoot.querySelector('cr-omnibox-composebox');"
                 "  return !!box && box.isFocusInInput();"
                 "})()")
          .ExtractBool();
    }));
  }

 protected:
  // A test that leaves a permission request pending sets this instead of
  // using a local factory. The manager shows the prompt again whenever its
  // WebContents turns visible, which on Mac can happen while the browser
  // closes after the test body. A local factory is gone by then and its
  // replacement hits NOTREACHED. This member outlives the browser, and the
  // factory stops serving the manager once the manager is destroyed.
  std::unique_ptr<permissions::MockPermissionPromptFactory> prompt_factory_;

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest, ClearEventuallyDetaches) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);

  // Wait for the WebContents to be ready so the handler can be created.
  content::WaitForLoadStop(content->GetWebContents());

  base::test::TestFuture<void> future;
  auto subscription =
      content->AddWebContentsDetachedCallback(base::BindLambdaForTesting(
          [&](views::WebView* view) { future.SetValue(); }));

  // Trigger `OmniboxPopupAimPresenter::Hide()` by setting state to `kNone`.
  // This ensures `in_popup_state_transition_` is handled correctly by
  // `LocationBarView` and the state matches widget visibility.
  location_bar()->GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kNone);

  // This should eventually call `OmniboxPopupWebUIBaseContent::Detach`,
  // either immediately if there's no handler, or after the Mojo callback if
  // there is.
  EXPECT_TRUE(future.Wait());
}

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       DraftTextPreservedOnTabSwitch) {
  // Ensure we are in AIM state so presenter is created.
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);

  // Get original tab. Ensure we capture the weak pointer before adding a
  // new tab.
  content::WebContents* original_tab = location_bar()->GetWebContents();
  base::WeakPtr<content::WebContents> original_tab_ptr =
      original_tab->GetWeakPtr();

  // Ensure original tab has an OmniboxState (normally created on blur).
  static_cast<OmniboxViewViews*>(location_bar()->GetOmniboxView())
      ->SaveStateToTab(original_tab);
  ASSERT_NE(nullptr, original_tab->GetUserData(OmniboxTabHelper::kOmniboxStateKey));

  // 2. Simulate opening a new tab (Ctrl+T scenario).
  // We don't actually need to press Ctrl+T, just adding a new tab to the
  // browser is enough to shift focus.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  ASSERT_NE(original_tab, location_bar()->GetWebContents());

  // 3. Simulate the Mojo callback returning with draft text.
  // We manually call the private `OnClearCallback`.
  const std::string draft_text = "typed in composebox";
  content->OnClearCallback(original_tab_ptr, draft_text,
                           /*query_submitted=*/false);

  // 4. Verify the text was injected into the ORIGINAL tab's state.
  auto* state = static_cast<OmniboxState*>(
      original_tab->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state);
  EXPECT_EQ(base::UTF8ToUTF16(draft_text), state->model_state->user_text);
  EXPECT_TRUE(state->model_state->user_input_in_progress);

  // 5. Verify the NEW tab's Omnibox DOES NOT contain the draft text.
  EXPECT_NE(base::UTF8ToUTF16(draft_text),
            location_bar()->GetOmniboxView()->GetText());
}

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       SynthesizesMouseLeaveEventOnMenuClosed) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);

  auto* rwh = content->GetWebContents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // 2. Set up the mouse event monitor to spy on the RenderWidgetHost.
  content::RenderWidgetHostMouseEventMonitor monitor(rwh);

  // 3. Trigger menu close.
  TriggerMenuClosed(content);

  // 4. Verify the kMouseLeave event was successfully forwarded to the host.
  EXPECT_TRUE(monitor.EventWasReceived());
  EXPECT_EQ(monitor.event().GetType(), blink::WebInputEvent::Type::kMouseLeave);
}

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       PermissionPromptRemovalPreventsPopupClose) {
  ASSERT_TRUE(ShowPopupAndGetWebUIContent());
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);

  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);

  // Wait for the popup state transition delayed task in
  // `location_bar_view` (100ms) to finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));

  // Simulate `OnPromptRemoved` notification (as if permission prompt was
  // dismissed).
  static_cast<permissions::PermissionRequestManager::Observer*>(presenter)
      ->OnPromptRemoved();

  // Simulate loss of widget activation while in permission prompt transition.
  static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
      nullptr, /*active=*/false);

  // Verify popup state is still kAim (omnibox did not close due to activation
  // change) due to the protective flag preventing omnibox from closing until it
  // receives focus as the permission prompt asked.
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);

  // Simulate widget activation returning to the omnibox popup (`active` is
  // true). The protective flag preventing omnibox from closing is now removed.
  static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
      nullptr, /*active=*/true);

  // Now simulate subsequent widget activation loss after focus transition
  // complete (omnibox is back in focus, but user clicks outside of omnibox).
  static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
      nullptr, /*active=*/false);

  // Verify popup state is now kNone (omnibox closed) due to no more protective
  // flag.
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kNone);
}

// Verify that active permission prompt taking focus prevents omnibox
// popup close.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       ActivePermissionPromptPreventsPopupClose) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);

  // Wait for the WebContents to finish loading and popup state transition to
  // finish.
  content::WaitForLoadStop(content->GetWebContents());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));

  auto* permission_manager =
      permissions::PermissionRequestManager::FromWebContents(
          content->GetWebContents());
  ASSERT_TRUE(permission_manager);

  prompt_factory_ = std::make_unique<permissions::MockPermissionPromptFactory>(
      permission_manager);

  // Add a mock permission request for a standard origin to set
  // IsRequestInProgress() to true without auto-approving. This avoids needing
  // a page navigation while allowing for a website to request a permission.
  // Cannot be about:blank due to DCheck.
  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kMicStream,
      permissions::PermissionRequestGestureType::GESTURE);
  permission_manager->AddRequest(
      content->GetWebContents()->GetPrimaryMainFrame(), std::move(request));
  prompt_factory_->WaitForPermissionBubble();

  EXPECT_TRUE(permission_manager->IsRequestInProgress());

  // Simulate widget activation loss while permission request is in progress.
  static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
      nullptr, /*active=*/false);

  // Verify popup state is STILL kAim (omnibox did not close).
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);
}

// Verify that permission prompt added notification prevents omnibox popup
// close.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       PermissionPromptAddedPreventsPopupClose) {
  location_bar()->GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kAim);

  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  presenter->Show();

  // Simulate `OnPromptAdded` notification (as if permission prompt is shown).
  static_cast<permissions::PermissionRequestManager::Observer*>(presenter)
      ->OnPromptAdded();

  // Simulate loss of widget activation while permission prompt is showing.
  static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
      nullptr, /*active=*/false);

  // Verify popup state is still kAim (omnibox did not close due to activation
  // loss).
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);
}

class OmniboxAimPopupKeepOpenBrowserTest
    : public OmniboxAimPopupBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  OmniboxAimPopupKeepOpenBrowserTest() {
    feature_list_.InitWithFeatureState(omnibox::kOmniboxKeepOpenOnFileSelection,
                                       IsKeepOpenEnabled());
  }

  bool IsKeepOpenEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxAimPopupKeepOpenBrowserTest,
                         ::testing::Bool());

// Verify that active deactivation blockers prevent the omnibox popup from
// closing, and that destroying the blockers allows it to close.
IN_PROC_BROWSER_TEST_P(OmniboxAimPopupKeepOpenBrowserTest,
                       DeactivationBlockersPreventPopupClose) {
  ASSERT_TRUE(ShowPopupAndGetWebUIContent());
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);

  // Wait for popup state transition delayed task to finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));

  // Create a deactivation blocker.
  auto blocker = presenter->CreateDeactivationBlocker();
  if (IsKeepOpenEnabled()) {
    ASSERT_TRUE(blocker);
    EXPECT_TRUE(presenter->has_active_blockers());

    // Simulate deactivation (loss of widget activation).
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup did not close (remains kAim).
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kAim);

    // Destroy the blocker.
    blocker.reset();
    EXPECT_FALSE(presenter->has_active_blockers());

    // Simulate deactivation again (loss of widget activation).
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup has now closed (transitions to kNone).
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kNone);
  } else {
    EXPECT_FALSE(blocker);
    EXPECT_FALSE(presenter->has_active_blockers());

    // Simulate deactivation (loss of widget activation).
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup closes immediately when feature is disabled.
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kNone);
  }
}

// Verifies that opening a file chooser creates a deactivation blocker that
// prevents the AIM popup from closing on activation loss, and that cancelling
// the file selection notifies listeners and releases the blocker.
IN_PROC_BROWSER_TEST_P(OmniboxAimPopupKeepOpenBrowserTest,
                       FileChooserCancellationReleasesDeactivationBlocker) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  ASSERT_TRUE(content::WaitForLoadStop(content->GetWebContents()));
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  // Wait for popup state transition delayed task to finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));
  // Register FakeSelectFileDialog factory so OmniboxPopupFileSelector uses it.
  ui::FakeSelectFileDialog::ScopedFactory factory;
  bool dialog_opened = false;
  factory.SetOpenCallback(
      base::BindLambdaForTesting([&]() { dialog_opened = true; }));

  OmniboxPopupFileSelector* file_selector =
      location_bar()->GetOmniboxPopupFileSelector();
  ASSERT_TRUE(file_selector);
  bool dialog_closed = false;
  file_selector->set_file_chooser_closed_callback(
      base::BindLambdaForTesting([&]() { dialog_closed = true; }));
  base::ScopedClosureRunner reset_closed_callback(base::BindOnce(
      &OmniboxPopupFileSelector::set_file_chooser_closed_callback,
      file_selector->GetWeakPtr(), base::NullCallback()));

  file_selector->OpenFileUploadDialog(
      content->GetWebContents(), /*is_image=*/false,
      location_bar()->GetOmniboxController()->edit_model(),
      /*image_encoding_options=*/std::nullopt, /*was_ai_mode_open=*/true);
  ASSERT_TRUE(base::test::RunUntil([&]() { return dialog_opened; }));

  if (IsKeepOpenEnabled()) {
    // Verify a deactivation blocker was created by `OpenFileUploadDialog`.
    EXPECT_TRUE(presenter->has_active_blockers());

    // Simulate loss of widget activation while file dialog is open.
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup did not close (remains kAim).
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kAim);

    // Simulate cancelling the file chooser dialog.
    ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
    ASSERT_TRUE(dialog);
    dialog->CallFileSelectionCanceled();

    // Verify cancellation was notified and the blocker was released.
    EXPECT_TRUE(dialog_closed);
    EXPECT_FALSE(presenter->has_active_blockers());

    // Simulate loss of widget activation immediately after the file dialog has
    // closed. Because focus restoration is pending, this deactivation is
    // blocked.
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup remains open (blocked by focus restoration).
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kAim);

    // Simulate focus restoring to the Omnibox.
    auto* fm = location_bar()->GetWidget()->GetFocusManager();
    ASSERT_TRUE(fm);
    EXPECT_TRUE(presenter->is_restoring_focus_after_file_selection());
    fm->ClearFocus();
    fm->SetFocusedViewWithReason(
        location_bar()->omnibox_view(),
        views::FocusManager::FocusChangeReason::kFocusRestore);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !presenter->is_restoring_focus_after_file_selection();
    }));

    // Simulate loss of widget activation now that focus restoration is reset.
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup now closes (transitions to `kNone`).
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kNone);
  } else {
    // Verify no deactivation blocker was created.
    EXPECT_FALSE(presenter->has_active_blockers());

    // Simulate loss of widget activation while file dialog is open.
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));

    // Verify the popup closes when feature is disabled.
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kNone);

    // Simulate cancelling the file chooser dialog.
    ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
    ASSERT_TRUE(dialog);
    dialog->CallFileSelectionCanceled();

    // Verify cancellation was still notified.
    EXPECT_TRUE(dialog_closed);
  }
}

// Verifies that selecting a file in the file chooser notifies listeners and
// releases the deactivation blocker.
IN_PROC_BROWSER_TEST_P(OmniboxAimPopupKeepOpenBrowserTest,
                       FileChooserSelectionReleasesDeactivationBlocker) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  ASSERT_TRUE(content::WaitForLoadStop(content->GetWebContents()));
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);

  // Wait for popup state transition delayed task to finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));

  // Register FakeSelectFileDialog factory so OmniboxPopupFileSelector uses it.
  ui::FakeSelectFileDialog::ScopedFactory factory;
  bool dialog_opened = false;
  factory.SetOpenCallback(
      base::BindLambdaForTesting([&]() { dialog_opened = true; }));

  OmniboxPopupFileSelector* file_selector =
      location_bar()->GetOmniboxPopupFileSelector();
  ASSERT_TRUE(file_selector);
  bool dialog_closed = false;
  file_selector->set_file_chooser_closed_callback(
      base::BindLambdaForTesting([&]() { dialog_closed = true; }));
  base::test::TestFuture<void> ai_mode_opened;
  file_selector->set_open_ai_mode_callback(
      ai_mode_opened.GetRepeatingCallback());
  base::ScopedClosureRunner reset_callbacks(base::BindOnce(
      [](base::WeakPtr<OmniboxPopupFileSelector> selector) {
        if (selector) {
          selector->set_file_chooser_closed_callback(base::NullCallback());
          selector->set_open_ai_mode_callback(base::NullCallback());
        }
      },
      file_selector->GetWeakPtr()));

  base::ScopedTempDir temp_dir;
  base::ScopedClosureRunner delete_temp_dir(base::BindOnce(
      [](base::ScopedTempDir* dir) {
        base::ScopedAllowBlockingForTesting allow_blocking;
        if (dir->IsValid()) {
          EXPECT_TRUE(dir->Delete());
        }
      },
      &temp_dir));
  base::FilePath file_path;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
    file_path = temp_dir.GetPath().AppendASCII("test.txt");
    ASSERT_TRUE(base::WriteFile(file_path, "test content"));
  }

  file_selector->OpenFileUploadDialog(
      content->GetWebContents(), /*is_image=*/false,
      location_bar()->GetOmniboxController()->edit_model(),
      /*image_encoding_options=*/std::nullopt, /*was_ai_mode_open=*/true);
  ASSERT_TRUE(base::test::RunUntil([&]() { return dialog_opened; }));

  if (IsKeepOpenEnabled()) {
    // Verify a deactivation blocker is active.
    EXPECT_TRUE(presenter->has_active_blockers());
  } else {
    EXPECT_FALSE(presenter->has_active_blockers());
  }

  // Simulate selecting a file in the dialog. `OpenFileUploadDialog` opens a
  // multi-file dialog with `include_all_files = true` and leaves
  // `file_types.extensions` empty when `kLensSendRawFileMediaTypes` is enabled,
  // so `CallMultiFilesSelected` works regardless of that feature state.
  ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
  ASSERT_TRUE(dialog);
  dialog->CallMultiFilesSelected({file_path});

  // Verify the selection event was notified and the deactivation blocker was
  // released.
  EXPECT_TRUE(dialog_closed);
  EXPECT_FALSE(presenter->has_active_blockers());
  ASSERT_TRUE(ai_mode_opened.Wait());
}

// Verifies that closing a file selection dialog triggers focus restoration
// handling, preventing a subsequent deactivation event from closing the popup,
// and that it is cleaned up when focus is restored to the Omnibox.
IN_PROC_BROWSER_TEST_P(OmniboxAimPopupKeepOpenBrowserTest,
                       FileSelectionFocusRestorationPreventsPopupClose) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);
  // Wait for the popup state transition delayed task to finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));
  auto* fm = location_bar()->GetWidget()->GetFocusManager();
  ASSERT_TRUE(fm);

  // Close the file selection dialog.
  presenter->OnFileSelectionClosed();

  if (IsKeepOpenEnabled()) {
    // Deactivate the widget. Because the restoration flag is active,
    // this deactivation should be blocked.
    DeactivatePresenterAndVerifyState(presenter, OmniboxPopupState::kAim);

    // Clear focus first so SetFocusedViewWithReason triggers a focus change
    // event.
    EXPECT_TRUE(presenter->is_restoring_focus_after_file_selection());
    fm->ClearFocus();
    fm->SetFocusedViewWithReason(
        location_bar()->omnibox_view(),
        views::FocusManager::FocusChangeReason::kFocusRestore);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !presenter->is_restoring_focus_after_file_selection();
    }));

    VerifyFocusRestoredToWebUIInput(presenter, content);

    // Deactivate the widget again. Because the restoration flag has been reset,
    // this deactivation should now close the popup.
    DeactivatePresenterAndVerifyState(presenter, OmniboxPopupState::kNone);
  } else {
    // When feature is disabled, deactivation closes the popup.
    DeactivatePresenterAndVerifyState(presenter, OmniboxPopupState::kNone);
  }
}

// Verifies that a widget activation sequence (active=true followed by
// active=false during window reactivation) after closing file selection does
// not prematurely reset focus restoration state or close the AIM popup when
// kOmniboxKeepOpenOnFileSelection is enabled.
IN_PROC_BROWSER_TEST_P(
    OmniboxAimPopupKeepOpenBrowserTest,
    ActivationChangedAfterFileSelectionClosedPreservesPopup) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);
  // Wait for the popup state transition delayed task to finish.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));

  // Simulate file selection dialog closure.
  presenter->OnFileSelectionClosed();

  if (IsKeepOpenEnabled()) {
    // Simulate window reactivation when file chooser closes.
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/true);
    // Simulate subsequent focus transition/deactivation event.
    static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
        nullptr, /*active=*/false);
    // Wait for any popup state transition to finish before verifying state.
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !location_bar()->in_popup_state_transition(); }));
    // Verify the popup remains open (blocked by focus restoration).
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kAim);

    // Simulate focus restoration to the omnibox textfield after the activation
    // sequence. If the activation toggle prematurely reset the restoration
    // state, this will fail to redirect focus away from the omnibox_view.
    auto* fm = location_bar()->GetWidget()->GetFocusManager();
    ASSERT_TRUE(fm);
    EXPECT_TRUE(presenter->is_restoring_focus_after_file_selection());
    fm->ClearFocus();
    fm->SetFocusedViewWithReason(
        location_bar()->omnibox_view(),
        views::FocusManager::FocusChangeReason::kFocusRestore);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !presenter->is_restoring_focus_after_file_selection();
    }));

    VerifyFocusRestoredToWebUIInput(presenter, content);
  } else {
    // When feature is disabled, deactivation closes the popup.
    DeactivatePresenterAndVerifyState(presenter, OmniboxPopupState::kNone);
  }
}

// Verifies that if focus moves to a view other than the omnibox text field
// while file selection restoration is pending, the restoration state is
// cancelled (`else if (focused_now)` branch) and subsequent deactivations close
// the popup.
IN_PROC_BROWSER_TEST_P(OmniboxAimPopupKeepOpenBrowserTest,
                       FocusMovingElsewhereCancelsRestorationState) {
  ASSERT_TRUE(ShowPopupAndGetWebUIContent());
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !location_bar()->in_popup_state_transition(); }));

  presenter->OnFileSelectionClosed();

  if (IsKeepOpenEnabled()) {
    auto* fm = location_bar()->GetWidget()->GetFocusManager();
    ASSERT_TRUE(fm);

    // Simulate focus moving to a different focusable view (e.g.,
    // location_icon_view()) rather than omnibox_view().
    auto* icon_view = location_bar()->location_icon_view();
    ASSERT_TRUE(icon_view);
    fm->ClearFocus();
    fm->SetFocusedView(icon_view);

    // Verify focus stays on that view and is not redirected to the popup.
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return fm->GetFocusedView() == icon_view; }));

    // Because OnDidChangeFocus hit `else if (focused_now)` and called
    // ResetFocusRestorationState(), deactivating the widget should now close
    // the popup.
    DeactivatePresenterAndVerifyState(presenter, OmniboxPopupState::kNone);
  } else {
    // When feature is disabled, deactivation closes the popup.
    DeactivatePresenterAndVerifyState(presenter, OmniboxPopupState::kNone);
  }
}

namespace {

class TestPermissionPromptDelegate
    : public permissions::PermissionPrompt::Delegate {
 public:
  explicit TestPermissionPromptDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {
    request_list_.push_back(
        std::make_unique<permissions::MockPermissionRequest>(
            permissions::RequestType::kMicStream,
            permissions::PermissionRequestGestureType::GESTURE));
  }

  const std::vector<std::unique_ptr<permissions::PermissionRequest>>& Requests()
      const override {
    return request_list_;
  }
  GURL GetRequestingOrigin() const override {
    return GURL(permissions::MockPermissionRequest::kDefaultOrigin);
  }
  GURL GetEmbeddingOrigin() const override {
    return GURL(permissions::MockPermissionRequest::kDefaultOrigin);
  }
  void Accept(const PromptOptions& prompt_options) override {}
  void AcceptThisTime(const PromptOptions& prompt_options) override {}
  void Deny(const PromptOptions& prompt_options) override {}
  void Dismiss(const PromptOptions& prompt_options) override {}
  void Ignore(const PromptOptions& prompt_options) override {}
  void SwitchToLoudPrompt() override {}
  GeolocationAccuracy GetInitialGeolocationAccuracySelection() const override {
    return GeolocationAccuracy::kPrecise;
  }
  std::optional<permissions::GeolocationPromptType> GetGeolocationPromptType()
      const override {
    return std::nullopt;
  }
  void FinalizeCurrentRequests() override {}
  void OpenHelpCenterLink(const ui::Event&) override {}
  void PreIgnoreQuietPrompt() override {}
  void SetManageClicked() override {}
  void SetLearnMoreClicked() override {}
  void SetHatsShownCallback(base::OnceCallback<void()> callback) override {}
  std::optional<permissions::PermissionUiSelector::QuietUiReason>
  ReasonForUsingQuietUi() const override {
    return std::nullopt;
  }
  bool ShouldCurrentRequestUseQuietUI() const override { return false; }
  void set_should_drop(bool drop) { should_drop_ = drop; }
  bool ShouldDropCurrentRequestIfCannotShowQuietly() const override {
    return should_drop_;
  }
  bool WasCurrentRequestAlreadyDisplayed() override { return false; }
  void SetDismissOnTabClose() override {}
  void SetPromptShown() override {}
  void SetDecisionTime() override {}
  bool RecreateView() override { return false; }
  const permissions::PermissionPrompt* GetCurrentPrompt() const override {
    return nullptr;
  }
  base::WeakPtr<permissions::PermissionPrompt::Delegate> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }
  content::WebContents* GetAssociatedWebContents() override {
    return web_contents_;
  }

 private:
  bool should_drop_ = false;
  raw_ptr<content::WebContents> web_contents_;
  std::vector<std::unique_ptr<permissions::PermissionRequest>> request_list_;
  base::WeakPtrFactory<TestPermissionPromptDelegate> weak_factory_{this};
};

}  // namespace

// Verifies that when the Omnibox popup is open, creating a microphone
// permission prompt via `PermissionPromptFactory` notifies the presenter
// synchronously and prevents the popup from closing on deactivation.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       PermissionPromptCreationPreventsPopupCloseWhenOpen) {
  ASSERT_TRUE(ShowPopupAndGetWebUIContent());
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_TRUE(presenter->IsShown());

  // Initially, before `PermissionPromptFactory` runs, presenter is NOT locked.
  // (Verifies `PermissionRequestManager` did NOT set it).
  EXPECT_FALSE(presenter->IsPermissionPromptPreventingClose());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  TestPermissionPromptDelegate test_delegate(web_contents);

  // Directly call `PermissionPromptFactory::CreatePermissionPrompt`
  // synchronously.
  CreatePermissionPrompt(web_contents, &test_delegate);

  // Presenter MUST be locked synchronously by `PermissionPromptFactory`.
  EXPECT_TRUE(presenter->IsPermissionPromptPreventingClose());

  // Deactivating the widget via `OnWidgetActivationChanged` while permission
  // prompt is active should NOT close the popup.
  static_cast<views::WidgetObserver*>(presenter)->OnWidgetActivationChanged(
      nullptr, /*active=*/false);
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);

  // `OmniboxPopupCloser::CloseWithReason(kBlur)` close event must
  // also be ignored while permission prompt is showing.
  if (auto* popup_closer = location_bar()
                               ->GetOmniboxController()
                               ->client()
                               ->GetOmniboxPopupCloser()) {
    popup_closer->CloseWithReason(omnibox::PopupCloseReason::kBlur);
    EXPECT_EQ(location_bar()
                  ->GetOmniboxController()
                  ->popup_state_manager()
                  ->popup_state(),
              OmniboxPopupState::kAim);
  }
}

// Verifies that when the Omnibox popup is closed, creating a permission prompt
// does NOT set permission prompt showing on the presenter.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       PermissionPromptCreationDoesNotLockPresenterWhenClosed) {
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_FALSE(presenter->IsShown());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  TestPermissionPromptDelegate test_delegate(web_contents);

  // Directly call PermissionPromptFactory::CreatePermissionPrompt synchronously
  // when closed.
  CreatePermissionPrompt(web_contents, &test_delegate);

  // When presenter is not shown, PermissionPromptFactory does NOT lock
  // presenter.
  EXPECT_FALSE(presenter->IsPermissionPromptPreventingClose());
}

// Verifies that if prompt creation returns `nullptr`, the presenter flag is
// reset.
IN_PROC_BROWSER_TEST_F(
    OmniboxAimPopupBrowserTest,
    PermissionPromptCreationResetsLockIfPromptCreationFails) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));

  ASSERT_TRUE(ShowPopupAndGetWebUIContent());
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_TRUE(presenter->IsShown());

  // Allow prompt to drop if it cannot show quietly.
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  TestPermissionPromptDelegate test_delegate(web_contents);
  test_delegate.set_should_drop(true);

  // Set full screen so prompt will fail to render once. Because the prompt
  // is allowed to drop, the prompt will not show at all.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());

  // Directly call `PermissionPromptFactory::CreatePermissionPrompt`
  // synchronously.
  auto prompt = CreatePermissionPrompt(web_contents, &test_delegate);
  EXPECT_EQ(nullptr, prompt);

  // Presenter MUST NOT be locked if prompt creation returned `nullptr`.
  EXPECT_FALSE(presenter->IsPermissionPromptPreventingClose());
}

// Verifies that `OmniboxPopupCloser` does not transition `kFull` popup state to
// `kNone` on `CloseWithReason(kRevertAll)`. RevertAll is an edit model
// operation (called on tab switch and display text updates) and should not
// dismiss the Full WebUI popup.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupBrowserTest,
                       PopupCloserDoesNotTransitionFullPopupStateToNone) {
  auto* state_manager =
      location_bar()->GetOmniboxController()->popup_state_manager();
  ASSERT_TRUE(state_manager);

  state_manager->SetPopupState(OmniboxPopupState::kFull);
  EXPECT_EQ(state_manager->popup_state(), OmniboxPopupState::kFull);

  auto* popup_closer =
      location_bar()->GetOmniboxController()->client()->GetOmniboxPopupCloser();
  ASSERT_TRUE(popup_closer);
  popup_closer->CloseWithReason(omnibox::PopupCloseReason::kRevertAll);

  // RevertAll should NOT transition kFull to kNone.
  EXPECT_EQ(state_manager->popup_state(), OmniboxPopupState::kFull);
}

class OmniboxAimPopupFullWebUIBrowserTest : public OmniboxAimPopupBrowserTest {
 public:
  OmniboxAimPopupFullWebUIBrowserTest() {
    feature_list_.InitWithFeatures({omnibox::internal::kWebUIOmniboxAimPopup,
                                    omnibox::internal::kWebUIOmniboxFullPopup},
                                   {features::kWebUILocationBar});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupFullWebUIBrowserTest,
                       ApplyInputAndCleanupTransfersInputToOmnibox) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);

  content->ApplyInputAndCleanup("test search query", /*query_submitted=*/false);

  EXPECT_EQ(u"test search query", location_bar()->GetOmniboxView()->GetText());
  EXPECT_TRUE(location_bar()
                  ->GetOmniboxController()
                  ->edit_model()
                  ->user_input_in_progress());
}

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupFullWebUIBrowserTest,
                       ApplyInputAndCleanupEmptyInputReverts) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);

  location_bar()->GetOmniboxView()->SetUserText(u"temporary draft");
  content->ApplyInputAndCleanup("", /*query_submitted=*/false);

  EXPECT_FALSE(location_bar()
                   ->GetOmniboxController()
                   ->edit_model()
                   ->user_input_in_progress());
}

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupFullWebUIBrowserTest,
                       CloseUISetsPopupStateToFull) {
  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);

  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);

  content->CloseUI();

  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kFull);
}

// Verifies that when `kWebUIOmniboxFullPopup` is enabled, opening a match
// transitions popup state to `kNone`, while RevertAll does not dismiss it.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupFullWebUIBrowserTest,
                       OpenMatchTransitionsFullPopupStateToNone) {
  auto* state_manager =
      location_bar()->GetOmniboxController()->popup_state_manager();
  ASSERT_TRUE(state_manager);

  state_manager->SetPopupState(OmniboxPopupState::kFull);
  EXPECT_EQ(state_manager->popup_state(), OmniboxPopupState::kFull);

  // RevertAll does not dismiss the Full WebUI popup.
  auto* popup_closer =
      location_bar()->GetOmniboxController()->client()->GetOmniboxPopupCloser();
  ASSERT_TRUE(popup_closer);
  popup_closer->CloseWithReason(omnibox::PopupCloseReason::kRevertAll);
  EXPECT_EQ(state_manager->popup_state(), OmniboxPopupState::kFull);

  // Opening a match transitions popup state to kNone.
  auto* edit_model = location_bar()->GetOmniboxController()->edit_model();
  ASSERT_TRUE(edit_model);
  edit_model->OpenCurrentSelection();

  EXPECT_EQ(state_manager->popup_state(), OmniboxPopupState::kNone);
}

// Tests the AIM popup without `omnibox::kOmniboxAimPopupDeferCreation`, the
// feature's default state. Browser tests apply
// testing/variations/fieldtrial_testing_config.json, whose
// WebUIReloadButtonStudy entry enables the feature, so a test of the default
// path has to disable it explicitly rather than rely on the default.
class OmniboxAimPopupNoDeferCreationBrowserTest
    : public OmniboxAimPopupBrowserTest {
 public:
  OmniboxAimPopupNoDeferCreationBrowserTest() {
    feature_list_.InitAndDisableFeature(omnibox::kOmniboxAimPopupDeferCreation);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  // Follow the deferral feature rather than the on-demand creation that
  // `InProcessBrowserTest` sets up.
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
};

// Without `omnibox::kOmniboxAimPopupDeferCreation`, a new window's AIM popup
// creates its content with the presenter, before the window is shown.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupNoDeferCreationBrowserTest,
                       CreatesContentWithPresenterWithoutDeferCreation) {
  ASSERT_FALSE(
      base::FeatureList::IsEnabled(omnibox::kOmniboxAimPopupDeferCreation));
  BrowserWindowInterface* new_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  OmniboxPopupAimPresenter* presenter =
      BrowserView::GetBrowserViewForBrowser(new_browser)
          ->toolbar()
          ->location_bar_view()
          ->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_TRUE(presenter->GetWebUIContent());
  EXPECT_FALSE(presenter->IsShown());
  CloseBrowserSynchronously(new_browser);
}

namespace {

// Schedules a paint of `widget` and waits until it presents a frame.
[[nodiscard]] bool PaintAndWaitForPresentation(views::Widget* widget) {
  widget->GetRootView()->SchedulePaint();
  return ui::WaitForNextFrameToBePresented(widget->GetCompositor());
}

}  // namespace

// Tests `omnibox::kOmniboxAimPopupDeferCreation`.
class OmniboxAimPopupDeferCreationBrowserTest
    : public OmniboxAimPopupBrowserTest {
 public:
  OmniboxAimPopupDeferCreationBrowserTest() {
    feature_list_.InitAndEnableFeature(omnibox::kOmniboxAimPopupDeferCreation);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  // Follow the deferral feature rather than the on-demand creation that
  // `InProcessBrowserTest` sets up.
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
};

// The AIM popup creates its content without user action once the browser
// window has presented, and keeps it hidden until it is shown.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupDeferCreationBrowserTest,
                       CreatesHiddenContentAfterFirstPresentation) {
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return presenter->GetWebUIContent() != nullptr; }));
  EXPECT_FALSE(presenter->IsShown());

  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  EXPECT_TRUE(presenter->IsShown());
}

// Building and showing a new window does not create its AIM content. The
// content is created only after the window presents its first frame.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupDeferCreationBrowserTest,
                       NewWindowCreatesContentAfterFirstPresentation) {
  BrowserWindowInterface* new_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(new_browser);
  OmniboxPopupAimPresenter* presenter = browser_view->toolbar()
                                            ->location_bar_view()
                                            ->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_FALSE(presenter->GetWebUIContent());

  chrome::AddSelectedTabWithURL(new_browser, GURL(url::kAboutBlankURL),
                                ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  RunScheduledLayouts();
  EXPECT_FALSE(presenter->GetWebUIContent());
  new_browser->GetWindow()->Show();
  // `Show()` made the presenter request its presentation callback, so this one
  // runs after it for the same frame.
  base::test::TestFuture<void> presented;
  browser_view->GetWidget()
      ->GetCompositor()
      ->RequestSuccessfulPresentationTimeForNextFrame(
          base::IgnoreArgs<const viz::FrameTimingDetails&>(
              presented.GetCallback()));
  EXPECT_FALSE(presenter->GetWebUIContent());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return presenter->GetWebUIContent() != nullptr; }));
  EXPECT_TRUE(presented.IsReady());
  EXPECT_FALSE(presenter->IsShown());
  CloseBrowserSynchronously(new_browser);
}

// Uses the WebUI location bar, which `BrowserView::GetLocationBarView()` does
// not return.
class OmniboxAimPopupDeferCreationWebUILocationBarBrowserTest
    : public OmniboxAimPopupDeferCreationBrowserTest {
 public:
  OmniboxAimPopupDeferCreationWebUILocationBarBrowserTest() {
    webui_location_bar_features_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUILocationBar}, {});
  }

 private:
  base::test::ScopedFeatureList webui_location_bar_features_;
};

// The browser window's presentation reaches the AIM popup of the WebUI
// location bar too, so its content is created without user action.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupDeferCreationWebUILocationBarBrowserTest,
                       CreatesHiddenContentAfterFirstPresentation) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_FALSE(browser_view->GetLocationBarView());
  LocationBar* location_bar = browser_view->GetLocationBar();
  ASSERT_TRUE(location_bar);
  OmniboxPopupPresenterDelegate* delegate =
      location_bar->GetPresenterDelegate();
  ASSERT_TRUE(delegate);
  OmniboxPopupAimPresenter* presenter = delegate->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return presenter->GetWebUIContent() != nullptr; }));
  EXPECT_FALSE(presenter->IsShown());
}

// Starts with a profile that is not eligible for AI Mode, so the location bar
// builds the AIM presenter only when eligibility arrives after the window has
// painted.
class OmniboxAimPopupDeferCreationLateEligibilityBrowserTest
    : public OmniboxAimPopupDeferCreationBrowserTest {
 public:
  OmniboxAimPopupDeferCreationLateEligibilityBrowserTest() {
    require_eligibility_feature_.InitAndEnableFeature(
        omnibox::kOmniboxAimPopupRequireEligibility);
  }

  void SetUpInProcessBrowserTestFixture() override {
    late_eligibility_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &OmniboxAimPopupDeferCreationLateEligibilityBrowserTest::
                    OnWillCreateServices,
                base::Unretained(this)));
  }

 protected:
  void MakeEligible() {
    eligible_ = true;
    eligibility_changed_callbacks_.Notify();
  }

 private:
  void OnWillCreateServices(content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(
                     &OmniboxAimPopupDeferCreationLateEligibilityBrowserTest::
                         BuildService,
                     base::Unretained(this)));
  }

  std::unique_ptr<KeyedService> BuildService(content::BrowserContext* context) {
    auto service =
        std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
            *Profile::FromBrowserContext(context)->GetPrefs(),
            /*template_url_service=*/nullptr,
            /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr,
            AimEligibilityService::Configuration{});
    ON_CALL(*service, IsAimEligible()).WillByDefault([this]() {
      return eligible_;
    });
    ON_CALL(*service, GetLocaleImpl())
        .WillByDefault(
            testing::Return(base::i18n::GetKnownLanguageTag("en-US")));
    ON_CALL(*service, RegisterEligibilityChangedCallback(testing::_))
        .WillByDefault([this](base::RepeatingClosure callback) {
          return eligibility_changed_callbacks_.Add(std::move(callback));
        });
    return service;
  }

  bool eligible_ = false;
  base::RepeatingClosureList eligibility_changed_callbacks_;
  base::test::ScopedFeatureList require_eligibility_feature_;
  base::CallbackListSubscription late_eligibility_services_subscription_;
};

// A presenter built after the window has already presented a frame schedules a
// frame instead of waiting for one from an idle compositor, and creates its
// content once it presents. Incidental paints in a browser test can supply that
// frame too, so the regression test is the unit test
// CreatesDeferredContentWhenWindowAlreadyPresented, where nothing else paints;
// this one checks the path end to end.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupDeferCreationLateEligibilityBrowserTest,
                       CreatesContentWhenWindowAlreadyPresented) {
  views::Widget* widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  ASSERT_TRUE(PaintAndWaitForPresentation(widget));
  ASSERT_FALSE(location_bar()->GetOmniboxPopupAimPresenter());

  MakeEligible();
  OmniboxPopupAimPresenter* presenter =
      location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_FALSE(presenter->GetWebUIContent());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return presenter->GetWebUIContent() != nullptr; }));
  EXPECT_FALSE(presenter->IsShown());
}

// Browser tests create the AIM popup's content only when something needs it
// (see `InProcessBrowserTest`). Tests the paths that create it on demand.
class OmniboxAimPopupOnDemandCreationBrowserTest
    : public OmniboxAimPopupBrowserTest {
 public:
  // Enables deferred creation to show that on-demand creation takes precedence.
  OmniboxAimPopupOnDemandCreationBrowserTest() {
    defer_creation_feature_.InitAndEnableFeature(
        omnibox::kOmniboxAimPopupDeferCreation);
  }

 private:
  base::test::ScopedFeatureList defer_creation_feature_;
  // Explicit, so that these tests don't depend on the browser test default.
  base::AutoReset<bool> on_demand_creation_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(true);
};

// Showing the popup creates the content and its widget.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupOnDemandCreationBrowserTest,
                       CreatesContentOnShow) {
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  EXPECT_FALSE(presenter->GetWebUIContent());
  EXPECT_FALSE(presenter->GetWidget());

  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  EXPECT_TRUE(presenter->GetWidget());
  EXPECT_TRUE(presenter->IsShown());
  EXPECT_TRUE(content::WaitForLoadStop(content->GetWrappedWebContents()));
}

// The context menu of the classic popup acts on the AIM popup's WebContents,
// so opening it creates the AIM content.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupOnDemandCreationBrowserTest,
                       ClassicPopupContextMenuCreatesAimContent) {
  // Populate at least one item so the menu is non-empty and opens.
  omnibox::SearchboxConfig& config =
      static_cast<MockAimEligibilityService*>(
          AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()))
          ->config();
  config.add_model_configs()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  config.add_model_configs()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  auto* aim_presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(aim_presenter);
  ASSERT_FALSE(aim_presenter->GetWebUIContent());

  auto* popup_view = location_bar()->GetOmniboxPopupView();
  ASSERT_TRUE(popup_view);
  ASSERT_TRUE(popup_view->popup_host());

  // The context menu is anchored to the classic popup's widget, which exists
  // only while the popup is shown, as it is when a user right-clicks it.
  location_bar()->GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kClassic);
  popup_view->popup_host()->Show();
  OmniboxPopupWebUIBaseContent* classic_content =
      popup_view->popup_host()->GetWebUIContent();
  ASSERT_TRUE(classic_content);
  ASSERT_TRUE(classic_content->GetWidget());
  ASSERT_FALSE(aim_presenter->GetWebUIContent());

  classic_content->ShowCustomContextMenu(gfx::Point(), /*menu_model=*/nullptr);
  EXPECT_TRUE(aim_presenter->GetWebUIContent());
  EXPECT_FALSE(aim_presenter->IsShown());

  auto* menu_controller = views::MenuController::GetActiveInstance();
  ASSERT_TRUE(menu_controller);
  menu_controller->Cancel(views::MenuController::ExitType::kAll);
}

// Picking a tool in the WebUI "+" menu before the AIM popup exists creates the
// AIM content on demand and runs the action once its composebox handler binds.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupOnDemandCreationBrowserTest,
                       WebUIContextMenuActionCreatesAimAndRunsDeferred) {
  omnibox::SearchboxConfig& config =
      static_cast<MockAimEligibilityService*>(
          AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()))
          ->config();
  config.mutable_rule_set();
  auto* tool_config = config.add_tool_configs();
  tool_config->set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  tool_config->mutable_rule()->set_allow_all_input_types(true);

  auto* aim_presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(aim_presenter);
  ASSERT_FALSE(aim_presenter->GetWebUIContent());

  auto* popup_view = location_bar()->GetOmniboxPopupView();
  ASSERT_TRUE(popup_view);
  ASSERT_TRUE(popup_view->popup_host());
  location_bar()->GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kClassic);
  popup_view->popup_host()->Show();
  OmniboxPopupWebUIBaseContent* classic_content =
      popup_view->popup_host()->GetWebUIContent();
  ASSERT_TRUE(classic_content);
  ASSERT_FALSE(aim_presenter->GetWebUIContent());

  OmniboxPopupWebContentsHelper::FromWebContents(
      classic_content->GetWrappedWebContents())
      ->ExecuteContextMenuAction(
          omnibox_popup::mojom::ContextMenuAction::NewTool(
              omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));

  // The action creates the AIM content on demand and defers until the page
  // binds its composebox handler.
  OmniboxPopupWebUIBaseContent* aim_content = aim_presenter->GetWebUIContent();
  ASSERT_TRUE(aim_content);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* popup_ui = aim_content->contents_wrapper()->GetWebUIController();
    auto* handler =
        popup_ui ? popup_ui->GetContextualSearchboxHandler() : nullptr;
    auto* model = handler ? handler->input_state_model() : nullptr;
    return model && model->GetInputState().active_tool ==
                        omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH;
  }));
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);
}

// When the AIM popup is already loaded, `ExecuteContextMenuAction()` unpacks
// model and input-type actions through `BindContentsToWindow()` immediately.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupOnDemandCreationBrowserTest,
                       WebUIContextMenuActionRunsWithLoadedAim) {
  omnibox::SearchboxConfig& config =
      static_cast<MockAimEligibilityService*>(
          AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile()))
          ->config();
  config.mutable_rule_set();
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  auto* regular_model = config.add_model_configs();
  regular_model->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_model->mutable_rule()->set_allow_all_input_types(true);
  regular_model->mutable_rule()->set_allow_all_tools(true);
  auto* pro_model = config.add_model_configs();
  pro_model->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  pro_model->mutable_rule()->set_allow_all_input_types(true);
  pro_model->mutable_rule()->set_allow_all_tools(true);

  auto* aim_presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(aim_presenter);
  OmniboxPopupWebUIBaseContent* aim_content =
      aim_presenter->GetOrCreateWebUIContent(
          OmniboxPopupPresenterBase::CreationReason::kContextMenu);
  ASSERT_TRUE(aim_content);
  ASSERT_TRUE(content::WaitForLoadStop(aim_content->GetWrappedWebContents()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* popup_ui = aim_content->contents_wrapper()->GetWebUIController();
    return popup_ui && popup_ui->GetContextualSearchboxHandler() != nullptr;
  }));

  auto* popup_view = location_bar()->GetOmniboxPopupView();
  ASSERT_TRUE(popup_view);
  ASSERT_TRUE(popup_view->popup_host());
  location_bar()->GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kClassic);
  popup_view->popup_host()->Show();
  OmniboxPopupWebUIBaseContent* classic_content =
      popup_view->popup_host()->GetWebUIContent();
  ASSERT_TRUE(classic_content);
  auto* classic_helper = OmniboxPopupWebContentsHelper::FromWebContents(
      classic_content->GetWrappedWebContents());
  ASSERT_TRUE(classic_helper);

  // Model action sets the active model and opens AI Mode.
  auto* handler = aim_content->contents_wrapper()
                      ->GetWebUIController()
                      ->GetContextualSearchboxHandler();
  ASSERT_TRUE(handler);
  ASSERT_NE(handler->GetValidInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  classic_helper->ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuAction::NewModel(
          omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));
  ASSERT_TRUE(handler->input_state_model());
  EXPECT_EQ(handler->input_state_model()->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(location_bar()
                ->GetOmniboxController()
                ->popup_state_manager()
                ->popup_state(),
            OmniboxPopupState::kAim);

  // Input-type action opens the file picker via `OmniboxPopupFileSelector`.
  ui::FakeSelectFileDialog::ScopedFactory factory;
  bool dialog_opened = false;
  factory.SetOpenCallback(
      base::BindLambdaForTesting([&]() { dialog_opened = true; }));
  classic_helper->ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuAction::NewInputType(
          omnibox::InputType::INPUT_TYPE_LENS_IMAGE));
  EXPECT_TRUE(dialog_opened);
  if (ui::FakeSelectFileDialog* dialog = factory.GetLastDialog()) {
    dialog->CallFileSelectionCanceled();
  }
}

// When the context menu has no items (e.g. empty `SearchboxConfig` with
// content sharing disabled so Drive fallback is omitted),
// `ShowCustomContextMenu()` skips running the empty menu.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupOnDemandCreationBrowserTest,
                       EmptyContextMenuDoesNotShow) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  auto* aim_presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(aim_presenter);
  ASSERT_FALSE(aim_presenter->GetWebUIContent());

  auto* popup_view = location_bar()->GetOmniboxPopupView();
  ASSERT_TRUE(popup_view);
  ASSERT_TRUE(popup_view->popup_host());

  location_bar()->GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kClassic);
  popup_view->popup_host()->Show();
  OmniboxPopupWebUIBaseContent* classic_content =
      popup_view->popup_host()->GetWebUIContent();
  ASSERT_TRUE(classic_content);
  ASSERT_TRUE(classic_content->GetWidget());
  ASSERT_TRUE(content::WaitForLoadStop(classic_content->GetWebContents()));

  auto* classic_popup_ui = classic_content->GetWebContents()
                               ->GetWebUI()
                               ->GetController()
                               ->GetAs<OmniboxPopupUI>();
  ASSERT_TRUE(classic_popup_ui);
  testing::NiceMock<MockOmniboxPopupPage> mock_popup_page;
  mojo::Remote<omnibox_popup::mojom::PageHandler> popup_handler_remote;
  classic_popup_ui->CreatePageHandler(
      mock_popup_page.BindAndGetRemote(),
      popup_handler_remote.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(classic_content->CanReleaseContentsWrapper());
  EXPECT_CALL(mock_popup_page, OnContextMenuClosed()).Times(1);

  classic_content->ShowCustomContextMenu(gfx::Point(), /*menu_model=*/nullptr);
  mock_popup_page.FlushForTesting();
  EXPECT_TRUE(aim_presenter->GetWebUIContent());
  EXPECT_FALSE(aim_presenter->IsShown());
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);
  EXPECT_TRUE(classic_content->CanReleaseContentsWrapper());
}

namespace {

// Returns a script that evaluates `expression` against the AIM page's
// composebox element `box`, or returns `fallback` before the page renders it.
std::string ComposeboxScript(std::string_view expression,
                             std::string_view fallback) {
  return base::StrCat(
      {"(() => {"
       "  const app = document.querySelector('omnibox-aim-app');"
       "  const box = app && app.shadowRoot &&"
       "              app.shadowRoot.querySelector('cr-omnibox-composebox');"
       "  return box ? (",
       expression, ") : ", fallback,
       ";"
       "})()"});
}

}  // namespace

// The show that creates the AIM content runs before the page binds its
// handler. The page still receives the omnibox text of that show.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupOnDemandCreationBrowserTest,
                       FirstShowTransfersOmniboxText) {
  ASSERT_FALSE(
      location_bar()->GetOmniboxPopupAimPresenter()->GetWebUIContent());
  location_bar()->GetOmniboxView()->SetUserText(u"hello world",
                                                /*update_popup=*/false);

  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  content::WebContents* aim_contents = content->GetWrappedWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(aim_contents));

  const std::string script = ComposeboxScript("box.input", "''");
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(aim_contents, script).ExtractString() ==
           "hello world";
  })) << "input: "
      << content::EvalJs(aim_contents, script).ExtractString()
      << ", popup state: "
      << static_cast<int>(location_bar()
                              ->GetOmniboxController()
                              ->popup_state_manager()
                              ->popup_state())
      << ", presenter shown: "
      << location_bar()->GetOmniboxPopupAimPresenter()->IsShown();
}

// Tests `omnibox::kOmniboxAimPopupCreateOnFirstPresentation` set to false:
// the AIM content is created only when something needs it.
class OmniboxAimPopupCreateOnDemandBrowserTest
    : public OmniboxAimPopupBrowserTest {
 public:
  OmniboxAimPopupCreateOnDemandBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxAimPopupDeferCreation,
        {{omnibox::kOmniboxAimPopupCreateOnFirstPresentation.name, "false"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  // Follow the deferral feature rather than the on-demand creation that
  // `InProcessBrowserTest` sets up.
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
};

// Presenting the browser window does not create the AIM content.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupCreateOnDemandBrowserTest,
                       WindowPresentationDoesNotCreateContent) {
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  views::Widget* widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  ASSERT_TRUE(PaintAndWaitForPresentation(widget));
  // A creation task posted by the first presentation would run while waiting
  // for the second one.
  ASSERT_TRUE(PaintAndWaitForPresentation(widget));
  EXPECT_FALSE(presenter->GetWebUIContent());
  EXPECT_FALSE(presenter->GetWidget());
}

// Showing the popup creates the content and its widget.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupCreateOnDemandBrowserTest,
                       CreatesContentOnShow) {
  auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  ASSERT_FALSE(presenter->GetWebUIContent());

  auto* content = ShowPopupAndGetWebUIContent();
  ASSERT_TRUE(content);
  EXPECT_TRUE(presenter->IsShown());
  EXPECT_TRUE(content::WaitForLoadStop(content->GetWrappedWebContents()));
}

// Tests that, with dynamic AIM fulfillment, the AI Mode button opens the
// compose box in AI Mode, i.e. with the default model selected.
class OmniboxAimPopupAiModeButtonBrowserTest
    : public OmniboxAimPopupBrowserTest {
 public:
  OmniboxAimPopupAiModeButtonBrowserTest() {
    feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment,
                                    omnibox::kDynamicAimFulfillmentOmnibox},
                                   {});
  }

  void SetUpOnMainThread() override {
    OmniboxAimPopupBrowserTest::SetUpOnMainThread();
    omnibox::SearchboxConfig& config =
        static_cast<MockAimEligibilityService*>(
            AimEligibilityServiceFactory::GetForProfile(
                browser()->GetProfile()))
            ->config();
    config.add_model_configs()->set_model(
        omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    config.add_model_configs()->set_model(
        omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  }

 protected:
  // Opens the compose box through `OpenAiMode()` and waits until the page has
  // its input state.
  void OpenAiMode(OmniboxEditModel::AimActivation activation) {
    location_bar()->GetOmniboxController()->edit_model()->OpenAiMode(
        activation);
    auto* presenter = location_bar()->GetOmniboxPopupAimPresenter();
    if (!presenter->IsShown()) {
      presenter->Show();
    }
    // Parallel `browser_tests` processes can take OS activation, which would
    // close the popup. Stop observing the widget so only the test's synthetic
    // activation changes reach the presenter.
    presenter->ResetWidgetObservationForTesting();
    content::WebContents* contents =
        presenter->GetWebUIContent()->GetWrappedWebContents();
    ASSERT_TRUE(content::WaitForLoadStop(contents));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(
                 contents,
                 "!!document.querySelector('omnibox-aim-app')"
                 ".shadowRoot.querySelector('cr-omnibox-composebox')"
                 ".inputState")
          .ExtractBool();
    }));
  }

  // The input state of the compose box, as the browser sees it.
  omnibox::InputState GetInputState() {
    return location_bar()
        ->GetOmniboxPopupAimPresenter()
        ->GetWebUIContent()
        ->GetWrappedWebContents()
        ->GetWebUI()
        ->GetController()
        ->GetAs<OmniboxPopupUI>()
        ->GetContextualSearchboxHandler()
        ->input_state_model()
        ->GetInputState();
  }

  bool WaitForDefaultModel() {
    return base::test::RunUntil([&]() {
      return GetInputState().active_model ==
             omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR;
    });
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupAiModeButtonBrowserTest,
                       ClickEntersAiMode) {
  OpenAiMode(OmniboxEditModel::AimActivation::kClickOrGesture);
  EXPECT_TRUE(WaitForDefaultModel());
  EXPECT_TRUE(GetInputState().will_fulfill_in_aim);
}

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupAiModeButtonBrowserTest,
                       KeyboardEntersAiMode) {
  OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);
  EXPECT_TRUE(WaitForDefaultModel());
  EXPECT_TRUE(GetInputState().will_fulfill_in_aim);
}

// Adding context from the "+" menu opens the compose box without AI Mode.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupAiModeButtonBrowserTest,
                       ContextMenuDoesNotEnterAiMode) {
  OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);
  EXPECT_EQ(GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_FALSE(GetInputState().will_fulfill_in_aim);
}
