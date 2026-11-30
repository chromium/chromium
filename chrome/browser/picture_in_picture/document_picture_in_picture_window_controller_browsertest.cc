// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/document_picture_in_picture_window_controller.h"

#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/containers/flat_map.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager_uma_helper.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/picture_in_picture_browser_frame_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_frame_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_host.h"
#include "chrome/browser/ui/views/tabs/tab/tab_accessibility.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/overlay_window.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "content/public/test/media_start_stop_observer.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "media/base/media_switches.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/media_session/public/cpp/features.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "skia/ext/image_operations.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/test/draw_waiter_for_test.h"
#include "ui/display/display.h"
#include "ui/display/display_switches.h"
#include "ui/display/screen.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/client_view.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/views/window/frame_view.h"
#include "ui/views/window/non_client_view.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/wm/window_pin_util.h"
#include "chromeos/ui/base/chromeos_ui_constants.h"
#include "ui/aura/window.h"
#include "ui/base/hit_test.h"
#include "ui/events/test/event_generator.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

using content::EvalJs;
using content::ExecJs;
using ::testing::_;

namespace {

const base::FilePath::CharType kPictureInPictureDocumentPipPage[] =
    FILE_PATH_LITERAL("media/picture-in-picture/document-pip.html");

std::string BackendParamName(const testing::TestParamInfo<bool>& info) {
  return info.param ? "Standalone" : "BrowserBacked";
}

// Observes a views::Widget and waits for it to be active or inactive.
class WidgetActivationWaiter : public views::WidgetObserver {
 public:
  explicit WidgetActivationWaiter(views::Widget* widget) : widget_(widget) {
    CHECK(widget_);
    widget_->AddObserver(this);
  }
  WidgetActivationWaiter(const WidgetActivationWaiter&) = delete;
  WidgetActivationWaiter& operator=(const WidgetActivationWaiter&) = delete;
  ~WidgetActivationWaiter() override {
    if (widget_) {
      widget_->RemoveObserver(this);
      widget_ = nullptr;
    }
  }

  // Eventually returns true if the actual activation state matches `activated`.
  // Returns false if the Widget is destroyed before that activation state ever
  // matches `activated`. Activation may change more than once before settling
  // (e.g. while a previous window closes), so keep waiting until it matches.
  bool WaitForActivationState(bool activated) {
    while (widget_ && widget_->IsActive() != activated) {
      run_loop_ = std::make_unique<base::RunLoop>();
      run_loop_->Run();
      run_loop_.reset();
    }
    return !!widget_;
  }

  // views::WidgetObserver:

  void OnWidgetDestroying(views::Widget*) override {
    widget_->RemoveObserver(this);
    widget_ = nullptr;
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

  void OnWidgetActivationChanged(views::Widget*, bool active) override {
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

 private:
  raw_ptr<views::Widget> widget_;
  std::unique_ptr<base::RunLoop> run_loop_;
};

class PictureInPictureFrameViewControlsTestApi {
 public:
  explicit PictureInPictureFrameViewControlsTestApi(
      PictureInPictureBrowserFrameView* frame_view)
      : browser_frame_view_(frame_view) {}

  explicit PictureInPictureFrameViewControlsTestApi(
      DocumentPipFrameView* frame_view)
      : document_frame_view_(frame_view) {}

  views::Button* back_to_tab_button() const {
    return views::Button::AsButton(
        browser_frame_view_
            ? browser_frame_view_->GetBackToTabButtonForTesting()
            : document_frame_view_->GetBackToTabButtonForTesting());
  }

  views::Button* close_button() const {
    return views::Button::AsButton(
        browser_frame_view_ ? browser_frame_view_->GetCloseButtonForTesting()
                            : document_frame_view_->GetCloseButtonForTesting());
  }

  views::Label* window_title() const {
    return browser_frame_view_
               ? browser_frame_view_->GetWindowTitleForTesting()
               : document_frame_view_->GetWindowTitleForTesting();
  }

 private:
  raw_ptr<PictureInPictureBrowserFrameView> browser_frame_view_ = nullptr;
  raw_ptr<DocumentPipFrameView> document_frame_view_ = nullptr;
};

class DocumentPictureInPictureWindowControllerBrowserTest
    : public InProcessBrowserTest {
 public:
  DocumentPictureInPictureWindowControllerBrowserTest() = default;

  DocumentPictureInPictureWindowControllerBrowserTest(
      const DocumentPictureInPictureWindowControllerBrowserTest&) = delete;
  DocumentPictureInPictureWindowControllerBrowserTest& operator=(
      const DocumentPictureInPictureWindowControllerBrowserTest&) = delete;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "DocumentPictureInPictureAPI");
    InProcessBrowserTest::SetUpCommandLine(command_line);
  }

  void SetUp() override {
    base::flat_map<base::test::FeatureRef, bool> feature_states = {
        {blink::features::kDocumentPictureInPictureAPI, true},
        {blink::features::kDocumentPictureInPicturePreferInitialPlacement,
         true},
        {features::kDocumentPipStandaloneWindow, UseStandaloneDocumentPip()}};
    for (const auto& [feature, enabled] : GetAdditionalFeatureStates()) {
      feature_states[feature] = enabled;
    }
    scoped_feature_list_.InitWithFeatureStates(feature_states);
    InProcessBrowserTest::SetUp();
  }

  void SetUpWindowController(content::WebContents* web_contents) {
    pip_window_controller_ = content::PictureInPictureWindowController::
        GetOrCreateDocumentPictureInPictureController(web_contents);
  }

  content::DocumentPictureInPictureWindowController* window_controller() {
    return pip_window_controller_;
  }

  content::RenderWidgetHostView* GetRenderWidgetHostView() {
    if (!window_controller()) {
      return nullptr;
    }

    if (auto* web_contents = window_controller()->GetChildWebContents()) {
      return web_contents->GetRenderWidgetHostView();
    }

    return nullptr;
  }

