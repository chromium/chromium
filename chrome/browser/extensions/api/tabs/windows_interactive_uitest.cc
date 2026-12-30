// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/extensions/api/windows.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "apps/test/app_window_waiter.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/pattern.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/apps/platform_apps/app_browsertest_util.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/extensions/api/tabs/tabs_constants.h"
#include "chrome/browser/extensions/api/tabs/tabs_windows_api.h"
#include "chrome/browser/extensions/api/tabs/windows_api.h"
#include "chrome/browser/extensions/api/tabs/windows_event_router.h"
#include "chrome/browser/extensions/browser_extension_window_controller.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/test_standalone_window_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/extensions/extension_action_test_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/event_router.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/event_dispatcher.mojom.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace extensions {

namespace utils = api_test_utils;

using ExtensionWindowsTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(ExtensionWindowsTest, GetLastFocusedWindow) {
  // Create a new window which making it the "last focused" window.
  // Note that "last focused" means the "top" most window.
  BrowserWindowInterface* new_browser = CreateBrowser(GetProfile());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(new_browser));

  GURL url("about:blank");
  ASSERT_TRUE(AddTabAtIndexToBrowser(new_browser, 0, url,
                                     ui::PAGE_TRANSITION_LINK, true));

  int focused_window_id =
      extensions::ExtensionTabUtil::GetWindowId(new_browser);

  scoped_refptr<extensions::WindowsGetLastFocusedFunction> function =
      new extensions::WindowsGetLastFocusedFunction();
  scoped_refptr<const extensions::Extension> extension(
      extensions::ExtensionBuilder("Test").Build());
  function->set_extension(extension.get());
  base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          function.get(), "[]", new_browser->GetProfile()));

  // The id should always match the last focused window and does not depend
  // on what was passed to RunFunctionAndReturnSingleResult.
  EXPECT_EQ(focused_window_id, api_test_utils::GetInteger(result, "id"));
  EXPECT_FALSE(result.contains(ExtensionTabUtil::kTabsKey));

  function = new extensions::WindowsGetLastFocusedFunction();
  function->set_extension(extension.get());
  result = utils::ToDict(utils::RunFunctionAndReturnSingleResult(
      function.get(), "[{\"populate\": true}]", GetProfile()));

  // The id should always match the last focused window and does not depend
  // on what was passed to RunFunctionAndReturnSingleResult.
  EXPECT_EQ(focused_window_id, api_test_utils::GetInteger(result, "id"));
  // "populate" was enabled so tabs should be populated.
  api_test_utils::GetList(result, ExtensionTabUtil::kTabsKey);
}

using ExtensionWindowsApiTest = ExtensionApiTest;

#if BUILDFLAG(IS_LINUX)
#define MAYBE_CurrentWindow DISABLED_CurrentWindow
#else
#define MAYBE_CurrentWindow CurrentWindow
#endif

// Tests chrome.windows.create and chrome.windows.getCurrent.
// TODO(crbug.com/40636155): Expand the test to verify that setSelfAsOpener
// param is ignored from Service Worker extension scripts.
IN_PROC_BROWSER_TEST_F(ExtensionWindowsApiTest, MAYBE_CurrentWindow) {
  ASSERT_TRUE(RunExtensionTest("tabs/current_window")) << message_;
}

// Tests chrome.windows.getLastFocused.
IN_PROC_BROWSER_TEST_F(ExtensionWindowsApiTest, GetLastFocusedWindow) {
  ASSERT_TRUE(RunExtensionTest("tabs/last_focused_window")) << message_;
}

// TODO(http://crbug.com/41237209): The Linux window manager behaves
// differently, which complicates the test. A separate test should
// be written for it to avoid complicating this one.
#if !BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(ExtensionWindowsApiTest, WindowSetFocus) {
  ASSERT_TRUE(RunExtensionTest("window_update/set_focus")) << message_;
}
#endif

// TODO(llandwerlin): Activating a browser window and waiting for the
// action to happen requires views::Widget which is not available on
// MacOSX. Deactivate for now.
#if !BUILDFLAG(IS_MAC)
class ExtensionWindowLastFocusedTest : public PlatformAppBrowserTest {
 public:
  void SetUpOnMainThread() override;

