// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/custom_handlers/protocol_handler_registry.h"

#include <memory>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/custom_handlers/chrome_protocol_handler_registry_delegate.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"
#include "chrome/browser/ui/content_settings/fake_owner.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/custom_handlers/protocol_handler.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/url_util.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/test/base/launchservices_utils_mac.h"
#endif

using content::WebContents;
using custom_handlers::ProtocolHandler;
using custom_handlers::ProtocolHandlerRegistry;

namespace {

// Test delegate that disables OS-level registration. The real delegate calls
// `shell_integration::DefaultSchemeClientWorker::StartSetAsDefault`, which on
// Mac fails because the test app_bundle is not valid; the failure callback
// then deletes the handler when `ShouldRemoveHandlersNotInOS()` is true. We
// avoid the round-trip entirely so tests behave the same on every platform.
// This also avoids the issues in Windows 7 when trying to perform the OS
// registration, which causes DCHECKs when running as admin.
class TestProtocolHandlerRegistryDelegate
    : public ChromeProtocolHandlerRegistryDelegate {
  void RegisterWithOSAsDefaultClient(const std::string& protocol,
                                     DefaultClientCallback callback) override {}
  bool ShouldRemoveHandlersNotInOS() override { return false; }
};

class ProtocolHandlerChangeWaiter : public ProtocolHandlerRegistry::Observer {
 public:
  explicit ProtocolHandlerChangeWaiter(ProtocolHandlerRegistry* registry) {
    registry_observation_.Observe(registry);
  }
  ProtocolHandlerChangeWaiter(const ProtocolHandlerChangeWaiter&) = delete;
  ProtocolHandlerChangeWaiter& operator=(const ProtocolHandlerChangeWaiter&) =
      delete;
  ~ProtocolHandlerChangeWaiter() override = default;

  void Wait() { run_loop_.Run(); }
  // ProtocolHandlerRegistry::Observer:
  void OnProtocolHandlerRegistryChanged() override { run_loop_.Quit(); }

 private:
  base::ScopedObservation<custom_handlers::ProtocolHandlerRegistry,
                          custom_handlers::ProtocolHandlerRegistry::Observer>
      registry_observation_{this};
  base::RunLoop run_loop_;
};

class DetachFrameOnFullscreenExitDelegate
    : public content::WebContentsDelegate {
 public:
  DetachFrameOnFullscreenExitDelegate(
      content::WebContentsDelegate* original_delegate,
      content::WebContents* target_contents)
      : original_delegate_(original_delegate),
        target_contents_(target_contents) {}

  void ExitFullscreenModeForTab(content::WebContents* web_contents) override {
    if (target_contents_) {
      EXPECT_TRUE(content::ExecJs(
          target_contents_, "document.querySelector('iframe').remove();"));
      target_contents_ = nullptr;
    }
    if (original_delegate_) {
      original_delegate_->ExitFullscreenModeForTab(web_contents);
    }
  }

  content::FullscreenState GetFullscreenState(
      const content::WebContents* web_contents) const override {
    content::FullscreenState state;
    state.target_mode = content::FullscreenMode::kContent;
    return state;
  }

  bool IsFullscreenForTabOrPending(
      const content::WebContents* web_contents) override {
    return true;
  }

 private:
  raw_ptr<content::WebContentsDelegate> original_delegate_;
  raw_ptr<content::WebContents, DisableDanglingPtrDetection> target_contents_;
};

}  // namespace

class ChromeRegisterProtocolHandlerBrowserTest : public InProcessBrowserTest {
 public:
  ChromeRegisterProtocolHandlerBrowserTest() = default;

  void SetUpOnMainThread() override {
#if BUILDFLAG(IS_MAC)
    ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif

    // We might define browser tests for other embedders, so the test's data
    // files will be shared via //componennts
    embedded_test_server()->ServeFilesFromSourceDirectory(
        "components/test/data/custom_handlers/");

    GetRegistry()->SetDelegateForTesting(
        std::make_unique<TestProtocolHandlerRegistryDelegate>());
  }

  TestRenderViewContextMenu* CreateContextMenu(GURL url) {
    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kNone;
    params.link_url = url;
    params.unfiltered_link_url = url;
    WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.page_url =
        web_contents->GetController().GetLastCommittedEntry()->GetURL();
#if BUILDFLAG(IS_MAC)
    params.writing_direction_default = 0;
    params.writing_direction_left_to_right = 0;
    params.writing_direction_right_to_left = 0;
#endif  // BUILDFLAG(IS_MAC)
    TestRenderViewContextMenu* menu =
        new TestRenderViewContextMenu(*browser()
                                           ->tab_strip_model()
                                           ->GetActiveWebContents()
                                           ->GetPrimaryMainFrame(),
                                      params);
    menu->Init();
    return menu;
  }

  ProtocolHandlerRegistry* GetRegistry(Profile* profile = nullptr) {
    if (!profile) {
      profile = browser()->GetProfile();
    }
    return ProtocolHandlerRegistryFactory::GetForBrowserContext(profile);
  }

  void AddProtocolHandler(const std::string& protocol,
                          const GURL& url,
                          Profile* profile = nullptr) {
    ProtocolHandler handler =
        ProtocolHandler::CreateProtocolHandler(protocol, url);
    ProtocolHandlerRegistry* registry = GetRegistry(profile);
    registry->OnAcceptRegisterProtocolHandler(handler);
    ASSERT_TRUE(registry->IsHandledProtocol(protocol));
  }