  void LoadUrlAndEnterPictureInPicture(
      BrowserWindowInterface* browser,
      const GURL& test_page_url,
      const gfx::Size& window_size = gfx::Size(500, 500),
      bool prefer_initial_window_placement = false) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, test_page_url));

    content::WebContents* active_web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    ASSERT_NE(nullptr, active_web_contents);

    SetUpWindowController(active_web_contents);

    std::string script =
        base::StrCat({"createDocumentPipWindow({width:",
                      base::NumberToString(window_size.width()),
                      ",height:", base::NumberToString(window_size.height()),
                      ",preferInitialWindowPlacement:",
                      base::ToString(prefer_initial_window_placement)});
    script = base::StrCat({script, "})"});
    ASSERT_EQ(true, EvalJs(active_web_contents, script));
    ASSERT_TRUE(window_controller() != nullptr);
    // Especially on Linux, this isn't synchronous.
    ui_test_utils::CheckWaiter(
        base::BindRepeating(&content::RenderWidgetHostView::IsShowing,
                            base::Unretained(GetRenderWidgetHostView())),
        true, base::Seconds(30))
        .Wait();
    ASSERT_TRUE(GetRenderWidgetHostView()->IsShowing());
  }

  void LoadTabAndEnterPictureInPicture(
      BrowserWindowInterface* browser,
      const gfx::Size& window_size = gfx::Size(500, 500),
      bool prefer_initial_window_placement = false) {
    LoadUrlAndEnterPictureInPicture(
        browser,
        chrome_test_utils::GetTestUrl(
            base::FilePath(base::FilePath::kCurrentDirectory),
            base::FilePath(kPictureInPictureDocumentPipPage)),
        window_size, prefer_initial_window_placement);
  }

  void ClickButton(views::Button* button) {
    views::test::ButtonTestApi(button).NotifyDefaultMouseClick();
  }

  void WaitForPageLoad(content::WebContents* contents) {
    EXPECT_TRUE(WaitForLoadStop(contents));
    EXPECT_TRUE(WaitForRenderFrameReady(contents->GetPrimaryMainFrame()));
  }

  bool IsOriginSet(views::Widget* pip_widget) {
    // Document Picture In Picture windows are always positioned relative to the
    // bottom-right corner. Therefore we can assert that the origin is set
    // whenever it is not located at the top-left corner.
    return pip_widget->GetWindowBoundsInScreen().origin() != gfx::Point(0, 0);
  }

  void CheckOriginSet(views::Widget* pip_widget) {
    ui_test_utils::CheckWaiter(
        base::BindRepeating(
            &DocumentPictureInPictureWindowControllerBrowserTest::IsOriginSet,
            base::Unretained(this), pip_widget),
        true, base::Minutes(1))
        .Wait();
    EXPECT_NE(pip_widget->GetWindowBoundsInScreen().origin(), gfx::Point(0, 0));
  }

  const std::string GetPipWindowPageTitle(content::WebContents* web_contents) {
    return EvalJs(web_contents, "getPipWindowPageTitle();").ExtractString();
  }

  void SetPipWindowPageTitle(content::WebContents* web_contents,
                             std::string title) {
    std::string script =
        base::StrCat({"setPipWindowPageTitle(\"", title, "\");"});

    ASSERT_EQ(true, EvalJs(web_contents, script));
  }

  const std::string GetWindowPageTitle(content::WebContents* web_contents) {
    return EvalJs(web_contents, "getWindowPageTitle();").ExtractString();
  }

 protected:
  virtual bool UseStandaloneDocumentPip() const { return false; }

  // Features to override on top of the defaults in SetUp().
  virtual std::vector<std::pair<base::test::FeatureRef, bool>>
  GetAdditionalFeatureStates() const {
    return {};
  }

 private:
  raw_ptr<content::DocumentPictureInPictureWindowController,
          AcrossTasksDanglingUntriaged>
      pip_window_controller_ = nullptr;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class DocumentPictureInPictureWindowControllerBackendTest
    : public DocumentPictureInPictureWindowControllerBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  bool standalone_enabled() const { return GetParam(); }

  // Returns the generic Widget that hosts the PiP window, regardless of
  // which backend is in use.
  views::Widget* GetPipWidget() {
    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    CHECK(pip_web_contents);

    if (standalone_enabled()) {
      auto* host = DocumentPipHost::FromChildWebContents(pip_web_contents);
      CHECK(host);
      return host->GetWidget();
    }

    auto* browser_view = BrowserView::GetBrowserViewForBrowser(
        GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
            pip_web_contents));
    CHECK(browser_view);
    return browser_view->GetWidget();
  }

 protected:
  bool UseStandaloneDocumentPip() const override {
    return standalone_enabled();
  }
};

class DocumentPictureInPictureWindowControllerLifecycleTest
    : public DocumentPictureInPictureWindowControllerBackendTest {
 protected:
  void ExpectPipWindowOwner() {
    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    ASSERT_NE(nullptr, pip_web_contents);

    auto* host = DocumentPipHost::FromChildWebContents(pip_web_contents);
    auto* browser_window =
        BrowserWindow::FindBrowserWindowWithWebContents(pip_web_contents);
    if (standalone_enabled()) {
      EXPECT_NE(nullptr, host);
      EXPECT_EQ(nullptr, browser_window);
    } else {
      EXPECT_EQ(nullptr, host);
      EXPECT_NE(nullptr, browser_window);
    }
  }

  void ExpectPipWindowVisibleAndFocused() {
    views::Widget* pip_widget = GetPipWidget();
    ASSERT_TRUE(pip_widget);
    EXPECT_TRUE(pip_widget->IsVisible());
    WidgetActivationWaiter widget_activation_waiter(pip_widget);
    ASSERT_TRUE(widget_activation_waiter.WaitForActivationState(true));
    EXPECT_TRUE(GetRenderWidgetHostView()->HasFocus());
  }

  bool WaitForSuccessfulCreates(const base::HistogramTester& histograms,
                                int count) {
    return base::test::RunUntil([&] {
      return histograms.GetBucketCount(
                 "Media.DocumentPictureInPicture.CreateResult",
                 PictureInPictureWindowManagerUmaHelper::
                     DocumentPipCreateResult::kSuccess) == count;
    });
  }
};

class DocumentPictureInPictureWindowControllerRequestedSizeTest
    : public DocumentPictureInPictureWindowControllerBackendTest {
 protected:
  gfx::Rect GetWindowBounds() {
    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    CHECK(pip_web_contents);
    views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
        pip_web_contents->GetTopLevelNativeWindow());
    CHECK(pip_widget);
    return pip_widget->GetWindowBoundsInScreen();
  }

  gfx::Size GetContentsSize() {
    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    CHECK(pip_web_contents);
    return pip_web_contents->GetContainerBounds().size();
  }
};

class DocumentPictureInPictureWindowControllerFrameViewTest
    : public DocumentPictureInPictureWindowControllerBackendTest {
 protected:
  PictureInPictureFrameViewControlsTestApi GetPipFrameViewControls() {
    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    CHECK(pip_web_contents);

    if (standalone_enabled()) {
      auto* host = DocumentPipHost::FromChildWebContents(pip_web_contents);
      CHECK(host);
      CHECK(host->GetWidget());
      auto* frame_view = static_cast<DocumentPipFrameView*>(
          host->GetWidget()->non_client_view()->frame_view());
      CHECK(frame_view);
      return PictureInPictureFrameViewControlsTestApi(frame_view);
    }

    auto* browser_view = static_cast<BrowserView*>(
        BrowserWindow::FindBrowserWindowWithWebContents(pip_web_contents));
    CHECK(browser_view);
    auto* frame_view = static_cast<PictureInPictureBrowserFrameView*>(
        browser_view->browser_widget()->GetFrameView());
    CHECK(frame_view);
    return PictureInPictureFrameViewControlsTestApi(frame_view);
  }
};