  void ActivateBrowserWindow(BrowserWindowInterface* browser);

  BrowserWindowInterface* CreateBrowserWithEmptyTab(bool as_popup);

  int GetTabId(const base::DictValue& dict) const;

  std::optional<base::Value> RunFunction(ExtensionFunction* function,
                                         const std::string& params);

  const Extension* extension() { return extension_.get(); }

 private:
  // A helper class to wait for an views::Widget to become activated.
  class WidgetActivatedWaiter : public views::WidgetObserver {
   public:
    explicit WidgetActivatedWaiter(views::Widget* widget)
        : widget_(widget), waiting_(false) {
      widget_->AddObserver(this);
    }
    ~WidgetActivatedWaiter() override { widget_->RemoveObserver(this); }

    void ActivateAndWait() {
      widget_->Activate();
      if (!widget_->IsActive()) {
        waiting_ = true;
        base::RunLoop nested_run_loop(
            base::RunLoop::Type::kNestableTasksAllowed);
        quit_closure_ = nested_run_loop.QuitWhenIdleClosure();
        nested_run_loop.Run();
      }
    }

    // views::WidgetObserver:
    void OnWidgetActivationChanged(views::Widget* widget,
                                   bool active) override {
      if (widget_ == widget && waiting_) {
        waiting_ = false;
        std::move(quit_closure_).Run();
      }
    }

   private:
    raw_ptr<views::Widget> widget_;
    bool waiting_;
    base::RepeatingClosure quit_closure_;
  };

  scoped_refptr<const Extension> extension_;
};

void ExtensionWindowLastFocusedTest::SetUpOnMainThread() {
  PlatformAppBrowserTest::SetUpOnMainThread();
  extension_ = ExtensionBuilder("Test").Build();
}

void ExtensionWindowLastFocusedTest::ActivateBrowserWindow(
    BrowserWindowInterface* browser) {
  BrowserView* view = BrowserView::GetBrowserViewForBrowser(browser);
  EXPECT_NE(nullptr, view);
  views::Widget* widget = view->GetWidget();
  EXPECT_NE(nullptr, widget);
  WidgetActivatedWaiter waiter(widget);
  waiter.ActivateAndWait();
}

BrowserWindowInterface*
ExtensionWindowLastFocusedTest::CreateBrowserWithEmptyTab(bool as_popup) {
  BrowserWindowInterface* new_browser =
      as_popup ? CreateBrowserWindow(BrowserWindowCreateParams(
                     BrowserWindowInterface::TYPE_POPUP, GetProfile(),
                     /*from_user_gesture=*/true))
               : CreateBrowserWindowForTesting(BrowserWindowCreateParams(
                     GetProfile(), /*from_user_gesture=*/true));
  AddBlankTabAndShow(new_browser);
  return new_browser;
}

int ExtensionWindowLastFocusedTest::GetTabId(
    const base::DictValue& dict) const {
  const base::ListValue* tabs = dict.FindList(ExtensionTabUtil::kTabsKey);
  if (!tabs || tabs->empty()) {
    return -2;
  }
  const base::DictValue* tab_dict = (*tabs)[0].GetIfDict();
  if (!tab_dict) {
    return -2;
  }
  return tab_dict->FindInt(extension_misc::kId).value_or(-2);
}

std::optional<base::Value> ExtensionWindowLastFocusedTest::RunFunction(
    ExtensionFunction* function,
    const std::string& params) {
  function->set_extension(extension_.get());
  return utils::RunFunctionAndReturnSingleResult(function, params,
                                                 GetProfile());
}

