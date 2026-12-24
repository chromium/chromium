// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/location.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_spare_test_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_factory.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_aim_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/variations/service/variations_service.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/events/keycodes/keyboard_codes.h"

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

// Tests that browser windows of a profile share the AI Mode WebUI popup with
// `omnibox::kOmniboxWebUIPopupShareAcrossWindows`.
class OmniboxAimPopupShareAcrossWindowsBrowserTest
    : public InProcessBrowserTest {
 public:
  OmniboxAimPopupShareAcrossWindowsBrowserTest() {
    feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxPopup,
         omnibox::internal::kWebUIOmniboxAimPopup,
         omnibox::kOmniboxWebUIPopupShareAcrossWindows},
        {features::kWebUILocationBar});
  }

  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  AimEligibilityServiceFactory::GetInstance()
                      ->SetTestingFactory(
                          context,
                          base::BindRepeating(&BuildMockAimEligibilityService));
                }));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    g_browser_process->variations_service()->OverrideStoredPermanentCountry(
        "us");
  }

 protected:
  static LocationBar* GetLocationBar(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)->GetLocationBar();
  }

  static OmniboxPopupAimPresenter* GetAimPresenter(
      BrowserWindowInterface* browser) {
    return GetLocationBar(browser)
        ->GetPresenterDelegate()
        ->GetOmniboxPopupAimPresenter();
  }

  static content::WebContents* GetContents(
      OmniboxPopupPresenterBase* presenter) {
    OmniboxPopupWebUIBaseContent* content = presenter->GetWebUIContent();
    return content ? content->GetWrappedWebContents() : nullptr;
  }

  static void SetPopupState(BrowserWindowInterface* browser,
                            OmniboxPopupState state) {
    GetLocationBar(browser)
        ->GetOmniboxController()
        ->popup_state_manager()
        ->SetPopupState(state);
  }

  static OmniboxPopupUI* GetPopupUI(content::WebContents* contents) {
    return contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  }

  // Shows the AI Mode popup of `browser` and waits until its page has bound
  // its handlers. Returns the popup's WebContents.
  static content::WebContents* ShowLoadedAimPopup(
      BrowserWindowInterface* browser) {
    SetPopupState(browser, OmniboxPopupState::kAim);
    OmniboxPopupAimPresenter* presenter = GetAimPresenter(browser);
    CHECK(presenter);
    presenter->Show();
    content::WebContents* contents = GetContents(presenter);
    CHECK(contents);
    CHECK(content::WaitForLoadStop(contents));
    OmniboxPopupUI* popup_ui = GetPopupUI(contents);
    CHECK(base::test::RunUntil([&]() {
      return popup_ui->popup_aim_handler() && popup_ui->composebox_handler();
    }));
    return contents;
  }

  // Hides the AI Mode popup of `browser`. The popup is busy until the page
  // replies to `ClearPopup()`.
  static void HideAimPopup(BrowserWindowInterface* browser) {
    SetPopupState(browser, OmniboxPopupState::kNone);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

// Showing the AI Mode popup in a second window moves the idle AI Mode popup of
// the first window there.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       ShowTakesIdleAimPopup) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* contents = ShowLoadedAimPopup(browser());
  HideAimPopup(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetAimPresenter(browser())->CanReleaseWebUIContents(); }));

  SetPopupState(other_browser, OmniboxPopupState::kAim);
  GetAimPresenter(other_browser)->Show();

  EXPECT_EQ(GetContents(GetAimPresenter(other_browser)), contents);
  EXPECT_FALSE(GetAimPresenter(browser())->GetWebUIContent());
}

// The page of an AI Mode popup that moved to another window replaces its app
// element with one that uses the handlers for the new window.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       MovedPageRebuildsItsApp) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* contents = ShowLoadedAimPopup(browser());
  ASSERT_TRUE(content::ExecJs(
      contents, "document.querySelector('omnibox-aim-app').marked = true;"));
  HideAimPopup(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetAimPresenter(browser())->CanReleaseWebUIContents(); }));

  SetPopupState(other_browser, OmniboxPopupState::kAim);
  GetAimPresenter(other_browser)->Show();

  ASSERT_EQ(GetContents(GetAimPresenter(other_browser)), contents);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(contents, R"(
      (() => {
        const app = document.querySelector('omnibox-aim-app');
        return !!app && !app.marked;
      })();
    )")
        .ExtractBool();
  }));
  OmniboxPopupUI* popup_ui = GetPopupUI(contents);
  EXPECT_TRUE(popup_ui->popup_aim_handler());
  EXPECT_TRUE(popup_ui->composebox_handler());
  // The rebuilt element's composebox uses the new composebox and searchbox
  // endpoints.
  EXPECT_TRUE(content::EvalJs(contents, R"(
    (async () => {
      const app = document.querySelector('omnibox-aim-app');
      await app.updateComplete;
      const {canShow} =
          await app.$.composebox.getPageHandler().canShowNextboxAnimation();
      return typeof canShow === 'boolean';
    })();
  )")
                  .ExtractBool());
  ASSERT_TRUE(content::ExecJs(contents, R"(
    const composebox = document.querySelector('omnibox-aim-app').$.composebox;
    composebox.input = 'hello';
    composebox.queryAutocomplete(/*clearMatches=*/true);
  )"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(contents, R"(
      (() => {
        const composebox =
            document.querySelector('omnibox-aim-app').$.composebox;
        return composebox.result ? composebox.result.input : '';
      })();
    )")
               .ExtractString() == "hello";
  }));
  // The new app element replies to the `ClearPopup()` that hiding sends
  // through the handler of its window.
  HideAimPopup(other_browser);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetAimPresenter(other_browser)->CanReleaseWebUIContents();
  }));
}