class DocumentPictureInPictureWindowControllerBoundsCacheTest
    : public DocumentPictureInPictureWindowControllerBackendTest {
 protected:
  // Sets the PiP window's bounds through the same entry point production
  // code uses for each backend. On the legacy backend,
  // `views::Widget::SetBounds()` bypasses `BrowserView::SetBounds()`'s
  // frame-view routing (see `PictureInPictureBrowserFrameView`), so the
  // resulting bounds can disagree slightly with a direct Widget call.
  void SetPipWidgetBounds(const gfx::Rect& bounds) {
    if (standalone_enabled()) {
      GetPipWidget()->SetBounds(bounds);
      return;
    }

    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    CHECK(pip_web_contents);
    auto* browser_view = BrowserView::GetBrowserViewForNativeWindow(
        pip_web_contents->GetTopLevelNativeWindow());
    CHECK(browser_view);
    browser_view->SetBounds(bounds);
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         DocumentPictureInPictureWindowControllerBackendTest,
                         testing::Bool(),
                         BackendParamName);

INSTANTIATE_TEST_SUITE_P(All,
                         DocumentPictureInPictureWindowControllerLifecycleTest,
                         testing::Bool(),
                         BackendParamName);

INSTANTIATE_TEST_SUITE_P(
    All,
    DocumentPictureInPictureWindowControllerRequestedSizeTest,
    testing::Bool(),
    BackendParamName);

INSTANTIATE_TEST_SUITE_P(All,
                         DocumentPictureInPictureWindowControllerFrameViewTest,
                         testing::Bool(),
                         BackendParamName);

INSTANTIATE_TEST_SUITE_P(
    All,
    DocumentPictureInPictureWindowControllerBoundsCacheTest,
    testing::Bool(),
    BackendParamName);

// Helper class that waits without polling a run loop until a condition is met.
// Note that it does not ever check the condition itself; some other thing, like
// an observer (see below), must notice that the condition is set as part of
// running the RunLoop.  One must derive a subclass to do whatever specific type
// of checks are required.
class TestConditionWaiter {
 public:
  // `check_cb` should return true if the condition is satisfied, and false if
  // it is not.  Will return once the condition is satisfied.  Because browser
  // tests have a timeout, we don't bother with one here.
  //
  // Will return immediately if `check_cb` is initially true.  Otherwise, it's
  // up to the subclass to call `CheckCondition()` to check the condition.
  // Probably, these calls are the result of work being run on the RunLoop.
  void Wait(base::RepeatingCallback<bool()> check_cb) {
    check_cb_ = std::move(check_cb);
    base::RunLoop run_loop_;
    quit_closure_ = run_loop_.QuitClosure();
    if (!check_cb_.Run()) {
      run_loop_.Run();
    }
  }

 protected:
  // Check the condition callback, and stop the run loop if it's happy.  It's up
  // to the subclass to call this when the state changes.
  void CheckCondition() {
    if (check_cb_.Run()) {
      quit_closure_.Run();
    }
  }

 private:
  base::RepeatingClosure quit_closure_;
  base::RepeatingCallback<bool()> check_cb_;
};

// Specialization of `TestConditionWaiter` that's useful for many types of
// observers.  The template argument is the observer type (e.g.,
// views::WidgetObserver).  Derive from this class, and implement whatever
// methods on `ObserverType` you need.  The subclass should call
// `CheckCondition()` to see if the condition is met.
template <typename ObserverType>
class TestObserverWaiter : public TestConditionWaiter, public ObserverType {
 public:
  // Same as `TestConditionWaiter::Wait()`, except it registers and unregisters
  // the observer on `y`.  It also guarantees that all calls to `check_cb` will
  // be made while `this` is registered to observe `y`.
  template <typename ObservedType>
  void Wait(ObservedType* y, base::RepeatingCallback<bool()> check_cb) {
    y->AddObserver(this);
    TestConditionWaiter::Wait(std::move(check_cb));
    y->RemoveObserver(this);
  }
};

}  // namespace

// Checks the creation of the window controller, as well as basic window
// creation, visibility and activation.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerLifecycleTest,
                       CreationAndVisibilityAndActivation) {
  LoadTabAndEnterPictureInPicture(browser());

  ASSERT_TRUE(GetRenderWidgetHostView());
  EXPECT_TRUE(GetRenderWidgetHostView()->IsShowing());
  ExpectPipWindowVisibleAndFocused();
  ExpectPipWindowOwner();

  // Also verify that the window manager agrees about which WebContents is
  // which; the opener should not be the child web contents, but the child
  // contents should be(!).
  EXPECT_FALSE(PictureInPictureWindowManager::IsChildWebContents(
      window_controller()->GetWebContents()));
  EXPECT_TRUE(PictureInPictureWindowManager::IsChildWebContents(
      window_controller()->GetChildWebContents()));
}

// Regression test for https://crbug.com/40214901 - opening a
// picture-in-picture window twice in a row should work, closing the old
// window before opening the new one.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerLifecycleTest,
                       CreateTwice) {
  base::HistogramTester histogram_tester;
  LoadTabAndEnterPictureInPicture(browser());
  ASSERT_TRUE(WaitForSuccessfulCreates(histogram_tester, 1));

  ASSERT_TRUE(window_controller()->GetWebContents());
  ASSERT_TRUE(window_controller()->GetChildWebContents());
  content::WebContentsDestroyedWatcher destroyed_watcher(
      window_controller()->GetChildWebContents());

  // Now open the window a second time, without previously closing the
  // original window.
  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true, EvalJs(active_web_contents,
                         "documentPictureInPicture.requestWindow()"
                         ".then(w => true)"));

  // The first WebContents should be destroyed. Closing it runs the page's
  // unload handlers in the renderer first, so it is destroyed asynchronously.
  destroyed_watcher.Wait();
  EXPECT_TRUE(destroyed_watcher.IsDestroyed());

  // The new window should be visible, active, and focused.
  ASSERT_TRUE(GetRenderWidgetHostView());
  EXPECT_TRUE(GetRenderWidgetHostView()->IsShowing());
  ExpectPipWindowVisibleAndFocused();
  ExpectPipWindowOwner();
  ASSERT_TRUE(WaitForSuccessfulCreates(histogram_tester, 2));
  histogram_tester.ExpectBucketCount(
      "Media.DocumentPictureInPicture.CreateResult",
      PictureInPictureWindowManagerUmaHelper::DocumentPipCreateResult::kAttempt,
      2);
  histogram_tester.ExpectBucketCount(
      "Media.DocumentPictureInPicture.CreateResult",
      PictureInPictureWindowManagerUmaHelper::DocumentPipCreateResult::kSuccess,
      2);
  histogram_tester.ExpectTotalCount(
      "Media.DocumentPictureInPicture.CreateResult", 4);
}

// Opening a window records one attempt and one successful create result.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerLifecycleTest,
                       RecordsCreateResult) {
  base::HistogramTester histogram_tester;
  LoadTabAndEnterPictureInPicture(browser());

  ASSERT_TRUE(WaitForSuccessfulCreates(histogram_tester, 1));
  content::WebContentsDestroyedWatcher destroyed_watcher(
      window_controller()->GetChildWebContents());
  window_controller()->Close(/*should_pause_video=*/true);
  destroyed_watcher.Wait();
  histogram_tester.ExpectBucketCount(
      "Media.DocumentPictureInPicture.CreateResult",
      PictureInPictureWindowManagerUmaHelper::DocumentPipCreateResult::kAttempt,
      1);
  histogram_tester.ExpectBucketCount(
      "Media.DocumentPictureInPicture.CreateResult",
      PictureInPictureWindowManagerUmaHelper::DocumentPipCreateResult::kSuccess,
      1);
  histogram_tester.ExpectTotalCount(
      "Media.DocumentPictureInPicture.CreateResult", 2);
}

// Tests closing the document picture-in-picture window.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerLifecycleTest,
                       CloseWindow) {
  LoadTabAndEnterPictureInPicture(browser());
  ExpectPipWindowOwner();

  window_controller()->Close(/*should_pause_video=*/true);

  ASSERT_FALSE(window_controller()->GetChildWebContents());
}

// Tests navigating the opener closes the picture in picture window.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       ClosePictureInPictureOnOpenerNavigation) {
  ASSERT_NO_FATAL_FAILURE(LoadTabAndEnterPictureInPicture(browser()));

  auto* opener = browser()->GetTabStripModel()->GetActiveWebContents();
  auto* child = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, child);
  auto* widget =
      views::Widget::GetWidgetForNativeWindow(child->GetTopLevelNativeWindow());
  ASSERT_NE(nullptr, widget);
  content::WebContentsDestroyedWatcher child_destroyed_watcher(child);
  views::test::WidgetDestroyedWaiter widget_destroyed_waiter(widget);
  auto* host = DocumentPipHost::FromWebContents(opener);
  ASSERT_EQ(standalone_enabled(), host != nullptr);
  base::WeakPtr<DocumentPipHost> host_weak =
      host ? host->GetWeakPtr() : nullptr;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  child_destroyed_watcher.Wait();
  widget_destroyed_waiter.Wait();
  ASSERT_FALSE(window_controller()->GetChildWebContents());
  if (standalone_enabled()) {
    ASSERT_TRUE(host_weak);
    EXPECT_EQ(host_weak.get(), DocumentPipHost::FromWebContents(opener));
    EXPECT_EQ(nullptr, host_weak->GetWidget());
    EXPECT_EQ(nullptr, host_weak->GetChildWebContents());
  }
}

