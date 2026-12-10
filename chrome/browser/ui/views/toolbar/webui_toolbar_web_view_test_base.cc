// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view_test_base.h"

#include <string>
#include <vector>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/global_media_controls/media_toolbar_button_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_media_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/common/chrome_features.h"
#include "components/performance_manager/public/user_tuning/prefs.h"
#include "components/prefs/pref_service.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/interaction/element_tracker_views.h"

WebUIToolbarWebViewTestBase::WebUIToolbarWebViewTestBase()
    : WebUIToolbarWebViewTestBase(
          {features::kInitialWebUI, features::kWebUIReloadButton,
           features::kWebUISplitTabsButton, features::kWebUIHomeButton,
           features::kWebUIExtensionsContainer,
           features::kSkipIPCChannelPausingForNonGuests,
           features::kWebUIInProcessResourceLoadingV2,
           // Needed for browser_tests_no_field_trial.
           extensions_features::kExtensionsMenuAccessControl},
          {features::kExtensionsPinnedByDefault}) {}

WebUIToolbarWebViewTestBase::~WebUIToolbarWebViewTestBase() = default;

void WebUIToolbarWebViewTestBase::SetUpOnMainThread() {
  InProcessBrowserTest::SetUpOnMainThread();
  // Force the color mode to light to avoid flakiness.
  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
  WaitForInitialWebUIToolbar(browser());
}

ToolbarView* WebUIToolbarWebViewTestBase::GetToolbarView(
    BrowserWindowInterface* browser_instance) {
  return BrowserView::GetBrowserViewForBrowser(
             browser_instance ? browser_instance : browser())
      ->toolbar();
}

WebUIToolbarWebView* WebUIToolbarWebViewTestBase::GetWebUIToolbar(
    BrowserWindowInterface* browser_instance) {
  return GetToolbarView(browser_instance)->GetWebUIToolbarViewForTesting();
}

content::WebContents* WebUIToolbarWebViewTestBase::GetWebUIWebContents(
    BrowserWindowInterface* browser_instance) {
  return GetWebUIToolbar(browser_instance)->GetWebContents();
}

content::EvalJsResult WebUIToolbarWebViewTestBase::SetSpacerWidth(
    int width,
    BrowserWindowInterface* browser_instance) {
  return content::EvalJs(GetWebUIWebContents(browser_instance),
                         content::JsReplace(
                             R"((() => {
        const app = document.querySelector('toolbar-app');
        let spacer = app.shadowRoot.querySelector('#test-spacer');
        if (!spacer) {
          spacer = document.createElement('div');
          spacer.id = 'test-spacer';
          spacer.style.flexShrink = '0';
          app.shadowRoot.appendChild(spacer);
        }
        spacer.style.width = $1 + 'px';
        app.layoutResponsiveControls();
        return true;
      })();)",
                             width));
}

ui::TrackedElement* WebUIToolbarWebViewTestBase::GetTrackedElement(
    ui::ElementIdentifier id,
    BrowserWindowInterface* browser_instance) {
  return ui::ElementTracker::GetElementTracker()->GetUniqueElement(
      id, views::ElementTrackerViews::GetContextForView(
              GetToolbarView(browser_instance)));
}

bool WebUIToolbarWebViewTestBase::WaitForTrackedElements(
    const std::vector<ui::ElementIdentifier>& visible,
    const std::vector<ui::ElementIdentifier>& hidden,
    BrowserWindowInterface* browser_instance) {
  return base::test::RunUntil([&]() -> bool {
    for (const auto& id : visible) {
      if (!GetTrackedElement(id, browser_instance)) {
        return false;
      }
    }
    for (const auto& id : hidden) {
      if (GetTrackedElement(id, browser_instance)) {
        return false;
      }
    }
    return true;
  });
}

ui::TrackedElement* WebUIToolbarWebViewTestBase::WaitForTrackedElementVisible(
    ui::ElementIdentifier id,
    BrowserWindowInterface* browser_instance) {
  EXPECT_TRUE(WaitForTrackedElements({id}, {}, browser_instance));
  return GetTrackedElement(id, browser_instance);
}

bool WebUIToolbarWebViewTestBase::WaitForTrackedElementHidden(
    ui::ElementIdentifier id,
    BrowserWindowInterface* browser_instance) {
  return WaitForTrackedElements({}, {id}, browser_instance);
}