// The classic popup's context menu needs the AI Mode page, and takes an idle
// one from another window.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       ContextMenuTakesIdleAimPopup) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* contents = ShowLoadedAimPopup(browser());
  HideAimPopup(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetAimPresenter(browser())->CanReleaseWebUIContents(); }));

  GetAimPresenter(other_browser)
      ->GetOrCreateWebUIContent(
          OmniboxPopupPresenterBase::CreationReason::kContextMenu);

  EXPECT_EQ(GetContents(GetAimPresenter(other_browser)), contents);
}

// A classic popup and an AI Mode popup never take each other's page.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       KindsDoNotMix) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* aim_contents = ShowLoadedAimPopup(browser());
  HideAimPopup(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetAimPresenter(browser())->CanReleaseWebUIContents(); }));

  OmniboxPopupPresenterBase* other_classic_presenter =
      BrowserView::GetBrowserViewForBrowser(other_browser)
          ->toolbar()
          ->location_bar_view()
          ->GetOmniboxPopupPresenterForTesting();
  other_classic_presenter->GetOrCreateWebUIContent(
      OmniboxPopupPresenterBase::CreationReason::kShow);

  content::WebContents* classic_contents = GetContents(other_classic_presenter);
  ASSERT_TRUE(classic_contents);
  EXPECT_NE(classic_contents, aim_contents);
  EXPECT_EQ(GetContents(GetAimPresenter(browser())), aim_contents);
}

// An AI Mode popup waiting for the page's `ClearPopup()` reply stays in its
// window, since the reply applies the draft to that window's omnibox.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       DoesNotTakeAimPopupWhileClearIsPending) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* contents = ShowLoadedAimPopup(browser());

  // The reply cannot arrive within this task.
  HideAimPopup(browser());
  EXPECT_FALSE(GetAimPresenter(browser())->CanReleaseWebUIContents());
  GetAimPresenter(other_browser)
      ->GetOrCreateWebUIContent(
          OmniboxPopupPresenterBase::CreationReason::kShow);

  EXPECT_EQ(GetContents(GetAimPresenter(browser())), contents);
  content::WebContents* other_contents =
      GetContents(GetAimPresenter(other_browser));
  ASSERT_TRUE(other_contents);
  EXPECT_NE(other_contents, contents);
}

// An AI Mode popup that keeps its context for its window's next show stays in
// that window.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       DoesNotTakeAimPopupThatPreservesContext) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* contents = ShowLoadedAimPopup(browser());
  HideAimPopup(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetAimPresenter(browser())->CanReleaseWebUIContents(); }));

  GetPopupUI(contents)->popup_aim_handler()->SetPreserveContextOnClose(true);
  EXPECT_FALSE(GetAimPresenter(browser())->CanReleaseWebUIContents());

  GetAimPresenter(other_browser)
      ->GetOrCreateWebUIContent(
          OmniboxPopupPresenterBase::CreationReason::kShow);

  EXPECT_EQ(GetContents(GetAimPresenter(browser())), contents);
  EXPECT_NE(GetContents(GetAimPresenter(other_browser)), contents);
}

// A page that crashed before replying to `ClearPopup()` does not keep the
// popup busy: the next show starts a new session.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       DoesNotStayBusyAfterCrashWithClearPending) {
  content::WebContents* contents = ShowLoadedAimPopup(browser());
  HideAimPopup(browser());
  content::CrashTab(contents);

  // Showing again reloads the page. Hiding before the new page binds its
  // handler sends no `ClearPopup()`.
  SetPopupState(browser(), OmniboxPopupState::kAim);
  OmniboxPopupAimPresenter* presenter = GetAimPresenter(browser());
  presenter->Show();
  content::WebContents* new_contents = GetContents(presenter);
  ASSERT_TRUE(new_contents);
  HideAimPopup(browser());
  ASSERT_TRUE(content::WaitForLoadStop(new_contents));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return presenter->CanReleaseWebUIContents(); }));
}

// Memory pressure drops the idle AI Mode popup, even in the window that was
// activated last.
IN_PROC_BROWSER_TEST_F(OmniboxAimPopupShareAcrossWindowsBrowserTest,
                       DropIdlePopupsDropsAimPopup) {
  ShowLoadedAimPopup(browser());
  HideAimPopup(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetAimPresenter(browser())->CanReleaseWebUIContents(); }));
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->OnNativeWidgetActivationChanged(/*active=*/true);

  OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile())
      ->DropIdleWebUIContents();

  EXPECT_FALSE(GetAimPresenter(browser())->GetWebUIContent());
}