// Navigation by the pip window to a new document should close the pip
// window.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       CloseOnPictureInPictureNavigationToNewDocument) {
  LoadTabAndEnterPictureInPicture(browser());

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true, EvalJs(active_web_contents,
                         "navigateInDocumentPipWindow('http://media/"
                         "picture_in_picture/blank.html');"));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(window_controller()->GetChildWebContents());
}

// Navigation within the pip window's document should not close the pip
// window.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       DoNotCloseOnPictureInPictureNavigationInsideDocument) {
  LoadTabAndEnterPictureInPicture(browser());

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true, EvalJs(active_web_contents,
                         "navigateInDocumentPipWindow('#top');"));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(window_controller()->GetChildWebContents());
}

// Refreshing the pip window's document should close the pip window.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       CloseOnPictureInPictureRefresh) {
  LoadTabAndEnterPictureInPicture(browser());

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true, EvalJs(active_web_contents, "refreshInDocumentPipWindow();"));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(window_controller()->GetChildWebContents());
}

// Explicitly navigating to about:blank should close the pip window.
// Regression test for https://crbug.com/40062959.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       CloseOnPictureInPictureNavigatedToAboutBlank) {
  LoadTabAndEnterPictureInPicture(browser());

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true, EvalJs(active_web_contents,
                         "navigateInDocumentPipWindow('about:blank');"));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(window_controller()->GetChildWebContents());
}

// Explicitly navigating to the empty string should close the pip window.
// Regression test for https://crbug.com/40062959.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       CloseOnPictureInPictureNavigatedToEmptyString) {
  LoadTabAndEnterPictureInPicture(browser());

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true,
            EvalJs(active_web_contents, "navigateInDocumentPipWindow('');"));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(window_controller()->GetChildWebContents());
}

// Adding a script to the popup window should not crash.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       AddScriptToPictureInPictureWindow) {
  LoadTabAndEnterPictureInPicture(browser());

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true, EvalJs(active_web_contents,
                         "addScriptToPictureInPictureWindow();"));
  base::RunLoop().RunUntilIdle();
}

// Window controller bounds should be greater or equal to the web content
// bounds.
IN_PROC_BROWSER_TEST_P(
    DocumentPictureInPictureWindowControllerRequestedSizeTest,
    CheckWindowBoundsGreaterOrEqualToWebContents) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* web_contents = window_controller()->GetChildWebContents();
  ASSERT_TRUE(web_contents);

  std::optional<gfx::Rect> pip_window_bounds =
      PictureInPictureWindowManager::GetInstance()
          ->GetPictureInPictureWindowBoundsInScreen();
  ASSERT_TRUE(pip_window_bounds.has_value());

  gfx::Rect container_bounds = web_contents->GetContainerBounds();

  EXPECT_GE(pip_window_bounds->width(), container_bounds.width());
  EXPECT_GE(pip_window_bounds->height(), container_bounds.height());
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerFrameViewTest,
                       FocusInitiatorWhenBackToTab) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* opener_web_contents = window_controller()->GetWebContents();

  // Open a new tab.
  GURL test_page_url = chrome_test_utils::GetTestUrl(
      base::FilePath(base::FilePath::kCurrentDirectory),
      base::FilePath(kPictureInPictureDocumentPipPage));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_NE(browser()->GetTabStripModel()->GetActiveWebContents(),
            opener_web_contents);

  views::Button* back_to_tab_button =
      GetPipFrameViewControls().back_to_tab_button();
  ASSERT_NE(nullptr, back_to_tab_button);
  ClickButton(back_to_tab_button);
  EXPECT_FALSE(window_controller()->GetChildWebContents());
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents(),
            opener_web_contents);
}

// Make sure that document PiP fails without a secure context.
// TODO(crbug.com/40842257): Consider replacing this with a web platform test.
IN_PROC_BROWSER_TEST_F(DocumentPictureInPictureWindowControllerBrowserTest,
                       RequiresSecureContext) {
  GURL test_page_url("http://media/picture-in-picture/blank.html");
  ASSERT_FALSE(network::IsUrlPotentiallyTrustworthy(test_page_url));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_page_url));

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_NE(nullptr, active_web_contents);

  // In an insecure context, there should not be a method.
  EXPECT_EQ(false, EvalJs(active_web_contents,
                          "'documentPictureInPicture' in window"));
}

// Make sure that inner bounds of document PiP windows are not smaller than the
// allowed minimum size.
IN_PROC_BROWSER_TEST_P(
    DocumentPictureInPictureWindowControllerRequestedSizeTest,
    MinimumWindowInnerBounds) {
  LoadTabAndEnterPictureInPicture(browser(), gfx::Size(100, 20));

  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  const gfx::Size minimum_size =
      PictureInPictureWindowManager::GetMinimumInnerWindowSize();
  const gfx::Size contents_size = GetContentsSize();
  EXPECT_GE(contents_size.width(), minimum_size.width());
  EXPECT_GE(contents_size.height(), minimum_size.height());
}

// Make sure that outer bounds of document PiP windows do not exceed the allowed
// maximum size.
IN_PROC_BROWSER_TEST_P(
    DocumentPictureInPictureWindowControllerRequestedSizeTest,
    MaximumWindowOuterBounds) {
  const BrowserWindow* const browser_window =
      BrowserWindow::FromBrowser(browser());
  const gfx::NativeWindow native_window = browser_window->GetNativeWindow();
  const display::Screen* const screen = display::Screen::Get();
  const display::Display display =
      screen->GetDisplayNearestWindow(native_window);
  const gfx::Size maximum_window_size =
      PictureInPictureWindowManager::GetMaximumWindowSize(display);

  // Attempt to create a Document PiP window with size greater than the maximum
  // window size.
  LoadTabAndEnterPictureInPicture(browser(),
                                  maximum_window_size + gfx::Size(1000, 2000));

  // Confirm that the size of the outer window bounds are equal to or less than
  // the maximum size.
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  EXPECT_LE(GetWindowBounds().width(), maximum_window_size.width());
  EXPECT_LE(GetWindowBounds().height(), maximum_window_size.height());
}

// Context menu should not be shown when right clicking on a document picture in
// picture window title.
IN_PROC_BROWSER_TEST_F(DocumentPictureInPictureWindowControllerBrowserTest,
                       ContextMenuIsDisabled) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  auto* browser_view = static_cast<BrowserView*>(
      BrowserWindow::FindBrowserWindowWithWebContents(pip_web_contents));
  auto* pip_frame_view = static_cast<PictureInPictureBrowserFrameView*>(
      browser_view->browser_widget()->GetFrameView());

  // Get the document picture in picture window title and the location to be
  // clicked.
  views::Label* window_title = pip_frame_view->GetWindowTitleForTesting();
  const gfx::Point click_location =
      window_title->GetBoundsInScreen().CenterPoint();

  // Simulate a click on the document picture in picture window title, and
  // verify that the context menu is not shown.
  pip_frame_view->browser_widget()->ShowContextMenuForViewImpl(
      window_title, click_location, ui::mojom::MenuSourceType::kMouse);

  EXPECT_EQ(false,
            pip_frame_view->browser_widget()->IsMenuRunnerRunningForTesting());
}