  void RemoveProtocolHandler(const std::string& protocol, const GURL& url) {
    ProtocolHandler handler =
        ProtocolHandler::CreateProtocolHandler(protocol, url);
    ProtocolHandlerRegistry* registry = GetRegistry();
    registry->RemoveHandler(handler);
    ASSERT_FALSE(registry->IsHandledProtocol(protocol));
  }

};

IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       ContextMenuEntryAppearsForHandledUrls) {
  std::unique_ptr<TestRenderViewContextMenu> menu(
      CreateContextMenu(GURL("https://www.google.com/")));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKWITH));

  AddProtocolHandler(std::string("web+search"),
                     GURL("https://www.google.com/%s"));
  GURL url("web+search:testing");
  ProtocolHandlerRegistry* registry = GetRegistry();
  ASSERT_EQ(1u, registry->GetHandlersFor(url.GetScheme()).size());
  menu.reset(CreateContextMenu(url));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKWITH));
}

IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       UnregisterProtocolHandler) {
  std::unique_ptr<TestRenderViewContextMenu> menu(
      CreateContextMenu(GURL("https://www.google.com/")));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKWITH));

  AddProtocolHandler(std::string("web+search"),
                     GURL("https://www.google.com/%s"));
  GURL url("web+search:testing");
  ProtocolHandlerRegistry* registry = GetRegistry();
  ASSERT_EQ(1u, registry->GetHandlersFor(url.GetScheme()).size());
  menu.reset(CreateContextMenu(url));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKWITH));
  RemoveProtocolHandler(std::string("web+search"),
                        GURL("https://www.google.com/%s"));
  ASSERT_EQ(0u, registry->GetHandlersFor(url.GetScheme()).size());
  menu.reset(CreateContextMenu(url));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKWITH));
}

// A site whose handler the user refused can't take the refusal back by
// unregistering the handler: it would then be allowed to ask again.
IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       UnregisterRequestDoesNotLiftBlock) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  permissions::PermissionRequestManager::FromWebContents(web_contents)
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::DENY_ALL);
  ProtocolHandlerRegistry* registry = GetRegistry();
  ProtocolHandler handler = ProtocolHandler::CreateProtocolHandler(
      "web+search", embedded_test_server()->GetURL("/test.html?%s"));

  // The user refuses the site's request.
  {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "navigator.registerProtocolHandler('web+search', 'test.html?%s');"));
    waiter.Wait();
  }
  ASSERT_TRUE(registry->IsIgnored(handler));

  // The site asks to unregister the handler, and to register a second one
  // that the user refuses too. That refusal must be the first registry change;
  // see the comment in ExtensionCannotUnregisterWebHandler.
  {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "navigator.unregisterProtocolHandler('web+search', 'test.html?%s');",
        content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "navigator.registerProtocolHandler('web+barrier', 'test.html?%s');"));
    waiter.Wait();
  }

  EXPECT_TRUE(registry->IsIgnored(handler));
  EXPECT_TRUE(registry->IsNoOpRegisterHandlerRequest(handler));
}

IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       CustomHandler) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL handler_url = embedded_test_server()->GetURL("/custom_handler.html");
  AddProtocolHandler("news", handler_url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("news:test")));

  ASSERT_EQ(handler_url, browser()
                             ->tab_strip_model()
                             ->GetActiveWebContents()
                             ->GetLastCommittedURL());

  // Also check redirects.
  GURL redirect_url =
      embedded_test_server()->GetURL("/server-redirect?news:test");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), redirect_url));

  ASSERT_EQ(handler_url, browser()
                             ->tab_strip_model()
                             ->GetActiveWebContents()
                             ->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       IgnoreRequestWithoutUserGesture) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents);

  // Ensure the registry is currently empty.
  GURL url("web+search:testing");
  ProtocolHandlerRegistry* registry = GetRegistry();
  ASSERT_EQ(0u, registry->GetHandlersFor(url.GetScheme()).size());

  // Ensure there is no registration pending.
  ASSERT_TRUE(content_settings->pending_protocol_handler().IsEmpty());

  // Attempt to add an entry.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "navigator.registerProtocolHandler('web+"
                              "search', 'test.html?%s', 'test');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // Verify the registration is ignored if no user gesture involved.
  ASSERT_EQ(0u, registry->GetHandlersFor(url.GetScheme()).size());

  // Verify the handler registration is pending.
  ASSERT_TRUE(content_settings->pending_protocol_handler().IsValid());
}

// A registration made without a user gesture is parked on the page as a
// pending handler. Removing the scheme's default handler while that request is
// still pending must survive the user disposing of the bubble: neither denying
// the request nor dismissing the bubble may bring the removed handler back.
IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       DenyingPendingRegistrationDoesNotRestoreRemovedHandler) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  // The accepted handler is registered from a different origin than the page
  // below, so the page's registration is not silently replaced.
  const std::string protocol = "web+search";
  AddProtocolHandler(protocol, GURL("https://accepted.example/?q=%s"));

  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents);

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "navigator.registerProtocolHandler('web+"
                              "search', 'test.html?%s', 'test');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(content_settings->pending_protocol_handler().IsValid());

  // The user removes the accepted handler while the request is pending.
  ProtocolHandlerRegistry* registry = GetRegistry();
  registry->RemoveDefaultHandler(protocol);
  ASSERT_FALSE(registry->IsHandledProtocol(protocol));

  // The user denies the pending registration in the bubble.
  ContentSettingRPHBubbleModel bubble_model(
      nullptr, web_contents->GetPrimaryPage(), registry);
  std::unique_ptr<FakeOwner> owner = FakeOwner::Create(bubble_model, 0);
  // "1" is the "Deny" radio button.
  owner->SetSelectedRadioOptionAndCommit(1);

  const ProtocolHandler& handler = registry->GetHandlerFor(protocol);
  EXPECT_TRUE(handler.IsEmpty()) << "handler left behind: " << handler.url();
  EXPECT_FALSE(registry->IsHandledProtocol(protocol));
}