IN_PROC_BROWSER_TEST_F(ExtensionWindowLastFocusedTest,
                       NoDevtoolsAndAppWindows) {
  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      browser()->tab_strip_model()->GetWebContentsAt(0), false /* is_docked */);
  {
    int devtools_window_id = ExtensionTabUtil::GetWindowId(
        DevToolsWindowTesting::Get(devtools)->browser());
    ActivateBrowserWindow(DevToolsWindowTesting::Get(devtools)->browser());

    scoped_refptr<WindowsGetLastFocusedFunction> function =
        new WindowsGetLastFocusedFunction();
    const base::DictValue result =
        utils::ToDict(RunFunction(function.get(), "[{\"populate\": true}]"));
    EXPECT_NE(devtools_window_id, api_test_utils::GetInteger(result, "id"));
  }

  AppWindow* app_window = CreateTestAppWindow(
      "{\"outerBounds\": "
      "{\"width\": 300, \"height\": 300,"
      " \"minWidth\": 200, \"minHeight\": 200,"
      " \"maxWidth\": 400, \"maxHeight\": 400}}");
  {
    apps::AppWindowWaiter waiter(AppWindowRegistry::Get(GetProfile()),
                                 app_window->extension_id());
    waiter.WaitForActivated();

    scoped_refptr<WindowsGetLastFocusedFunction> get_current_app_function =
        new WindowsGetLastFocusedFunction();
    const base::DictValue result = utils::ToDict(
        RunFunction(get_current_app_function.get(), "[{\"populate\": true}]"));
    int app_window_id = app_window->session_id().id();
    EXPECT_NE(app_window_id, api_test_utils::GetInteger(result, "id"));
  }

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
  CloseAppWindow(app_window);
}

IN_PROC_BROWSER_TEST_F(ExtensionWindowLastFocusedTest,
                       NoTabIdForDevToolsAndAppWindows) {
  BrowserWindowInterface* normal_browser = CreateBrowserWithEmptyTab(false);
  {
    ActivateBrowserWindow(normal_browser);

    scoped_refptr<WindowsGetLastFocusedFunction> function =
        new WindowsGetLastFocusedFunction();
    const base::DictValue result =
        utils::ToDict(RunFunction(function.get(), "[{\"populate\": true}]"));
    int normal_browser_window_id =
        ExtensionTabUtil::GetWindowId(normal_browser);
    EXPECT_EQ(normal_browser_window_id,
              api_test_utils::GetInteger(result, "id"));
    EXPECT_NE(-1, GetTabId(result));
    EXPECT_EQ("normal", api_test_utils::GetString(result, "type"));
  }

  BrowserWindowInterface* popup_browser = CreateBrowserWithEmptyTab(true);
  {
    ActivateBrowserWindow(popup_browser);

    scoped_refptr<WindowsGetLastFocusedFunction> function =
        new WindowsGetLastFocusedFunction();
    const base::DictValue result =
        utils::ToDict(RunFunction(function.get(), "[{\"populate\": true}]"));
    int popup_browser_window_id = ExtensionTabUtil::GetWindowId(popup_browser);
    EXPECT_EQ(popup_browser_window_id,
              api_test_utils::GetInteger(result, "id"));
    EXPECT_NE(-1, GetTabId(result));
    EXPECT_EQ("popup", api_test_utils::GetString(result, "type"));
  }

  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      browser()->tab_strip_model()->GetWebContentsAt(0), false /* is_docked */);
  {
    ActivateBrowserWindow(DevToolsWindowTesting::Get(devtools)->browser());

    scoped_refptr<WindowsGetLastFocusedFunction> function =
        new WindowsGetLastFocusedFunction();
    const base::DictValue result = utils::ToDict(RunFunction(
        function.get(),
        "[{\"populate\": true, \"windowTypes\": [ \"devtools\" ]}]"));
    int devtools_window_id = ExtensionTabUtil::GetWindowId(
        DevToolsWindowTesting::Get(devtools)->browser());
    EXPECT_EQ(devtools_window_id, api_test_utils::GetInteger(result, "id"));
    EXPECT_EQ(-1, GetTabId(result));
    EXPECT_EQ("devtools", api_test_utils::GetString(result, "type"));
  }

  AppWindow* app_window = CreateTestAppWindow(
      "{\"outerBounds\": "
      "{\"width\": 300, \"height\": 300,"
      " \"minWidth\": 200, \"minHeight\": 200,"
      " \"maxWidth\": 400, \"maxHeight\": 400}}");
  {
    apps::AppWindowWaiter waiter(AppWindowRegistry::Get(GetProfile()),
                                 app_window->extension_id());
    waiter.WaitForActivated();

    scoped_refptr<WindowsGetLastFocusedFunction> get_current_app_function =
        new WindowsGetLastFocusedFunction();
    get_current_app_function->set_extension(extension());
    EXPECT_EQ(tabs_constants::kNoLastFocusedWindowError,
              api_test_utils::RunFunctionAndReturnError(
                  get_current_app_function.get(),
                  "[{\"populate\": true, \"windowTypes\": [ \"app\" ]}]",
                  GetProfile()));
  }

  chrome::CloseWindow(normal_browser);
  chrome::CloseWindow(popup_browser);
  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
  CloseAppWindow(app_window);
}
#endif  // !BUILDFLAG(IS_MAC)