// With `kOmniboxAimPopupDeferCreation` set to on-demand and `spare_popup`
// enabled, registering the AI Mode presenter on startup does not preload a
// detached spare.
class OmniboxAimPopupSparePopupDeferralBrowserTest
    : public SparePopupTestBase<OmniboxAimPopupShareAcrossWindowsBrowserTest> {
 public:
  OmniboxAimPopupSparePopupDeferralBrowserTest() {
    InitSpareFeatures(
        {}, {{omnibox::kOmniboxAimPopupDeferCreation,
              {{omnibox::kOmniboxAimPopupCreateOnFirstPresentation.name,
                "false"}}}});
  }
};

IN_PROC_BROWSER_TEST_F(OmniboxAimPopupSparePopupDeferralBrowserTest,
                       OnDemandAimDoesNotPreloadSpareOnStartup) {
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(GetAimPresenter(browser()));
  ASSERT_TRUE(GetAimPresenter(other_browser));
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  OmniboxPopupWebUIPool* pool =
      OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile());
  EXPECT_FALSE(GetContents(GetAimPresenter(browser())));
  EXPECT_FALSE(GetContents(GetAimPresenter(other_browser)));
  EXPECT_FALSE(pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kAim));
}

// A detached AI Mode spare popup matches
// `OmniboxAimPopupWebUIContent::EscClosesUI()`: Escape is passed through to
// WebUI under full WebUI omnibox so draft text is preserved, and closes the UI
// directly otherwise.
class OmniboxAimPopupSparePopupEscClosesUIBrowserTest
    : public SparePopupTestBase<OmniboxAimPopupShareAcrossWindowsBrowserTest>,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxAimPopupSparePopupEscClosesUIBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {omnibox::kOmniboxKeepOpenOnFileSelection, {}}};
    std::vector<base::test::FeatureRef> disabled;
    if (IsFullWebUI()) {
      enabled.emplace_back(omnibox::internal::kWebUIOmniboxFullPopup,
                           base::FieldTrialParams());
    } else {
      disabled.push_back(omnibox::internal::kWebUIOmniboxFullPopup);
    }
    InitSpareFeatures({}, std::move(enabled), std::move(disabled));
  }

 protected:
  bool IsFullWebUI() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxAimPopupSparePopupEscClosesUIBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "FullWebUIOn" : "FullWebUIOff";
                         });

IN_PROC_BROWSER_TEST_P(OmniboxAimPopupSparePopupEscClosesUIBrowserTest,
                       DetachedAimSpareMatchesEscClosesUI) {
  // Open a second window before showing so an empty host exists to trigger
  // spare preloading without activating after the spare finishes loading.
  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  ui_test_utils::WaitUntilBrowserBecomeActive(other_browser);
  // Hold the blocker before showing so focus loss from parallel test processes
  // on the shared display cannot close the popup before it finishes loading.
  std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker =
      GetAimPresenter(browser())->CreateDeactivationBlocker();
  ASSERT_TRUE(busy_blocker);
  content::WebContents* first_contents = ShowLoadedAimPopup(browser());
  ASSERT_TRUE(GetAimPresenter(browser())->IsShown());
  ASSERT_EQ(GetAimPresenter(browser())->GetWebUIContent()->EscClosesUI(),
            !IsFullWebUI());

  OmniboxPopupWebUIPool* pool =
      OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile());
  content::WebContents* spare_contents =
      WaitForLoadedSpare(pool, OmniboxPopupState::kAim, first_contents);
  ASSERT_TRUE(spare_contents);

  SetPopupState(other_browser, OmniboxPopupState::kAim);
  GetAimPresenter(other_browser)->Show();
  ASSERT_EQ(GetContents(GetAimPresenter(other_browser)), spare_contents);
  ASSERT_TRUE(GetAimPresenter(other_browser)->IsShown());

  input::NativeWebKeyboardEvent esc_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  esc_event.windows_key_code = ui::VKEY_ESCAPE;
  const content::KeyboardEventProcessingResult result =
      GetAimPresenter(other_browser)
          ->GetWebUIContent()
          ->contents_wrapper()
          ->PreHandleKeyboardEvent(spare_contents, esc_event);
  if (IsFullWebUI()) {
    EXPECT_EQ(result, content::KeyboardEventProcessingResult::NOT_HANDLED);
    EXPECT_TRUE(GetAimPresenter(other_browser)->IsShown());
  } else {
    EXPECT_EQ(result, content::KeyboardEventProcessingResult::HANDLED);
    EXPECT_FALSE(GetAimPresenter(other_browser)->IsShown());
  }

  HideAimPopup(other_browser);
  busy_blocker.reset();
  HideAimPopup(browser());
}