IN_PROC_BROWSER_TEST_F(
    ChromeRegisterProtocolHandlerBrowserTest,
    DismissingPendingRegistrationDoesNotRestoreRemovedHandler) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  const std::string protocol = "web+search";
  AddProtocolHandler(protocol, GURL("https://accepted.example/?q=%s"));

  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents);

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "navigator.registerProtocolHandler('web+"
                              "search', 'test.html?%s', 'test');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(content_settings->pending_protocol_handler().IsValid());

  ProtocolHandlerRegistry* registry = GetRegistry();
  registry->RemoveDefaultHandler(protocol);
  ASSERT_FALSE(registry->IsHandledProtocol(protocol));

  // Dismissing the bubble commits its default radio button, as
  // ContentSettingBubbleContents::WindowClosing() does.
  ContentSettingRPHBubbleModel bubble_model(
      nullptr, web_contents->GetPrimaryPage(), registry);
  std::unique_ptr<FakeOwner> owner = FakeOwner::Create(
      bubble_model, bubble_model.bubble_content().radio_group.default_item);
  bubble_model.CommitChanges();

  const ProtocolHandler& handler = registry->GetHandlerFor(protocol);
  EXPECT_TRUE(handler.IsEmpty()) << "handler left behind: " << handler.url();
  EXPECT_FALSE(registry->IsHandledProtocol(protocol));
}

// A registration made without a user gesture must not replace a handler, not
// even the page's own: it waits for the user's decision in the bubble.
IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       UngesturedSameOriginRegistrationIsPending) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  const std::string protocol = "web+search";
  const GURL old_handler_url = embedded_test_server()->GetURL("/old.html?%s");
  AddProtocolHandler(protocol, old_handler_url);

  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents);

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "navigator.registerProtocolHandler('web+"
                              "search', 'test.html?%s', 'test');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  ProtocolHandlerRegistry* registry = GetRegistry();
  EXPECT_EQ(1u, registry->GetHandlersFor(protocol).size());
  EXPECT_EQ(old_handler_url, registry->GetHandlerFor(protocol).url());
  EXPECT_EQ(embedded_test_server()->GetURL("/test.html?%s"),
            content_settings->pending_protocol_handler().url());
}

// A request with a user gesture supersedes the one an earlier request without a
// gesture left pending, also when it ends in a silent replacement: otherwise
// the bubble would keep offering a handler that is already registered, and
// dismissing it, which commits "Deny", would remove that handler.
IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       GesturedReplacementClearsPendingRegistration) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  const std::string protocol = "web+search";
  AddProtocolHandler(protocol, embedded_test_server()->GetURL("/old.html?%s"));

  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* content_settings =
      PageSpecificContentSettingsDelegate::FromWebContents(web_contents);
  const GURL new_handler_url = embedded_test_server()->GetURL("/test.html?%s");

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "navigator.registerProtocolHandler('web+"
                              "search', 'test.html?%s', 'test');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_EQ(new_handler_url,
            content_settings->pending_protocol_handler().url());

  ASSERT_TRUE(content::ExecJs(web_contents,
                              "navigator.registerProtocolHandler('web+"
                              "search', 'test.html?%s', 'test');"));

  ProtocolHandlerRegistry* registry = GetRegistry();
  EXPECT_EQ(1u, registry->GetHandlersFor(protocol).size());
  EXPECT_EQ(new_handler_url, registry->GetHandlerFor(protocol).url());
  EXPECT_TRUE(content_settings->pending_protocol_handler().IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerBrowserTest,
                       RegisterProtocolHandlerFrameDetachOnFullscreenExit) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* opener_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  opener_contents->GetDelegate()->EnterFullscreenModeForTab(
      opener_contents->GetPrimaryMainFrame(), {});
  ui_test_utils::FullscreenWaiter(browser(), {.tab_fullscreen = true}).Wait();
  EXPECT_TRUE(opener_contents->IsFullscreen());

  content::WebContentsAddedObserver new_tab_observer;
  ASSERT_TRUE(content::ExecJs(opener_contents, "window.open('about:blank')"));
  content::WebContents* popup_contents = new_tab_observer.GetWebContents();
  ASSERT_TRUE(popup_contents);

  EXPECT_EQ(opener_contents,
            popup_contents->GetFirstWebContentsInLiveOriginalOpenerChain());

  EXPECT_TRUE(content::ExecJs(popup_contents, R"(
    new Promise(resolve => {
      let iframe = document.createElement('iframe');
      iframe.src = 'about:blank';
      iframe.onload = resolve;
      document.body.appendChild(iframe);
    });
  )"));

  content::RenderFrameHost* child_rfh =
      content::ChildFrameAt(popup_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  content::WeakDocumentPtr weak_child_rfh = child_rfh->GetWeakDocumentPtr();

  content::WebContentsDelegate* original_delegate =
      opener_contents->GetDelegate();
  DetachFrameOnFullscreenExitDelegate intercepting_delegate(original_delegate,
                                                            popup_contents);
  opener_contents->SetDelegate(&intercepting_delegate);

  GURL handler_url = embedded_test_server()->GetURL("/custom_handler.html?%s");
  popup_contents->GetDelegate()->RegisterProtocolHandler(
      child_rfh, "web+test", handler_url, /*user_gesture=*/true);

  EXPECT_EQ(weak_child_rfh.AsRenderFrameHostIfValid(), nullptr);

  opener_contents->SetDelegate(original_delegate);
}

class RegisterProtocolHandlerExtensionBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  void SetUpOnMainThread() override {
    extensions::ExtensionBrowserTest::SetUpOnMainThread();

    // Disable OS-level registration, as
    // ChromeRegisterProtocolHandlerBrowserTest does; see
    // TestProtocolHandlerRegistryDelegate above. Without it these tests do a
    // real OS round trip for every default they register, and its asynchronous
    // reply clears the default handler again on the platforms where
    // ShouldRemoveHandlersNotInOS() is true.
    ProtocolHandlerRegistryFactory::GetForBrowserContext(
        browser()->GetProfile())
        ->SetDelegateForTesting(
            std::make_unique<TestProtocolHandlerRegistryDelegate>());
  }
};