class DocumentPictureInPictureWindowControllerStandaloneTest
    : public DocumentPictureInPictureWindowControllerBrowserTest {
 protected:
  bool UseStandaloneDocumentPip() const override { return true; }
};

// Standalone counterpart of ContextMenuIsDisabled, which needs a BrowserWidget.
// Checks controller installation only, without simulating a native caption
// click.
IN_PROC_BROWSER_TEST_F(DocumentPictureInPictureWindowControllerStandaloneTest,
                       ContextMenuIsDisabled) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  auto* host = DocumentPipHost::FromChildWebContents(pip_web_contents);
  ASSERT_TRUE(host);
  views::View* const contents_view = host->GetWidget()->GetContentsView();
  ASSERT_TRUE(contents_view->context_menu_controller());
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerFrameViewTest,
                       WindowClosesEvenIfDisconnectedFromWindowManager) {
  // Rarely, `PictureInPictureWindowManager` fails to close the PiP window.
  // It's unclear why this happens, but the frame should fall back and close
  // itself.
  LoadTabAndEnterPictureInPicture(browser());
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);
  // Make the window manager forget about the window controller, which will
  // cause it to fail to close the window when asked.
  PictureInPictureWindowManager::GetInstance()
      ->set_window_controller_for_testing(nullptr);
  views::Button* close_button = GetPipFrameViewControls().close_button();
  ASSERT_NE(nullptr, close_button);
  ClickButton(close_button);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(window_controller()->GetChildWebContents());
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerFrameViewTest,
                       WindowTitleHasCorrectDirectionality) {
  LoadTabAndEnterPictureInPicture(browser());
  views::Label* window_title = GetPipFrameViewControls().window_title();
  ASSERT_NE(nullptr, window_title);

  // The directionality should be LTR to prevent spoofing.
  EXPECT_EQ(base::i18n::LEFT_TO_RIGHT,
            window_title->GetTextDirectionForTesting());

  // Set the window title to a RTL string.
  const char16_t kRtl[] = u"אבג";
  window_title->SetText(kRtl);
  EXPECT_EQ(kRtl, window_title->GetText());

  // The directionality should still be LTR.
  EXPECT_EQ(base::i18n::LEFT_TO_RIGHT,
            window_title->GetTextDirectionForTesting());
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerFrameViewTest,
                       WindowTitleShowsOpenerHost) {
  const GURL test_page_url = embedded_test_server()->GetURL(
      "/media/picture-in-picture/document-pip.html?query=1#fragment");
  LoadUrlAndEnterPictureInPicture(browser(), test_page_url);

  views::Label* window_title = GetPipFrameViewControls().window_title();
  ASSERT_NE(nullptr, window_title);
  EXPECT_EQ(base::UTF8ToUTF16(base::StrCat(
                {test_page_url.host(), ":", test_page_url.port()})),
            window_title->GetText());
}

// A page-authored JavaScript dialog may overlap the contents divider, but must
// not cover the browser-owned origin/title strip or controls.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerFrameViewTest,
                       JavaScriptDialogPlacedBelowFrameView) {
  LoadTabAndEnterPictureInPicture(browser());
  content::WebContents* pip_web_contents =
      window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  auto* dialog_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          pip_web_contents);
  ASSERT_NE(nullptr, dialog_manager);
  base::RunLoop dialog_shown;
  dialog_manager->SetDialogShownCallbackForTesting(dialog_shown.QuitClosure());
  content::ExecuteScriptAsync(pip_web_contents, "alert('hello');");
  dialog_shown.Run();
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());

  views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_web_contents->GetTopLevelNativeWindow());
  ASSERT_NE(nullptr, pip_widget);
  views::Widget* dialog_widget = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    for (views::Widget* owned :
         views::Widget::GetAllOwnedWidgets(pip_widget->GetNativeView())) {
      if (owned->IsVisible() && owned->widget_delegate() &&
          owned->widget_delegate()->AsDialogDelegate()) {
        dialog_widget = owned;
        return true;
      }
    }
    return false;
  }));
  // The frame view owns the strip above the client view in both backends.
  ASSERT_NE(nullptr, pip_widget->client_view());
  gfx::Rect allowed_bounds = pip_widget->client_view()->GetBoundsInScreen();
  ASSERT_GT(allowed_bounds.y(), pip_widget->GetWindowBoundsInScreen().y());
  constexpr int kConstrainedWindowOverlap = 3;
  allowed_bounds.Inset(gfx::Insets::TLBR(-kConstrainedWindowOverlap, 0, 0, 0));
  gfx::Rect dialog_bounds = dialog_widget->GetWindowBoundsInScreen();
  ASSERT_TRUE(dialog_widget->non_client_view());
  // Compare the visible dialog, excluding its frame border and shadow.
  dialog_bounds.Inset(
      dialog_widget->non_client_view()->frame_view()->GetInsets());
  EXPECT_EQ(dialog_bounds.y(), allowed_bounds.y())
      << "dialog " << dialog_bounds.ToString() << " overlaps frame above "
      << allowed_bounds.ToString();
  EXPECT_TRUE(allowed_bounds.Contains(dialog_bounds))
      << "dialog " << dialog_bounds.ToString() << " outside client area "
      << allowed_bounds.ToString();

  dialog_manager->ClickDialogButtonForTesting(/*accept=*/true,
                                              std::u16string());
}

#if BUILDFLAG(IS_CHROMEOS)
// Verify that it is possible to resize a document picture in picture window
// using the resize outside bound in ChromeOS ASH.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       CanResizeUsingOutsideBounds) {
  // Attempt to create a Document PiP window with the minimum window size.
  LoadTabAndEnterPictureInPicture(
      browser(), PictureInPictureWindowManager::GetMinimumInnerWindowSize());
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  // Get a point within the resize outside bounds.
  views::Widget* pip_widget = GetPipWidget();
  ASSERT_TRUE(pip_widget);
  const auto left_center_point =
      pip_widget->GetWindowBoundsInScreen().left_center();
  const auto resize_outside_bound_point =
      gfx::Point(left_center_point.x() - chromeos::kResizeInsideBoundsSize -
                     chromeos::kResizeOutsideBoundsSize / 2,
                 left_center_point.y());

  // Perform a click on the left resize outside bound, followed by a drag to the
  // left.
  aura::Window* window = pip_widget->GetNativeWindow();
  const auto initial_window_size = window->GetBoundsInScreen().size();
  ui::test::EventGenerator event_generator(window->GetRootWindow());
  event_generator.set_current_screen_location(resize_outside_bound_point);
  const int drag_distance = 10;
  event_generator.DragMouseBy(-drag_distance, 0);

  // Verify that the rezise took place.
  const auto expected_size = initial_window_size + gfx::Size(drag_distance, 0);
  ASSERT_EQ(expected_size, window->GetBoundsInScreen().size());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBoundsCacheTest,
                       WindowBoundsAreCached) {
#if BUILDFLAG(IS_OZONE)
  // Ozone/wayland doesn't support getting/setting window position in global
  // screen coordinates. So this test is not applicable there as it essentially
  // validates that.
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP();
  }