using WindowsApiInteractiveTest = ExtensionApiTest;

// Tests that a window created with `focused: false` does not cover the focused
// window. Regression test for https://crbug.com/40058935.
IN_PROC_BROWSER_TEST_F(WindowsApiInteractiveTest,
                       OpeningAnUnfocusedWindowDoesntCoverTheFocusedWindow) {
  ASSERT_TRUE(StartEmbeddedTestServer());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // Navigate to `url1` and ensure the browser is active.
  {
    ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url1));
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    browser()->GetWindow()->Activate();
    activation_waiter.WaitForActivation();
  }
  ASSERT_TRUE(browser()->GetWindow()->IsActive());

  // Create and load an extension that creates a new window with a tab at
  // `url2` with `focused: false` and waits for the tab to complete loading.
  static constexpr char kManifest[] =
      R"({
           "name": "Interactive Test",
           "manifest_version": 3,
           "version": "0.1",
           "background": { "service_worker": "background.js" },
           "permissions": ["tabs"]
         })";
  static constexpr char kBackgroundJs[] =
      R"(chrome.test.runTests([
           async function openUnfocusedWindow() {
             const url = '%s';
             const tabCreatedPromise = new Promise((resolve) => {
               chrome.tabs.onUpdated.addListener(
                   function listener(tabId, changeInfo, tab) {
                     if (changeInfo.status === 'complete' &&
                         tab.url === url) {
                       chrome.tabs.onUpdated.removeListener(listener);
                       resolve();
                     }
                   });
             });
             const win =
                 await chrome.windows.create({focused: false, url: url});
             chrome.test.assertFalse(win.focused);
             await tabCreatedPromise;
             chrome.test.succeed();
           },
         ]);)";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                     base::StringPrintf(kBackgroundJs, url2.spec().c_str()));

  ResultCatcher result_catcher;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  BrowserWindowInterface* const new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(extension);
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();

  // Now, verify the browsers. There should be exactly two browser windows (the
  // original and the one created by the extension).
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_NE(new_browser, browser());

  // The new browser should have a tab pointed to `url2`; we use this mostly as
  // validation that setup went according to plan.
  EXPECT_EQ(1, new_browser->GetTabStripModel()->count());
  EXPECT_EQ(url2, new_browser->GetTabStripModel()
                      ->GetActiveWebContents()
                      ->GetLastCommittedURL());

  bool check_window_active_state = true;
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    check_window_active_state = false;
  }
#endif

  // The new browser should be inactive, since it was created with
  // `focused: false`. The old browser should remain active.
  // This assertion fails on Wayland. This is possibly due to
  // https://crbug.com/40058249, where bubbles are drawn on the same window,
  // but that is yet to be confirmed.
  if (check_window_active_state) {
    EXPECT_FALSE(new_browser->GetWindow()->IsActive());
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  // The old browser (which retains focus) should be on top of the new browser.
  // This currently fails because WidgetTest::IsWindowStackedAbove() doesn't
  // work for different BrowserViews. While the functionality is currently
  // correct, this means we don't have a good regression test for it.
  // TODO(crbug.com/40058935): Fix this.
  // EXPECT_TRUE(views::test::WidgetTest::IsWindowStackedAbove(
  //     BrowserView::GetBrowserViewForBrowser(browser())->browser_widget(),
  //     BrowserView::GetBrowserViewForBrowser(new_browser)->browser_widget()));
}