// A handler registered from a privileged extension page via
// navigator.registerProtocolHandler must be associated with the registering
// extension and removed when that extension is uninstalled.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       HandlerRemovedOnExtensionUninstall) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif
  permissions::PermissionRequestManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);
  const std::string extension_id = extension->id();

  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Register a handler from the extension page via the JS API. The waiter must
  // only cover the registration; see the comment in
  // JsHandlerDoesNotOverrideNonExtensionDefault.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome-extension://" + extension_id + "/test.html")));
  {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        browser()->tab_strip_model()->GetActiveWebContents(),
        "navigator.registerProtocolHandler('geo', 'test.html?%s', 'test');"));
    waiter.Wait();
  }
  ASSERT_TRUE(registry->IsHandledProtocol("geo"));

  // The handler must be associated with the registering extension so that it
  // is visible to extension cleanup.
  ProtocolHandlerRegistry::ProtocolHandlerList extension_handlers =
      registry->GetExtensionProtocolHandlers(extension_id);
  ASSERT_EQ(1u, extension_handlers.size());
  EXPECT_EQ("geo", extension_handlers[0].protocol());

  // Uninstalling the extension must remove the handler it registered.
  UninstallExtension(extension_id);
  EXPECT_FALSE(registry->IsHandledProtocol("geo"));
  EXPECT_TRUE(registry->GetExtensionProtocolHandlers().empty());
}

// An extension may register a handler URL inside its own origin, but must not
// be able to register a handler URL that belongs to a different extension.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       CrossExtensionHandlerURLRejected) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif

  const extensions::Extension* requesting_extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, requesting_extension);
  const extensions::Extension* other_extension =
      LoadExtension(test_data_dir_.AppendASCII("simple_with_file"));
  ASSERT_NE(nullptr, other_extension);
  EXPECT_NE(requesting_extension->id(), other_extension->id());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), requesting_extension->GetResourceURL("test.html")));
  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());
  registry->SetRphRegistrationMode(
      custom_handlers::RphRegistrationMode::kAutoAccept);

  // A handler URL in a different extension's origin must be rejected.
  std::string other_extension_handler_url =
      other_extension->GetResourceURL("file.html").spec() + "?q=%s";
  EXPECT_THAT(
      content::EvalJs(
          web_contents,
          content::JsReplace("navigator.registerProtocolHandler('mailto', $1)",
                             other_extension_handler_url)),
      content::EvalJsResult::ErrorIs(testing::HasSubstr("SecurityError")));

  // A handler URL in the requesting extension's own origin is still accepted.
  EXPECT_TRUE(content::ExecJs(
      web_contents,
      "navigator.registerProtocolHandler('mailto', 'test.html?%s')"));
}

class PermissionPromptWaiter
    : public permissions::PermissionRequestManager::Observer {
 public:
  explicit PermissionPromptWaiter(
      permissions::PermissionRequestManager* manager)
      : manager_(manager) {
    observation_.Observe(manager);
  }
  ~PermissionPromptWaiter() override = default;

  void Wait() {
    if (prompt_added_) {
      return;
    }
    run_loop_.Run();
  }

  void OnPromptAdded() override {
    prompt_added_ = true;
    run_loop_.Quit();
  }

 private:
  raw_ptr<permissions::PermissionRequestManager> manager_;
  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      observation_{this};
  base::RunLoop run_loop_;
  bool prompt_added_ = false;
};

// Asks the page in `web_contents` to register `handler_url` for `protocol`,
// then waits until a permission prompt is showing.
void RegisterAndWaitForPrompt(WebContents* web_contents,
                              permissions::PermissionRequestManager* manager,
                              const std::string& protocol,
                              const std::string& handler_url) {
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      content::JsReplace("navigator.registerProtocolHandler($1, $2);", protocol,
                         handler_url)));
  // Requests() lists only the requests of the prompt being shown. It can be
  // empty for a moment, because the manager shows prompts from a posted task:
  // - The first request's prompt is not shown yet.
  // - A new request that is not a duplicate of the prompt being shown may
  //   replace that prompt. The old request goes back in the queue.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !manager->Requests().empty();
  })) << "No permission prompt was shown";
}