content::EvalJsResult WebUIToolbarWebViewTestBase::EvalJsOnPinnedAction(
    toolbar_ui_api::mojom::PinnedToolbarAction action,
    const std::string& script_body) {
  const std::string container_js = GetButtonAppJS("#pinnedToolbarActions");
  return content::EvalJs(
      GetWebUIWebContents(),
      base::StringPrintf(R"(
            (() => {
              const container = %s?.shadowRoot;
              if (!container) {
                 return false;
              }
              const actionEl = Array.from(container.querySelectorAll(
                                       'pinned-toolbar-action'))
                              .find(el => el.state && el.state.action === %d);
              if (!actionEl) {
                return false;
              }
              const btn =
                  actionEl.shadowRoot.querySelector('toolbar-chip-button');
              const innerBtn = btn?.shadowRoot?.querySelector('#button');
              const iconName = btn?.querySelector('icon-from-table')
                                   ?.shadowRoot?.querySelector('cr-icon')?.icon;
              %s
            })();
          )",
                         container_js.c_str(), static_cast<int>(action),
                         script_body.c_str()));
}

bool WebUIToolbarWebViewTestBase::IsPinnedActionVisible(
    toolbar_ui_api::mojom::PinnedToolbarAction action) {
  return EvalJsOnPinnedAction(action, "return !!btn && btn.checkVisibility();")
      .ExtractBool();
}

bool WebUIToolbarWebViewTestBase::WaitForPinnedActionVisible(
    toolbar_ui_api::mojom::PinnedToolbarAction action) {
  return base::test::RunUntil([&]() { return IsPinnedActionVisible(action); });
}

bool WebUIToolbarWebViewTestBase::WaitForPinnedActionHidden(
    toolbar_ui_api::mojom::PinnedToolbarAction action) {
  return base::test::RunUntil([&]() { return !IsPinnedActionVisible(action); });
}

std::string WebUIToolbarWebViewTestBase::GetExtensionsState() {
  return content::EvalJs(GetWebUIWebContents(), R"(
        (() => {
          const app = document.querySelector('toolbar-app');
          const extensions = app?.shadowRoot?.querySelector('#extensions');
          if (!extensions) {
            return '';
          }
          return extensions.getActions().map(el => {
            let name = el.isDivider ? '<divider>' : el.getItemId();
            if (name === '') {
              name = '<menu>';
            }
            if (!el.checkVisibility()) {
              name = '!' + name;
            }
            return name;
          }).join(',');
        })()
      )")
      .ExtractString();
}

bool WebUIToolbarWebViewTestBase::WaitForExtensionsState(
    const std::string& expected) {
  std::string state;
  if (base::test::RunUntil([&]() {
        state = GetExtensionsState();
        return state == expected;
      })) {
    return true;
  }
  ADD_FAILURE() << "Expected extensions state: " << expected
                << ", actual state: " << state;
  return false;
}

bool WebUIToolbarWebViewTestBase::IsBatterySaverButtonSupported() const {
  return !performance_manager::user_tuning::IsBatterySaverModeManagedByOS();
}

void WebUIToolbarWebViewTestBase::EnableBatterySaverButton(
    content::WebContents* webui_web_contents) {
  ASSERT_TRUE(IsBatterySaverButtonSupported());
  if (!webui_web_contents) {
    webui_web_contents = GetWebUIWebContents();
  }
  g_browser_process->local_state()->SetInteger(
      performance_manager::user_tuning::prefs::kBatterySaverModeState,
      static_cast<int>(performance_manager::user_tuning::prefs::
                           BatterySaverModeState::kEnabled));

  // Verify the button element becomes visible.
  EXPECT_TRUE(WaitForButtonVisible(webui_web_contents, "#battery-saver"));
  // Wait for the ElementTracker to be updated.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return ui::ElementTracker::GetElementTracker()->IsElementVisible(
        kToolbarBatterySaverButtonElementId,
        BrowserElements::From(browser())->GetContext());
  }));
}

bool WebUIToolbarWebViewTestBase::IsMediaButtonSupported() {
  return GetWebUIToolbarWebView(browser())->GetMediaToolbarButton() != nullptr;
}