#endif
  // Create a Document PiP window with any size.  We want to be sure that this
  // fits in the display comfortably.
  const gfx::Size size(400, 410);
  auto display = display::Display::GetDefaultDisplay();
  ASSERT_LE(size.width(), display.size().width() * 0.8);
  ASSERT_LE(size.height(), display.size().height() * 0.8);

  LoadTabAndEnterPictureInPicture(browser(), size);
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);
  views::Widget* pip_widget = GetPipWidget();
  ASSERT_TRUE(pip_widget);

  // Wait for the window origin location to be set. This is needed to eliminate
  // test flakiness.
  CheckOriginSet(pip_widget);

  // Get the bounds, which might not be the same size we asked for.
  const gfx::Rect original_window_bounds =
      pip_widget->GetWindowBoundsInScreen();
  gfx::Rect window_bounds = original_window_bounds;

  // Move the window and change the size.  Make sure that it stays on-screen.
  // Also make sure it gets smaller, in case one of the bounds was clipped to
  // the display size.
  ASSERT_GE(window_bounds.x(), 10);
  ASSERT_GE(window_bounds.y(), 10);
  window_bounds -= gfx::Vector2d(10, 10);
#if !BUILDFLAG(IS_LINUX)
  // During resize, aura on linux posts delayed work to update the size:
  //
  // PictureInPictureWindowManager::UpdateCachedBounds()
  // views::Widget::OnNativeWidgetSizeChanged()
  // views::DesktopNativeWidgetAura::OnHostResized()
  // aura::WindowTreeHost::OnHostResizedInPixels()
  // aura::WindowTreeHostPlatform::OnBoundsChanged()
  // BrowserDesktopWindowTreeHostLinux::OnBoundsChanged()
  // ui::X11Window::NotifyBoundsChanged()
  // ui::X11Window::DelayedResize()
  // base::internal::CancelableCallbackImpl<>::ForwardOnce<>()
  //
  // This starts when the window is opened, so the posted work tries to set the
  // size to what we requested above.
  //
  // If the test is fast enough to update the bounds before the original posted
  // work completes, then the posted work will cause a cache update back to the
  // original size.  Luckily, the position isn't updated so we can at least make
  // sure that the cache is doing something, even on linux.
  //
  // On other platforms, we change the size here to test both.
  window_bounds.set_size(
      {window_bounds.width() - 10, window_bounds.height() - 10});
#endif  // !BUILDFLAG(IS_LINUX)

  SetPipWidgetBounds(window_bounds);

  // Wait for the bounds to change.  It would be nice if we didn't need to
  // explicitly create a variable.  A temporary would do it, but it seems like
  // temporaries and anonymous types don't work well together.
  struct : TestObserverWaiter<views::WidgetObserver> {
    void OnWidgetBoundsChanged(views::Widget*,
                               const gfx::Rect& bounds) override {
      CheckCondition();
    }
  } waiter;
  waiter.Wait(pip_widget,
              base::BindRepeating(
                  [](const gfx::Rect& expected, views::Widget* pip_widget) {
                    return expected == pip_widget->GetWindowBoundsInScreen();
                  },
                  window_bounds, pip_widget));

  // Open a new pip window, and make sure that it's not in the same place it was
  // last time.
  LoadTabAndEnterPictureInPicture(browser(), size);
  auto* pip_web_contents_2 = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents_2);
  WaitForPageLoad(pip_web_contents_2);
  views::Widget* pip_widget_2 = GetPipWidget();
  ASSERT_TRUE(pip_widget_2);

  // The new window should match the bounds we set for the old one, which differ
  // from the default.
  EXPECT_EQ(pip_widget_2->GetWindowBoundsInScreen(), window_bounds);

  // Close the window and re-open it, but request no cache this time.  This
  // should revert it to its original bounds.
  LoadTabAndEnterPictureInPicture(browser(), size,
                                  /*prefer_initial_window_placement=*/true);
  auto* pip_web_contents_3 = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents_3);
  WaitForPageLoad(pip_web_contents_3);
  views::Widget* pip_widget_3 = GetPipWidget();
  ASSERT_TRUE(pip_widget_3);
  EXPECT_EQ(pip_widget_3->GetWindowBoundsInScreen(), original_window_bounds);
}

// Parameters for the window margin tests: which Document PiP backend to run and
// the requested window size.
struct WindowMarginsParam {
  bool standalone;
  gfx::Size requested_size;
};

class DocumentPictureInPictureWindowControllerWindowSizeBrowserTest
    : public DocumentPictureInPictureWindowControllerBrowserTest,
      public testing::WithParamInterface<WindowMarginsParam> {
 protected:
  bool UseStandaloneDocumentPip() const override {
    return GetParam().standalone;
  }
};

std::vector<WindowMarginsParam> GetWindowMarginsParams() {
  std::vector<WindowMarginsParam> params;
  for (const bool standalone : {false, true}) {
    for (const gfx::Size& size :
         {gfx::Size(1, 1), gfx::Size(22, 22), gfx::Size(300, 300),
          gfx::Size(500, 500), gfx::Size(250, 670)}) {
      params.push_back({standalone, size});
    }
  }
  return params;
}

INSTANTIATE_TEST_SUITE_P(
    WindowSizes,
    DocumentPictureInPictureWindowControllerWindowSizeBrowserTest,
    testing::ValuesIn(GetWindowMarginsParams()),
    [](const testing::TestParamInfo<WindowMarginsParam>& info) {
      return base::StrCat(
          {info.param.standalone ? "Standalone" : "BrowserBacked", "_",
           base::NumberToString(info.param.requested_size.width()), "x",
           base::NumberToString(info.param.requested_size.height())});
    });

#if BUILDFLAG(IS_LINUX)
// TODO(crbug.com/40923223): Fix and re-enable this test for Linux.
// This test is flaky on Linux, sometimes the window origin is not updated
// before the test harness timeout.
#define MAYBE_VerifyWindowMargins DISABLED_VerifyWindowMargins
#else
#define MAYBE_VerifyWindowMargins VerifyWindowMargins
#endif
// Test that the document PiP window margins are correct.
IN_PROC_BROWSER_TEST_P(
    DocumentPictureInPictureWindowControllerWindowSizeBrowserTest,
    MAYBE_VerifyWindowMargins) {
  const BrowserWindow* const browser_window =
      BrowserWindow::FromBrowser(browser());
  const gfx::NativeWindow native_window = browser_window->GetNativeWindow();
  const display::Screen* const screen = display::Screen::Get();
  const display::Display display =
      screen->GetDisplayNearestWindow(native_window);

  // Create a Document PiP window with the given size.
  LoadTabAndEnterPictureInPicture(browser(), GetParam().requested_size);
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);
  views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_web_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(pip_widget);

  // Wait for the window origin location to be set. This is needed to eliminate
  // test flakiness.
  CheckOriginSet(pip_widget);

  // Make sure that the right and bottom window margins are equal.
  gfx::Rect window_bounds = pip_widget->GetWindowBoundsInScreen();
  gfx::Rect work_area = display.work_area();
  int window_diff_width = work_area.right() - window_bounds.width();
  int window_diff_height = work_area.bottom() - window_bounds.height();
  ASSERT_EQ(work_area.right() - window_bounds.right(),
            work_area.bottom() - window_bounds.bottom());

  // Make sure that the right and bottom window margins have distance of 2% the
  // average of the two window size differences.
  int buffer = (window_diff_width + window_diff_height) / 2 * 0.02;
  gfx::Point expected_origin =
      gfx::Point(window_diff_width - buffer, window_diff_height - buffer);
  ASSERT_EQ(window_bounds.origin(), expected_origin);
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       DoNotDeferMediaLoadIfWindowOpened) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* opener_web_contents = window_controller()->GetWebContents();

  // Open a new foreground tab.
  GURL test_page_url = chrome_test_utils::GetTestUrl(
      base::FilePath(base::FilePath::kCurrentDirectory),
      base::FilePath(kPictureInPictureDocumentPipPage));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_NE(browser()->GetTabStripModel()->GetActiveWebContents(),
            opener_web_contents);

  ASSERT_EQ(true, EvalJs(opener_web_contents, "loadAndPlayVideo();"));
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       MatchMediaQuery) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath(base::FilePath::kCurrentDirectory),
                     base::FilePath(kPictureInPictureDocumentPipPage))));
  auto* opener_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(opener_web_contents);
  // The display mode must be correct as soon as requestWindow() resolves.
  ASSERT_EQ(true, EvalJs(opener_web_contents, R"(
    (async () => {
      const pipWindow = await documentPictureInPicture.requestWindow(
          {width: 400, height: 300});
      return pipWindow.matchMedia('(display-mode: picture-in-picture)').matches;
    })()
  )"));
}