// Verify that when an extension registers a custom protocol handler pointing
// to a cross-origin HTTP(S) URL as a new registration, the permission prompt UI
// attributes the request to the extension's own origin and displays the target
// host in the prompt phrasing.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       PromptUI_NewHandler) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), extension->GetResourceURL("test.html")));
  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  permissions::PermissionRequestManager* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_NE(nullptr, permission_request_manager);

  PermissionPromptWaiter waiter(permission_request_manager);

  // Do not set auto-accept mode so that the request is displayed in the UI.
  EXPECT_TRUE(
      content::ExecJs(web_contents,
                      "navigator.registerProtocolHandler('geo', "
                      "'https://example.com/handler?q=%s', 'Geo Handler');"));

  waiter.Wait();
  ASSERT_EQ(1u, permission_request_manager->Requests().size());
  EXPECT_EQ(extension->origin().GetURL(),
            permission_request_manager->Requests()[0]->requesting_origin());
  EXPECT_EQ(
      u"Open geo links through example.com",
      permission_request_manager->Requests()[0]->GetMessageTextFragment());

  test::PermissionRequestManagerTestApi test_api(permission_request_manager);
  views::Widget* prompt_window = test_api.GetPromptWindow();
  ASSERT_TRUE(prompt_window);
  EXPECT_TRUE(prompt_window->IsVisible());
  EXPECT_THAT(base::UTF16ToUTF8(
                  prompt_window->widget_delegate()->GetAccessibleWindowTitle()),
              testing::HasSubstr("Open geo links through example.com"));
}

// Verify that when an extension registers a custom protocol handler pointing
// to a cross-origin HTTP(S) URL that replaces an existing handler, the
// permission prompt UI attributes the request to the extension's own origin and
// displays both the target host and the old handler host in the prompt
// phrasing.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       PromptUI_ReplaceHandler) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif

  // Pre-register an existing handler for geo.
  custom_handlers::ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());
  custom_handlers::ProtocolHandler old_handler =
      custom_handlers::ProtocolHandler::CreateProtocolHandler(
          "geo", GURL("https://old.com/handler?q=%s"));
  registry->OnAcceptRegisterProtocolHandler(old_handler);

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), extension->GetResourceURL("test.html")));
  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  permissions::PermissionRequestManager* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_NE(nullptr, permission_request_manager);

  PermissionPromptWaiter waiter(permission_request_manager);

  // Do not set auto-accept mode so that the request is displayed in the UI.
  EXPECT_TRUE(
      content::ExecJs(web_contents,
                      "navigator.registerProtocolHandler('geo', "
                      "'https://example.com/handler?q=%s', 'Geo Handler');"));

  waiter.Wait();
  ASSERT_EQ(1u, permission_request_manager->Requests().size());
  EXPECT_EQ(extension->origin().GetURL(),
            permission_request_manager->Requests()[0]->requesting_origin());
  EXPECT_EQ(
      u"Open geo links through example.com instead of old.com",
      permission_request_manager->Requests()[0]->GetMessageTextFragment());

  test::PermissionRequestManagerTestApi test_api(permission_request_manager);
  views::Widget* prompt_window = test_api.GetPromptWindow();
  ASSERT_TRUE(prompt_window);
  EXPECT_TRUE(prompt_window->IsVisible());
  EXPECT_THAT(base::UTF16ToUTF8(
                  prompt_window->widget_delegate()->GetAccessibleWindowTitle()),
              testing::HasSubstr(
                  "Open geo links through example.com instead of old.com"));
}

// The same handler can be requested from two tabs before the user answers,
// and each tab then shows its own prompt. Closing one tab cancels its prompt,
// which is recorded as a refusal of the handler. Accepting the other prompt
// afterwards must leave the handler registered only, so that it is removed
// when the extension is uninstalled.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       HandlerAcceptedAfterCancelledPromptRemovedOnUninstall) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);
  const std::string extension_id = extension->id();
  const GURL page_url = extension->GetResourceURL("test.html");
  const std::string kHandlerUrl("https://other.example/handler?q=%s");

  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());
  ProtocolHandler handler = ProtocolHandler::CreateExtensionProtocolHandler(
      "geo", GURL(kHandlerUrl), extension_id);

  // The first tab asks and is left unanswered.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  WebContents* first_tab = browser()->tab_strip_model()->GetActiveWebContents();
  RegisterAndWaitForPrompt(
      first_tab,
      permissions::PermissionRequestManager::FromWebContents(first_tab), "geo",
      kHandlerUrl);

  // The second tab asks for the same handler.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), page_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  WebContents* second_tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(first_tab, second_tab);
  permissions::PermissionRequestManager* second_manager =
      permissions::PermissionRequestManager::FromWebContents(second_tab);
  RegisterAndWaitForPrompt(second_tab, second_manager, "geo", kHandlerUrl);
  ASSERT_FALSE(registry->IsIgnored(handler));

  // Closing the first tab cancels its prompt.
  browser()->tab_strip_model()->CloseWebContents(first_tab,
                                                 TabCloseTypes::CLOSE_NONE);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return registry->IsIgnored(handler);
  })) << "The cancelled prompt was not recorded as a refusal";
  ASSERT_FALSE(registry->IsHandledProtocol("geo"));

  // The user accepts the prompt that is still showing.
  ASSERT_EQ(1u, second_manager->Requests().size());
  second_manager->Accept(/*prompt_options=*/std::monostate());
  EXPECT_TRUE(registry->IsDefault(handler));
  EXPECT_FALSE(registry->IsIgnored(handler));
  ASSERT_EQ(1u, registry->GetExtensionProtocolHandlers(extension_id).size());

  UninstallExtension(extension_id);
  EXPECT_FALSE(registry->IsHandledProtocol("geo"));
  EXPECT_TRUE(registry->GetExtensionProtocolHandlers().empty());
}

// Two handlers an extension page asks to register for the same scheme, and
// whether they are different handlers that each need their own prompt.
struct HandlerPair {
  const char* name;
  // Resolved against the extension page's URL.
  const char* first_url;
  const char* second_url;
  bool expect_separate_prompts;
};