void WebUIToolbarWebViewTestBase::ShowMediaButton() {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  auto* media_button = static_cast<WebUIMediaToolbarButton*>(
      webui_toolbar_view->GetMediaToolbarButton());
  ASSERT_TRUE(media_button)
      << "The media button is not supported on this platform.";
  media_button->GetController()->ShowToolbarButton();

  // Verify the button element becomes visible.
  EXPECT_TRUE(WaitForButtonVisible(GetWebUIWebContents(), "#media"));
  // Wait for the ElementTracker to be updated.
  EXPECT_TRUE(WaitForTrackedElementVisible(kToolbarMediaButtonElementId));
}

void WebUIToolbarWebViewTestBase::DisableMediaButton() {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  auto* media_button = static_cast<WebUIMediaToolbarButton*>(
      webui_toolbar_view->GetMediaToolbarButton());
  ASSERT_TRUE(media_button)
      << "The media button is not supported on this platform.";
  media_button->Disable();

  const std::string check_media_button_disabled =
      base::StringPrintf(R"(
                         (() => {
                             const button = %s?.shadowRoot?.querySelector(
                                 'toolbar-chip-button');
                             return !!button && button.disabled;
                         })();)",
                         GetButtonAppJS("#media").c_str());

  content::WebContents* webui_web_contents = GetWebUIWebContents();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(webui_web_contents, check_media_button_disabled)
        .ExtractBool();
  }));
}

WebUIToolbarWebViewTestBase::WebUIToolbarWebViewTestBase(
    const std::vector<base::test::FeatureRef>& enabled,
    const std::vector<base::test::FeatureRef>& disabled) {
  feature_list_.InitWithFeatures(enabled, disabled);
}

scoped_refptr<const extensions::Extension>
WebUIToolbarWebViewTestBase::LoadAndPinExtension(base::ScopedTempDir& temp_dir,
                                                 bool has_background_script,
                                                 bool has_popup) {
  scoped_refptr<const extensions::Extension> extension =
      LoadExtension(temp_dir, has_background_script, has_popup);
  if (!extension) {
    return nullptr;
  }

  // Pin the extension so it becomes visible. It may already be pinned, if
  // features::kExtensionsPinnedByDefault is enabled.
  ToolbarActionsModel* model =
      ToolbarActionsModel::Get(browser()->GetProfile());
  if (!model->IsActionPinned(extension->id())) {
    model->SetActionVisibility(extension->id(), true);
  }

  // Wait for the extension's button to be shown. The anchor is only registered
  // once the button's animations complete, so this also waits for it to finish
  // animating in. Also wait for the extensions menu button, which is added
  // along with the first extension button. Even when both buttons are
  // registered at the same time, each tracked element's visibility is sent to
  // the browser in a separate message, so one may be received before the
  // other.
  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  if (!base::test::RunUntil([&]() {
        return container->GetExtensionAnchor(extension->id()) != nullptr &&
               container->GetExtensionAnchor("") != nullptr;
      })) {
    return nullptr;
  }

  return extension;
}

scoped_refptr<const extensions::Extension>
WebUIToolbarWebViewTestBase::LoadExtension(base::ScopedTempDir& temp_dir,
                                           bool has_background_script,
                                           bool has_popup) {
  base::FilePath manifest_path =
      temp_dir.GetPath().AppendASCII("manifest.json");

  std::string background_section = "";
  if (has_background_script) {
    background_section = R"(
      , "background": {
        "service_worker": "background.js"
      }
    )";
    base::FilePath script_path =
        temp_dir.GetPath().AppendASCII("background.js");
    std::string script_content = R"(
      chrome.action.onClicked.addListener(() => {
        chrome.test.sendMessage("clicked");
      });
    )";
    EXPECT_TRUE(base::WriteFile(script_path, script_content));
  }

  std::string action_section = "{}";
  if (has_popup) {
    action_section = R"({"default_popup": "popup.html"})";
    base::FilePath popup_path = temp_dir.GetPath().AppendASCII("popup.html");
    EXPECT_TRUE(base::WriteFile(popup_path, "<html><body>Popup</body></html>"));
  }

  std::string manifest_content =
      base::StringPrintf(R"({
    "name": "Test Extension",
    "version": "1.0",
    "manifest_version": 3,
    "action": %s
    %s,
    "host_permissions": ["*://allowed.com/*"]
  })",
                         action_section.c_str(), background_section.c_str());

  EXPECT_TRUE(base::WriteFile(manifest_path, manifest_content));

  extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
  scoped_refptr<const extensions::Extension> extension =
      loader.LoadExtension(temp_dir.GetPath());
  EXPECT_TRUE(extension);

  return extension;
}