// Test for crbug.com/405283740
// Verifies that an extension popup does not immediately close after calling
// chrome.windows.create with focus: false, allowing subsequent JS to run.
IN_PROC_BROWSER_TEST_F(WindowsApiInteractiveTest,
                       PopupDoesNotCloseOnUnfocusedWindowCreate) {
  ASSERT_TRUE(StartEmbeddedTestServer());

  static constexpr char kManifest[] =
      R"({
        "name": "Popup Window Create Test",
        "version": "1.0",
        "manifest_version": 3,
        "action": { "default_popup": "popup.html" },
        "permissions": ["tabs"]
      })";

  static constexpr char kPopupHtml[] =
      R"(
      <!DOCTYPE html>
      <html>
      <head>
        <script src="popup.js"></script>
      </head>
      <body>
        Creating window...
      </body>
      </html>
    )";

  // popup.js: Calls chrome.windows.create, then sends a message.
  // If the popup closes, the message won't be sent.
  static constexpr char kPopupJs[] =
      R"(
      // Use an async function to so that we can await the create call.
      async function createWindowAndSignal() {
        const win = await chrome.windows.create(
            { focused: false, url: 'about:blank' });
        chrome.test.assertEq(undefined, chrome.runtime.lastError);
        chrome.test.assertNe(null, win);
        // Crucial part: This message is sent *after* create call
        chrome.test.sendMessage('popup_still_open');
      }
      createWindowAndSignal();
   )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("popup.html"), kPopupHtml);
  test_dir.WriteFile(FILE_PATH_LITERAL("popup.js"), kPopupJs);

  // Load the extension
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Prepare to listen for the message from the popup
  ExtensionTestMessageListener listener("popup_still_open");

  // Create a BrowserActionTestUtil to trigger the popup.
  std::unique_ptr<ExtensionActionTestHelper> browser_action_test_util =
      ExtensionActionTestHelper::Create(browser());
  ASSERT_EQ(1, browser_action_test_util->NumberOfBrowserActions());
  browser_action_test_util->Press(extension->id());

  // Wait for the 'popup_still_open' message.
  // If the popup closed prematurely, this will time out or fail.
  ASSERT_TRUE(listener.WaitUntilSatisfied())
      << "Listener failed to hear from popup.";

  // Additional Verification.
  // We should have the original browser and the new one
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Check Z-Order.
  // Under the hood, the original browser was temporarily pinned to the front by
  // setting its z-order to kFloatingWindow. This checks that the original
  // browser's z-order is reset.
  EXPECT_EQ(ui::ZOrderLevel::kNormal, browser()->GetWindow()->GetZOrderLevel());
}

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
namespace {

// Registers a `windows.onFocusChanged` listener for `extension` and records the
// resolved window ID for each broadcast event in dispatch order.
class WindowFocusChangedObserver : public EventRouter::TestObserver {
 public:
  WindowFocusChangedObserver(EventRouter* event_router,
                             Profile* profile,
                             content::RenderProcessHost* process,
                             scoped_refptr<const Extension> extension)
      : event_router_(event_router),
        profile_(profile),
        process_(process),
        extension_(std::move(extension)) {
    event_router_->AddEventListenerForURL(
        api::windows::OnFocusChanged::kEventName, process_, extension_->url());
    observation_.Observe(event_router_);
  }

  ~WindowFocusChangedObserver() override {
    event_router_->RemoveEventListenerForURL(
        api::windows::OnFocusChanged::kEventName, process_, extension_->url());
  }

  void Clear() { window_ids_.clear(); }
  const std::vector<int>& window_ids() const { return window_ids_; }