// The permission request manager merges duplicate requests into one prompt,
// and the decision on that prompt applies to every merged request. Only
// requests for the same handler may be merged. Different handlers must each
// get their own prompt, whether they are on the page's origin or, as
// extensions may register, on other origins.
class RegisterProtocolHandlerSameSchemeBrowserTest
    : public RegisterProtocolHandlerExtensionBrowserTest,
      public testing::WithParamInterface<HandlerPair> {};

IN_PROC_BROWSER_TEST_P(RegisterProtocolHandlerSameSchemeBrowserTest,
                       OnePromptPerHandler) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);
  const GURL page_url = extension->GetResourceURL("test.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  permissions::PermissionRequestManager* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_NE(nullptr, permission_request_manager);
  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());

  const std::string protocol = "geo";
  const ProtocolHandler first = ProtocolHandler::CreateProtocolHandler(
      protocol, page_url.Resolve(GetParam().first_url));
  const ProtocolHandler second = ProtocolHandler::CreateProtocolHandler(
      protocol, page_url.Resolve(GetParam().second_url));

  ASSERT_NO_FATAL_FAILURE(
      RegisterAndWaitForPrompt(web_contents, permission_request_manager,
                               protocol, GetParam().first_url));
  ASSERT_NO_FATAL_FAILURE(
      RegisterAndWaitForPrompt(web_contents, permission_request_manager,
                               protocol, GetParam().second_url));
  // `Requests()` holds only the prompt being shown, which covers a single
  // handler.
  ASSERT_EQ(1u, permission_request_manager->Requests().size());
  // A duplicate is merged into the prompt being shown. A different handler
  // waits in the queue for a prompt of its own.
  ASSERT_EQ(GetParam().expect_separate_prompts,
            permission_request_manager->has_pending_requests());

  // Accept whichever request is being shown: exactly that handler must be
  // registered.
  PermissionPromptWaiter next_prompt_waiter(permission_request_manager);
  permission_request_manager->Accept(/*prompt_options=*/std::monostate());
  ASSERT_EQ(1u, registry->GetHandlersFor(protocol).size())
      << "Accepting one prompt registered both handlers";
  const ProtocolHandler accepted = registry->GetHandlerFor(protocol);
  const bool first_accepted = accepted.IsEquivalent(first);
  ASSERT_TRUE(first_accepted || accepted.IsEquivalent(second));

  if (!GetParam().expect_separate_prompts) {
    // Nothing was queued, so no other prompt can follow.
    return;
  }

  // The other handler is then prompted for on its own, and denying it leaves
  // the accepted handler as the only, default one.
  const ProtocolHandler& other = first_accepted ? second : first;
  EXPECT_FALSE(registry->IsIgnored(other));
  next_prompt_waiter.Wait();
  ASSERT_EQ(1u, permission_request_manager->Requests().size());
  permission_request_manager->Deny(/*prompt_options=*/std::monostate());
  EXPECT_TRUE(registry->IsIgnored(other));
  EXPECT_EQ(1u, registry->GetHandlersFor(protocol).size());
  EXPECT_TRUE(registry->GetHandlerFor(protocol).IsEquivalent(accepted));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    RegisterProtocolHandlerSameSchemeBrowserTest,
    testing::Values(
        // The very same handler twice is a genuine duplicate.
        HandlerPair{"SameHandler", "handler.html?%s", "handler.html?%s",
                    /*expect_separate_prompts=*/false},
        HandlerPair{"SameOrigin", "first.html?%s", "second.html?%s",
                    /*expect_separate_prompts=*/true},
        HandlerPair{"CrossOrigin", "https://first.example/?q=%s",
                    "https://second.example/?q=%s",
                    /*expect_separate_prompts=*/true}),
    [](const testing::TestParamInfo<HandlerPair>& info) {
      return info.param.name;
    });

IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest, Basic) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif
  permissions::PermissionRequestManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);

  std::string handler_url =
      "chrome-extension://" + extension->id() + "/test.html";

  // Register the handler. The waiter must only cover the registration; see the
  // comment in JsHandlerDoesNotOverrideNonExtensionDefault.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(handler_url)));
  {
    ProtocolHandlerRegistry* registry =
        ProtocolHandlerRegistryFactory::GetForBrowserContext(
            browser()->GetProfile());
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        browser()->tab_strip_model()->GetActiveWebContents(),
        "navigator.registerProtocolHandler('geo', 'test.html?%s', 'test');"));
    waiter.Wait();
  }

  // Test the handler.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("geo:test")));
  ASSERT_EQ(GURL(handler_url + "?geo%3Atest"), browser()
                                                   ->tab_strip_model()
                                                   ->GetActiveWebContents()
                                                   ->GetLastCommittedURL());
}

// A handler registered from an extension page via
// navigator.registerProtocolHandler uses the elevated kExtension security
// level, so it must not take the default away from a pre-existing
// non-extension default handler.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       JsHandlerDoesNotOverrideNonExtensionDefault) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif
  permissions::PermissionRequestManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);

  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());

  // A non-extension (e.g. WebAPI/PWA) handler is already the default for 'geo'.
  ProtocolHandler non_extension_handler =
      ProtocolHandler::CreateProtocolHandler(
          "geo", GURL("https://non-extension.example/%s"));
  registry->OnAcceptRegisterProtocolHandler(non_extension_handler);
  ASSERT_TRUE(registry->IsDefault(non_extension_handler));

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);

  // Register a 'geo' handler from the extension page via the JS API. The waiter
  // only covers the registration itself: it quits on the first registry change,
  // so arming it before the navigation would let an unrelated change satisfy it
  // and return before the handler is stored.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome-extension://" + extension->id() + "/test.html")));
  {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        browser()->tab_strip_model()->GetActiveWebContents(),
        "navigator.registerProtocolHandler('geo', 'test.html?%s', 'test');"));
    waiter.Wait();
  }

  // The extension handler is registered, but the non-extension handler must
  // remain the default.
  EXPECT_EQ(1u, registry->GetExtensionProtocolHandlers(extension->id()).size());
  EXPECT_TRUE(registry->IsDefault(non_extension_handler));
  EXPECT_FALSE(registry->GetHandlerFor("geo").IsExtensionHandler());
}