// Make sure that inner bounds of document PiP windows match the requested size.
IN_PROC_BROWSER_TEST_P(
    DocumentPictureInPictureWindowControllerRequestedSizeTest,
    InnerBoundsMatchRequest) {
  constexpr auto size = gfx::Size(400, 450);
  LoadTabAndEnterPictureInPicture(browser(), size);

  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  const gfx::Size contents_size = GetContentsSize();
  EXPECT_NEAR(size.width(), contents_size.width(), 1);
  EXPECT_NEAR(size.height(), contents_size.height(), 1);
}

// When `window.open()` is called from a picture-in-picture window, it must lose
// focus to the newly opened window to prevent multiple popunders from opening
// when a user types multiple keys in a picture-in-picture window.
IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       WindowOpenLosesFocus) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* web_contents = window_controller()->GetChildWebContents();
  ASSERT_TRUE(web_contents);
  views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
      web_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(pip_widget);
  WidgetActivationWaiter widget_activation_waiter(pip_widget);

  // Ensure that the picture-in-picture window has system focus.
  pip_widget->Activate();
  ASSERT_TRUE(widget_activation_waiter.WaitForActivationState(true));

  // Call `window.open()` to open a popup window.
  EXPECT_TRUE(
      ExecJs(web_contents,
             "window.open('about:blank', '_blank', 'width=300,height=300');"));

  // The picture-in-picture window should no longer have system focus.
  EXPECT_TRUE(widget_activation_waiter.WaitForActivationState(false));
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       AccessibleWindowNameTracksOpenerTitle) {
  auto* profile_manager = g_browser_process->profile_manager();
  auto* profile_entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(browser()->GetProfile()->GetPath());
  ASSERT_TRUE(profile_entry);
  profile_entry->SetLocalProfileName(u"Test profile",
                                     /*is_default_name=*/false);
  ProfileAttributesInitParams profile_params;
  profile_params.profile_path =
      profile_manager->user_data_dir().AppendASCII("Other profile");
  profile_params.profile_name = u"Other profile";
  profile_manager->GetProfileAttributesStorage().AddProfile(
      std::move(profile_params));
  ASSERT_GT(profile_manager->GetNumberOfProfiles(), 1u);

  ASSERT_NO_FATAL_FAILURE(LoadTabAndEnterPictureInPicture(browser()));
  auto* opener = window_controller()->GetWebContents();
  auto* child = window_controller()->GetChildWebContents();
  ASSERT_TRUE(child);
  ASSERT_TRUE(content::WaitForLoadStop(child));
  auto* widget = GetPipWidget();
  ASSERT_TRUE(widget);

  EXPECT_EQ(u"Document Picture-in-Picture - Test profile",
            widget->GetRootView()->GetViewAccessibility().GetCachedName());

  content::TitleWatcher child_title_watcher(child, u"PiP child title");
  SetPipWindowPageTitle(opener, "PiP child title");
  EXPECT_EQ(u"PiP child title", child_title_watcher.WaitAndGetTitle());
  EXPECT_EQ(u"Document Picture-in-Picture - Test profile",
            widget->GetRootView()->GetViewAccessibility().GetCachedName());

  const std::u16string updated_opener_title = u"Updated opener title";
  content::TitleWatcher opener_title_watcher(opener, updated_opener_title);
  ASSERT_TRUE(ExecJs(opener, content::JsReplace("document.title = $1;",
                                                updated_opener_title)));
  ASSERT_EQ(updated_opener_title, opener_title_watcher.WaitAndGetTitle());
  EXPECT_EQ(u"Updated opener title - Test profile",
            widget->widget_delegate()->GetAccessibleWindowTitle());
  // BrowserView does not observe opener title changes, so only check the
  // updated cached name on standalone PiP.
  if (standalone_enabled()) {
    EXPECT_EQ(u"Updated opener title - Test profile",
              widget->GetRootView()->GetViewAccessibility().GetCachedName());
  }
}

IN_PROC_BROWSER_TEST_P(DocumentPictureInPictureWindowControllerBackendTest,
                       AccessibleWindowNameIncludesIncognito) {
  auto* incognito_browser = CreateIncognitoBrowser();
  ASSERT_NO_FATAL_FAILURE(LoadTabAndEnterPictureInPicture(incognito_browser));
  ASSERT_TRUE(
      content::WaitForLoadStop(window_controller()->GetChildWebContents()));
  auto* widget = GetPipWidget();
  ASSERT_TRUE(widget);

  EXPECT_EQ(u"Document Picture-in-Picture (Incognito)",
            widget->GetRootView()->GetViewAccessibility().GetCachedName());
}

IN_PROC_BROWSER_TEST_F(DocumentPictureInPictureWindowControllerBrowserTest,
                       AccessibleTabLabelReturnsCorrectTitle) {
  LoadTabAndEnterPictureInPicture(browser());
  auto* opener_web_contents = window_controller()->GetWebContents();
  auto* pip_web_contents = window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  WaitForPageLoad(pip_web_contents);

  auto* pip_browser_view = static_cast<BrowserView*>(
      BrowserWindow::FindBrowserWindowWithWebContents(pip_web_contents));

  // Verify that the pip window page title is empty and, the opener window page
  // title is not.
  const std::string pip_window_page_title =
      GetPipWindowPageTitle(opener_web_contents);
  EXPECT_TRUE(pip_window_page_title.empty());
  const std::string window_page_title = GetWindowPageTitle(opener_web_contents);
  EXPECT_FALSE(window_page_title.empty());

  // Verify that the accessible label returns the opener window page title, when
  // the pip window page title is not set.
  EXPECT_EQ(base::UTF8ToUTF16(window_page_title),
            tabs::GetAccessibleTabLabel(
                pip_browser_view->browser()->GetTabStripModel()->GetActiveTab(),
                /*is_for_tab=*/false));

  // Set the pip window page title and ensure that the pip and opener window
  // page titles are different.
  const std::string new_pip_window_page_title = "Test PiP Page Title";
  SetPipWindowPageTitle(opener_web_contents, new_pip_window_page_title);
  EXPECT_EQ(new_pip_window_page_title,
            GetPipWindowPageTitle(opener_web_contents));
  EXPECT_NE(new_pip_window_page_title, window_page_title);

  // Verify that, although the pip window page title is set, the accessible
  // label returns the opener window page title.
  EXPECT_EQ(base::UTF8ToUTF16(window_page_title),
            tabs::GetAccessibleTabLabel(
                pip_browser_view->browser()->GetTabStripModel()->GetActiveTab(),
                /*is_for_tab=*/false));
}

// Keeps the picker open until the test observes tucking and cancels it.
class TuckingTestSelectFileDialog : public ui::SelectFileDialog {
 public:
  TuckingTestSelectFileDialog(
      Listener* listener,
      std::unique_ptr<ui::SelectFilePolicy> policy,
      base::OnceCallback<void(base::OnceClosure)> on_shown)
      : ui::SelectFileDialog(listener, std::move(policy)),
        on_shown_(std::move(on_shown)) {}