  // EventRouter::TestObserver:
  void OnWillDispatchEvent(const Event& event) override {
    if (event.event_name != api::windows::OnFocusChanged::kEventName) {
      return;
    }
    std::optional<base::ListValue> args_out;
    mojom::EventFilteringInfoPtr event_filtering_info_out;
    if (!event.will_dispatch_callback.Run(
            profile_, mojom::ContextType::kPrivilegedExtension,
            extension_.get(), /*listener_filter=*/nullptr, args_out,
            event_filtering_info_out,
            /*dispatch_separate_event_out=*/nullptr) ||
        !args_out || args_out->empty()) {
      return;
    }
    if (std::optional<int> window_id = (*args_out)[0].GetIfInt()) {
      window_ids_.push_back(*window_id);
    }
  }
  void OnDidDispatchEventToProcess(const Event& event,
                                   int process_id) override {}

 private:
  raw_ptr<EventRouter> event_router_;
  raw_ptr<Profile> profile_;
  raw_ptr<content::RenderProcessHost> process_;
  scoped_refptr<const Extension> extension_;
  std::vector<int> window_ids_;
  base::ScopedObservation<EventRouter, EventRouter::TestObserver> observation_{
      this};
};

// Runs tasks already queued on the current sequence so any deferred
// `WindowsEventRouter` focus-loss task executes before negative assertions.
void FlushCurrentTaskRunner() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Activates `browser` and seeds `WindowsEventRouter` with it as the focused
// window. A `windows.onFocusChanged` listener must already be registered.
// Returns the widget for `browser`, or null on failure.
views::Widget* ActivateAndSeedFocusedBrowser(BrowserWindowInterface* browser) {
  // Adding the listener lazily initializes `TabsEventRouter`, which forwards
  // `GlobalBrowserCollection::OnBrowserActivated()` to `WindowsEventRouter`.
  TabsWindowsAPI* tabs_windows_api = TabsWindowsAPI::Get(browser->GetProfile());
  if (!tabs_windows_api->tabs_event_router()) {
    return nullptr;
  }

  views::Widget* widget =
      BrowserView::GetBrowserViewForBrowser(browser)->GetWidget();
  if (!widget) {
    return nullptr;
  }

  browser->GetWindow()->Activate();
  views::test::WaitForWidgetActive(widget, true);
  // Seed `WindowsEventRouter` in case `browser` was already active before
  // `TabsEventRouter` was created.
  tabs_windows_api->windows_event_router()->OnActiveWindowChanged(
      BrowserExtensionWindowController::From(browser));
  return widget;
}

}  // namespace

// Regression test for https://crbug.com/592702495.
// Verifies that `chrome.windows.onFocusChanged` does not emit a spurious
// WINDOW_ID_NONE when keyboard focus moves from the address bar into web
// contents, reliably fires when switching to and from a non-browser window
// (including on repeated switches while focus remains inside web contents), and
// keeps focus on the browser while a parented child widget is active.
IN_PROC_BROWSER_TEST_F(WindowsApiInteractiveTest,
                       OnFocusChangedWithWebContentsFocused) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            embedded_test_server()->GetURL("/title1.html")));

  WindowFocusChangedObserver observer(
      EventRouter::Get(GetProfile()), GetProfile(),
      GetActiveWebContents()->GetPrimaryMainFrame()->GetProcess(),
      ExtensionBuilder("WindowsFocusTest").Build());

  views::Widget* browser_widget = ActivateAndSeedFocusedBrowser(browser());
  ASSERT_TRUE(browser_widget);
  const int browser_window_id = ExtensionTabUtil::GetWindowId(browser());

  // Weston lacks xdg-activation, so Activate() cannot switch between two
  // already-shown windows; create and close a fresh non-browser window on
  // Wayland instead. Elsewhere (including X11/Openbox, where destroying the
  // focused window can briefly bounce activation back through WINDOW_ID_NONE),
  // keep a single window open and switch with Activate().
  bool close_other_to_return = false;
#if BUILDFLAG(IS_OZONE)
  close_other_to_return = ui::OzonePlatform::RunningOnWaylandForTest();