// When the pre-existing default is itself an extension handler, a handler
// registered from an extension page via navigator.registerProtocolHandler may
// become the default: the restriction is only against overriding a
// non-extension handler.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       JsHandlerOverridesExtensionDefault) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif
  permissions::PermissionRequestManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);

  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Another extension's handler is already the default for 'geo'.
  ProtocolHandler other_extension_handler =
      ProtocolHandler::CreateExtensionProtocolHandler(
          "geo", GURL("https://other-extension.example/%s"),
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  other_extension_handler.Confirm();
  registry->OnAcceptRegisterProtocolHandler(other_extension_handler);
  ASSERT_TRUE(registry->IsDefault(other_extension_handler));

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);

  // Register a 'geo' handler from the extension page via the JS API. The waiter
  // must only cover the registration; see the comment in
  // JsHandlerDoesNotOverrideNonExtensionDefault.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome-extension://" + extension->id() + "/test.html")));
  {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        browser()->tab_strip_model()->GetActiveWebContents(),
        "navigator.registerProtocolHandler('geo', 'test.html?%s', 'test');"));
    waiter.Wait();
  }

  // The newly registered extension handler overrides the previous extension
  // default.
  EXPECT_FALSE(registry->IsDefault(other_extension_handler));
  const ProtocolHandler& new_default = registry->GetHandlerFor("geo");
  ASSERT_TRUE(new_default.extension_id().has_value());
  EXPECT_EQ(extension->id(), *new_default.extension_id());
}

// An extension page may pass any HTTPS URL to
// navigator.unregisterProtocolHandler(), but that must not remove a handler
// the extension doesn't own: the extension's own handler, accepted earlier,
// would silently become the default again.
IN_PROC_BROWSER_TEST_F(RegisterProtocolHandlerExtensionBrowserTest,
                       ExtensionCannotUnregisterWebHandler) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  permissions::PermissionRequestManager::FromWebContents(web_contents)
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);

  ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          browser()->GetProfile());

  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("protocol_handler"));
  ASSERT_NE(nullptr, extension);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome-extension://" + extension->id() + "/test.html")));

  // The extension registers a 'geo' handler, and a second handler that is only
  // used below to know when the browser has processed its requests. Each
  // waiter must only cover one registration; see the comment in
  // JsHandlerDoesNotOverrideNonExtensionDefault.
  for (const char* scheme : {"geo", "web+barrier"}) {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        content::JsReplace(
            "navigator.registerProtocolHandler($1, 'test.html?%s', 'test');",
            scheme)));
    waiter.Wait();
  }
  ASSERT_TRUE(registry->GetHandlerFor("geo").IsExtensionHandler());
  ASSERT_TRUE(registry->IsHandledProtocol("web+barrier"));

  // The user then makes a handler registered by a web page the default.
  ProtocolHandler web_handler = ProtocolHandler::CreateProtocolHandler(
      "geo", GURL("https://non-extension.example/%s"));
  registry->OnAcceptRegisterProtocolHandler(web_handler);
  ASSERT_TRUE(registry->IsDefault(web_handler));

  // The extension asks to unregister the web page's handler. A request that is
  // ignored doesn't notify anyone, so the extension also unregisters its own
  // second handler: the browser receives both requests in order, and the first
  // registry change must be the removal of that second handler.
  {
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "navigator.unregisterProtocolHandler("
        "    'geo', 'https://non-extension.example/%s');"
        "navigator.unregisterProtocolHandler('web+barrier', 'test.html?%s');"));
    waiter.Wait();
  }

  EXPECT_FALSE(registry->IsHandledProtocol("web+barrier"));
  EXPECT_TRUE(registry->IsDefault(web_handler));
  EXPECT_FALSE(registry->GetHandlerFor("geo").IsExtensionHandler());
  EXPECT_EQ(2u, registry->GetHandlersFor("geo").size());
}

class ChromeRegisterProtocolHandlerAndServiceWorkerInterceptor
    : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    // We might define browser tests for other embedders, so the test's data
    // files will be shared via //componennts
    embedded_test_server()->ServeFilesFromSourceDirectory(
        "components/test/data/custom_handlers/");

    ASSERT_TRUE(embedded_test_server()->Start());

    // Navigate to the test page.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL(
                       "/protocol_handler/service_workers/"
                       "test_protocol_handler_and_service_workers.html")));

    // Bypass permission dialogs for registering new protocol handlers.
    permissions::PermissionRequestManager::FromWebContents(
        browser()->tab_strip_model()->GetActiveWebContents())
        ->set_auto_response_for_test(
            permissions::PermissionRequestManager::ACCEPT_ALL);
  }
};