 private:
  ~TuckingTestSelectFileDialog() override = default;

  // ui::SelectFileDialog overrides
  void SelectFileImpl(Type type,
                      const std::u16string& title,
                      const base::FilePath& default_path,
                      const FileTypeInfo* file_types,
                      int file_type_index,
                      const base::FilePath::StringType& default_extension,
                      gfx::NativeWindow owning_window,
                      const GURL* caller) override {
    std::move(on_shown_).Run(base::BindOnce(
        &TuckingTestSelectFileDialog::Cancel, weak_factory_.GetWeakPtr()));
  }

  bool IsRunning(gfx::NativeWindow owning_window) const override {
    return true;
  }
  void ListenerDestroyed() override {}
  bool HasMultipleFileTypeChoicesImpl() override { return false; }

  void Cancel() { listener_->FileSelectionCanceled(); }

  base::OnceCallback<void(base::OnceClosure)> on_shown_;
  base::WeakPtrFactory<TuckingTestSelectFileDialog> weak_factory_{this};
};

class TuckingTestSelectFileDialogFactory : public ui::SelectFileDialogFactory {
 public:
  explicit TuckingTestSelectFileDialogFactory(
      base::OnceCallback<void(base::OnceClosure)> on_shown)
      : on_shown_(std::move(on_shown)) {}
  ~TuckingTestSelectFileDialogFactory() override = default;

  ui::SelectFileDialog* Create(
      ui::SelectFileDialog::Listener* listener,
      std::unique_ptr<ui::SelectFilePolicy> policy) override {
    return new TuckingTestSelectFileDialog(listener, std::move(policy),
                                           std::move(on_shown_));
  }

 private:
  base::OnceCallback<void(base::OnceClosure)> on_shown_;
};

class DocumentPictureInPictureWindowControllerTuckingBrowserTest
    : public DocumentPictureInPictureWindowControllerBackendTest {
 protected:
  std::vector<std::pair<base::test::FeatureRef, bool>>
  GetAdditionalFeatureStates() const override {
    return {{media::kFileDialogsTuckPictureInPicture, true}};
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    DocumentPictureInPictureWindowControllerTuckingBrowserTest,
    testing::Bool(),
    BackendParamName);

// Test when the file picker is opened, the pip window is tucked.
IN_PROC_BROWSER_TEST_P(
    DocumentPictureInPictureWindowControllerTuckingBrowserTest,
    TuckOnOpenFilePicker) {
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    GTEST_SKIP() << "Window tucking requires global screen coordinates.";
  }
#endif
  LoadTabAndEnterPictureInPicture(browser());
  views::Widget* pip_widget = GetPipWidget();
  ASSERT_TRUE(pip_widget);
  CheckOriginSet(pip_widget);
  const gfx::Rect initial_bounds = pip_widget->GetWindowBoundsInScreen();
  // Initially it was not tucked
  EXPECT_FALSE(PictureInPictureWindowManager::GetInstance()
                   ->IsPictureInPictureForceTucked());

  base::test::TestFuture<base::OnceClosure> picker_shown;
  ui::SelectFileDialog::SetFactory(
      std::make_unique<TuckingTestSelectFileDialogFactory>(
          picker_shown.GetCallback()));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ExecJs(web_contents,
                     "window.filePickerPromise = window.showOpenFilePicker();"
                     "void 0;"));
  ASSERT_TRUE(picker_shown.Wait());
  EXPECT_TRUE(PictureInPictureWindowManager::GetInstance()
                  ->IsPictureInPictureForceTucked());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return pip_widget->GetWindowBoundsInScreen().x() != initial_bounds.x();
  }));
  picker_shown.Take().Run();
  auto result = EvalJs(web_contents, "window.filePickerPromise;");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;

  ui::SelectFileDialog::SetFactory(nullptr);

  // The pip window should be tucked once, and now it's back to non-tucked
  // state.
  EXPECT_FALSE(PictureInPictureWindowManager::GetInstance()
                   ->IsPictureInPictureForceTucked());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return pip_widget->GetWindowBoundsInScreen() == initial_bounds; }));
}

#if BUILDFLAG(IS_CHROMEOS)
class DocumentPictureInPicturePinnedWindowBrowserTest
    : public DocumentPictureInPictureWindowControllerBrowserTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 protected:
  bool trusted_pinned() const { return std::get<1>(GetParam()); }

  views::Widget* GetPipWidget() {
    content::WebContents* pip_web_contents =
        window_controller()->GetChildWebContents();
    CHECK(pip_web_contents);
    return views::Widget::GetWidgetForNativeWindow(
        pip_web_contents->GetTopLevelNativeWindow());
  }

  // DocumentPictureInPictureWindowControllerBrowserTest:
  bool UseStandaloneDocumentPip() const override {
    return std::get<0>(GetParam());
  }

  std::vector<std::pair<base::test::FeatureRef, bool>>
  GetAdditionalFeatureStates() const override {
    return {{ash::features::kPipAutoLayoutToggle, true}};
  }
};

IN_PROC_BROWSER_TEST_P(DocumentPictureInPicturePinnedWindowBrowserTest,
                       ExitsExistingPipAndAllowsOpeningFromPinnedWindow) {
  LoadTabAndEnterPictureInPicture(browser());
  views::Widget* pip_widget = GetPipWidget();
  ASSERT_NE(nullptr, pip_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(pip_widget);

  // Entering pinned or trusted-pinned mode closes the pre-existing Document
  // PiP window.
  aura::Window* browser_window = browser()->GetWindow()->GetNativeWindow();
  ash::PinWindow(browser_window, trusted_pinned());
  ASSERT_TRUE(ash::IsWindowPinned(browser_window));
  destroyed_waiter.Wait();
  EXPECT_EQ(nullptr, window_controller()->GetChildWebContents());

  // TODO(crbug.com/585621058): Opening Document PiP from a trusted-pinned
  // (locked-fullscreen) browser window is currently blocked by `NavigateImpl`
  // in `browser_navigator.cc` rejecting all `Navigate()` requests (including
  // `WindowOpenDisposition::kNewPictureInPicture`) while in locked fullscreen.
  if (trusted_pinned()) {
    return;
  }

  // The pinned window itself can still open Document PiP while pinned.
  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_NE(nullptr, active_web_contents);
  ASSERT_EQ(true, EvalJs(active_web_contents,
                         "createDocumentPipWindow({width: 500, height: 500})"));
  ASSERT_NE(nullptr, window_controller()->GetChildWebContents());
  views::Widget* new_pip_widget = GetPipWidget();
  ASSERT_NE(nullptr, new_pip_widget);
  EXPECT_TRUE(new_pip_widget->IsVisible());

  // Exiting pinned mode keeps the Document PiP window open.
  ash::UnpinWindow(browser_window);
  EXPECT_FALSE(ash::IsWindowPinned(browser_window));
  EXPECT_NE(nullptr, window_controller()->GetChildWebContents());
  EXPECT_TRUE(new_pip_widget->IsVisible());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DocumentPictureInPicturePinnedWindowBrowserTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const testing::TestParamInfo<std::tuple<bool, bool>>& info) {
      return base::StrCat(
          {std::get<0>(info.param) ? "Standalone" : "BrowserBacked", "_",
           std::get<1>(info.param) ? "TrustedPinned" : "Pinned"});
    });
#endif  // BUILDFLAG(IS_CHROMEOS)