#endif

  struct OwnedWidget {
    std::unique_ptr<views::WidgetDelegate> delegate;
    std::unique_ptr<views::Widget> widget;
  };
  std::optional<OwnedWidget> other;
  auto activate_other_widget = [&]() {
    if (!other) {
      other = OwnedWidget{std::make_unique<views::WidgetDelegate>(),
                          std::make_unique<views::Widget>()};
      views::Widget::InitParams params(
          views::Widget::InitParams::CLIENT_OWNS_WIDGET,
          views::Widget::InitParams::TYPE_WINDOW);
      params.delegate = other->delegate.get();
      params.context = browser_widget->GetNativeWindow();
      params.bounds = gfx::Rect(50, 50, 200, 200);
      other->widget->Init(std::move(params));
      other->widget->Show();
    }
    other->widget->Activate();
  };

  content::RenderWidgetHostView* rwhv =
      GetActiveWebContents()->GetRenderWidgetHostView();
  ASSERT_TRUE(rwhv);

  // Move focus from the address bar into the page; the browser remains active,
  // so no WINDOW_ID_NONE should fire.
  chrome::FocusLocationBar(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !rwhv->HasFocus(); }));
  observer.Clear();

  GetActiveWebContents()->Focus();
  ASSERT_TRUE(base::test::RunUntil([&]() { return rwhv->HasFocus(); }));
  FlushCurrentTaskRunner();
  EXPECT_THAT(observer.window_ids(), testing::IsEmpty());

  // Repeatedly switch away to a non-browser window and back while keyboard
  // focus stays in the page.
  for (int i = 0; i < 2; ++i) {
    SCOPED_TRACE(i);
    observer.Clear();
    activate_other_widget();
    views::test::WaitForWidgetActive(browser_widget, false);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return observer.window_ids() ==
             std::vector<int>{extension_misc::kUnknownWindowId};
    })) << testing::PrintToString(observer.window_ids());

    observer.Clear();
    if (close_other_to_return) {
      other.reset();
    }
    // Only request activation if closing `other` did not already reactivate
    // `browser_widget` synchronously (calling Activate() on an already-active
    // DesktopNativeWidgetAura moves focus back to `content_window_`).
    if (!browser_widget->IsActive()) {
      browser()->GetWindow()->Activate();
    }
    views::test::WaitForWidgetActive(browser_widget, true);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return observer.window_ids() == std::vector<int>{browser_window_id};
    })) << testing::PrintToString(observer.window_ids());
    ASSERT_TRUE(base::test::RunUntil([&]() { return rwhv->HasFocus(); }));
  }

  // Activating a parented child widget bounces `browser_widget` through
  // tree-inactive and back in the same task, cancelling the deferred clear so
  // no WINDOW_ID_NONE is emitted.
  auto child_delegate = std::make_unique<views::WidgetDelegate>();
  auto child_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams child_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  child_params.delegate = child_delegate.get();
  child_params.parent = browser_widget->GetNativeView();
  child_params.bounds = gfx::Rect(100, 100, 200, 200);
  child_widget->Init(std::move(child_params));

  observer.Clear();
  child_widget->Show();
  child_widget->Activate();
  views::test::WaitForWidgetActive(child_widget.get(), true);
  ASSERT_TRUE(browser_widget->IsTreeActive());
  FlushCurrentTaskRunner();
  EXPECT_THAT(observer.window_ids(), testing::IsEmpty());

  // Moving activation from the child widget to an unrelated window clears focus
  // once the browser's widget tree becomes inactive.
  observer.Clear();
  activate_other_widget();
  views::test::WaitForWidgetActive(child_widget.get(), false);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !browser_widget->IsTreeActive(); }));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return observer.window_ids() ==
           std::vector<int>{extension_misc::kUnknownWindowId};
  })) << testing::PrintToString(observer.window_ids());
}