// TODO(crbug.com/40763886): Fix flakiness.
IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerAndServiceWorkerInterceptor,
                       DISABLED_RegisterFetchListenerForHTMLHandler) {
  WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  // Register a service worker intercepting requests to the HTML handler.
  EXPECT_EQ(true, content::EvalJs(web_contents,
                                  "registerFetchListenerForHTMLHandler();"));

  {
    // Register a HTML handler with a user gesture.
    ProtocolHandlerRegistry* registry =
        ProtocolHandlerRegistryFactory::GetForBrowserContext(
            browser()->GetProfile());
    ProtocolHandlerChangeWaiter waiter(registry);
    ASSERT_TRUE(content::ExecJs(web_contents, "registerHTMLHandler();"));
    waiter.Wait();
  }

  // Verify that a page with the registered scheme is managed by the service
  // worker, not the HTML handler.
  EXPECT_EQ(true,
            content::EvalJs(web_contents,
                            "pageWithCustomSchemeHandledByServiceWorker();"));
}

class ProtocolHandlerRegistryOTRBrowserTest
    : public ChromeRegisterProtocolHandlerBrowserTest {
 public:
  Profile* GetOTRProfile() {
    Profile* otr_profile = browser()->GetProfile()->GetPrimaryOTRProfile(
        /*create_if_needed=*/true);
    // Install the test delegate on the OTR registry so it behaves the same on
    // every platform; see TestProtocolHandlerRegistryDelegate above. Re-install
    // unconditionally so a freshly recreated OTR profile (e.g. after
    // DestroyOffTheRecordProfile) also gets the test delegate.
    GetRegistry(otr_profile)
        ->SetDelegateForTesting(
            std::make_unique<TestProtocolHandlerRegistryDelegate>());
    return otr_profile;
  }
};

// Verify that a custom protocol handler can be registered directly in an
// incognito browser, and that navigation in that browser resolves to it.
IN_PROC_BROWSER_TEST_F(ProtocolHandlerRegistryOTRBrowserTest,
                       CustomHandlerRegistrationInIncognito) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL handler_url = embedded_test_server()->GetURL("/custom_handler.html");

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  AddProtocolHandler("news", handler_url, incognito_browser->GetProfile());

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(incognito_browser, GURL("news:test")));
  EXPECT_EQ(handler_url, incognito_browser->GetTabStripModel()
                             ->GetActiveWebContents()
                             ->GetLastCommittedURL());
}

// Verify that a handler registered in the OTR profile does not resolve when
// navigating in the regular browser.
IN_PROC_BROWSER_TEST_F(ProtocolHandlerRegistryOTRBrowserTest,
                       OTRHandlerNavigationNotInRegularProfile) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL handler_url = embedded_test_server()->GetURL("/custom_handler.html");

  AddProtocolHandler("news", handler_url, GetOTRProfile());

  // The regular profile's registry should not have the handler.
  ASSERT_FALSE(GetRegistry()->IsHandledProtocol("news"));

  // Navigation should not work in the regular browser.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("news:test")));
  EXPECT_NE(handler_url, browser()
                             ->tab_strip_model()
                             ->GetActiveWebContents()
                             ->GetLastCommittedURL());
}

// Verify that a handler registered in the regular profile does NOT resolve in
// incognito. The OTR ProtocolHandlerRegistry is constructed with a null
// PrefService and therefore does not inherit the parent's handlers.
IN_PROC_BROWSER_TEST_F(ProtocolHandlerRegistryOTRBrowserTest,
                       RegularHandlerNavigationDoesNotWorkInIncognito) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL handler_url = embedded_test_server()->GetURL("/custom_handler.html");
  AddProtocolHandler("news", handler_url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("news:test")));
  EXPECT_EQ(handler_url, browser()
                             ->tab_strip_model()
                             ->GetActiveWebContents()
                             ->GetLastCommittedURL());

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  EXPECT_FALSE(
      GetRegistry(incognito_browser->GetProfile())->IsHandledProtocol("news"));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(incognito_browser, GURL("news:test")));
  EXPECT_NE(handler_url, incognito_browser->GetTabStripModel()
                             ->GetActiveWebContents()
                             ->GetLastCommittedURL());
}

using ChromeRegisterProtocolHandlerIsolatedWebAppsTest =
    web_app::IsolatedWebAppBrowserTestHarness;

IN_PROC_BROWSER_TEST_F(ChromeRegisterProtocolHandlerIsolatedWebAppsTest,
                       NotAllowedFromIWA) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      web_app::IsolatedWebAppBuilder(web_app::ManifestBuilder()).BuildBundle();
  ASSERT_OK_AND_ASSIGN(web_app::IsolatedWebAppUrlInfo url_info,
                       app->Install(profile()));

  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser->GetTabStripModel()->GetActiveWebContents();

  GURL protocol_url =
      url_info.origin().GetURL().Resolve("/index.html?params=%s");
  static constexpr std::string_view kRegisterProtocolScript = R"(
    navigator.registerProtocolHandler("web+meow", "%s");
  )";
  ASSERT_THAT(EvalJs(web_contents, base::StringPrintf(kRegisterProtocolScript,
                                                      protocol_url.spec())),
              content::EvalJsResult::ErrorIs(
                  testing::HasSubstr("Isolated Web Apps do not support "
                                     "registering/unregistering protocol")));

  static constexpr std::string_view kUnegisterProtocolScript = R"(
    navigator.unregisterProtocolHandler("web+meow", "%s");
  )";
  ASSERT_THAT(EvalJs(web_contents, base::StringPrintf(kUnegisterProtocolScript,
                                                      protocol_url.spec())),
              content::EvalJsResult::ErrorIs(
                  testing::HasSubstr("Isolated Web Apps do not support "
                                     "registering/unregistering protocol")));
}