// Verifies that switching to a second browser window and closing it while its
// web contents are focused updates `chrome.windows.onFocusChanged`.
IN_PROC_BROWSER_TEST_F(WindowsApiInteractiveTest,
                       OnFocusChangedOnFocusedBrowserClosed) {
  WindowFocusChangedObserver observer(
      EventRouter::Get(GetProfile()), GetProfile(),
      GetActiveWebContents()->GetPrimaryMainFrame()->GetProcess(),
      ExtensionBuilder("WindowsFocusCloseTest").Build());

  views::Widget* browser_widget = ActivateAndSeedFocusedBrowser(browser());
  ASSERT_TRUE(browser_widget);
  const int browser_window_id = ExtensionTabUtil::GetWindowId(browser());

  observer.Clear();
  BrowserWindowInterface* second_browser = CreateBrowser(GetProfile());
  views::Widget* second_widget =
      BrowserView::GetBrowserViewForBrowser(second_browser)->GetWidget();
  ASSERT_TRUE(second_widget);
  const int second_window_id = ExtensionTabUtil::GetWindowId(second_browser);
  views::test::WaitForWidgetActive(second_widget, true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !observer.window_ids().empty() &&
           observer.window_ids().back() == second_window_id;
  })) << testing::PrintToString(observer.window_ids());
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  // Activation moves synchronously between windows, cancelling any pending
  // WINDOW_ID_NONE from the deactivated browser.
  EXPECT_THAT(observer.window_ids(), testing::ElementsAre(second_window_id));
#endif

  content::WebContents* second_contents =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(second_contents);
  second_contents->Focus();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return second_contents->GetRenderWidgetHostView()->HasFocus();
  }));

  observer.Clear();
  CloseBrowserSynchronously(second_browser);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    if (observer.window_ids().empty()) {
      return false;
    }
    return browser_widget->IsTreeActive()
               ? observer.window_ids().back() == browser_window_id
               : observer.window_ids().back() ==
                     extension_misc::kUnknownWindowId;
  })) << testing::PrintToString(observer.window_ids());
}

// Verifies that removing the focused window emits WINDOW_ID_NONE once pending
// tasks drain when no other window activates, and that synchronously activating
// another window cancels the pending WINDOW_ID_NONE. Kept in
// `interactive_ui_tests` because it runs the message loop and asserts exact
// event sequences without interference from concurrent browser activations.
IN_PROC_BROWSER_TEST_F(WindowsApiInteractiveTest,
                       OnFocusChangedWhenFocusedWindowRemoved) {
  WindowFocusChangedObserver observer(
      EventRouter::Get(GetProfile()), GetProfile(),
      GetActiveWebContents()->GetPrimaryMainFrame()->GetProcess(),
      ExtensionBuilder("WindowsFocusRemovalTest").Build());

  // Removing the focused window with no replacement emits WINDOW_ID_NONE.
  {
    const SessionID window_id_1 = SessionID::NewUnique();
    TestStandaloneWindowController controller_1(
        /*base_window=*/nullptr, GetProfile(), window_id_1,
        /*web_contents=*/nullptr);
    controller_1.NotifyWindowFocusChanged(/*has_focus=*/true);
    observer.Clear();
  }
  FlushCurrentTaskRunner();
  EXPECT_THAT(observer.window_ids(),
              testing::ElementsAre(extension_misc::kUnknownWindowId));

  // Removing the focused window followed synchronously by focusing another
  // window cancels the pending WINDOW_ID_NONE.
  const SessionID window_id_3 = SessionID::NewUnique();
  TestStandaloneWindowController controller_3(
      /*base_window=*/nullptr, GetProfile(), window_id_3,
      /*web_contents=*/nullptr);
  {
    const SessionID window_id_2 = SessionID::NewUnique();
    TestStandaloneWindowController controller_2(
        /*base_window=*/nullptr, GetProfile(), window_id_2,
        /*web_contents=*/nullptr);
    controller_2.NotifyWindowFocusChanged(/*has_focus=*/true);
    observer.Clear();
  }
  controller_3.NotifyWindowFocusChanged(/*has_focus=*/true);
  FlushCurrentTaskRunner();
  EXPECT_THAT(observer.window_ids(), testing::ElementsAre(window_id_3.id()));

  // Removing an unfocused window does not emit WINDOW_ID_NONE.
  observer.Clear();
  {
    TestStandaloneWindowController unfocused_controller(
        /*base_window=*/nullptr, GetProfile(), SessionID::NewUnique(),
        /*web_contents=*/nullptr);
  }
  FlushCurrentTaskRunner();
  EXPECT_THAT(observer.window_ids(), testing::IsEmpty());
}
#endif  // defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)

}  // namespace extensions
