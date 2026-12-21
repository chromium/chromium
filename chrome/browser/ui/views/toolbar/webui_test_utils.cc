// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"

#include <optional>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notimplemented.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "chrome/browser/headless/headless_command_processor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tab_contents/chrome_web_contents_view_handle_drop.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/test_support/webui_element_test_support.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_avatar_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/common/pref_names.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

::AvatarToolbarButtonState MapMojomAvatarState(
    toolbar_ui_api::mojom::AvatarToolbarButtonState state) {
  switch (state) {
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kGuestSession:
      return ::AvatarToolbarButtonState::kGuestSession;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kIncognitoProfile:
      return ::AvatarToolbarButtonState::kIncognitoProfile;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::
        kEnterpriseIsolatedProfile:
      return ::AvatarToolbarButtonState::kEnterpriseIsolatedProfile;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kExplicitTextShowing:
      return ::AvatarToolbarButtonState::kExplicitTextShowing;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kOnSignin:
      return ::AvatarToolbarButtonState::kOnSignin;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kShowIdentityName:
      return ::AvatarToolbarButtonState::kShowIdentityName;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kSigninPending:
      return ::AvatarToolbarButtonState::kSigninPending;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kSyncPaused:
      return ::AvatarToolbarButtonState::kSyncPaused;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kUpgradeClientError:
      return ::AvatarToolbarButtonState::kUpgradeClientError;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kPassphraseError:
      return ::AvatarToolbarButtonState::kPassphraseError;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::
        kBookmarksLimitExceeded:
      return ::AvatarToolbarButtonState::kBookmarksLimitExceeded;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kSyncError:
      return ::AvatarToolbarButtonState::kSyncError;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kPasskeysLockedError:
      return ::AvatarToolbarButtonState::kPasskeysLockedError;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kPromo:
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      return ::AvatarToolbarButtonState::kPromo;
#else
      NOTREACHED();
#endif
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kManagement:
      return ::AvatarToolbarButtonState::kManagement;
    case toolbar_ui_api::mojom::AvatarToolbarButtonState::kNormal:
      return ::AvatarToolbarButtonState::kNormal;
  }
}

// JavaScript template for locating an extension button in the WebUI toolbar
// and performing an action on it. Expects two format arguments:
// 1. (const char*): The extension ID (or empty string for the puzzle piece
//    extensions menu button) to locate the button element `btn`.
// 2. (const char*): The JavaScript statement(s) to execute on `btn` (e.g.
//    "btn.click();" or dispatching an event).
constexpr char kClickExtensionButtonScript[] = R"(
  (() => {
    const app = document.querySelector('toolbar-app');
    const extensionsContainer = app.shadowRoot.querySelector('#extensions');
    const extensionElements = extensionsContainer.shadowRoot
        .querySelectorAll('webui-toolbar-extension');
    const el = Array.from(extensionElements)
        .find(el => el.getAttribute('data-key') === '%s');
    const btn = el.shadowRoot.querySelector('toolbar-chip-button');
    %s
  })();
)";

// Waits until the WebUI omnibox's input element is focused, holds `text`, has
// all of it selected, and has updated its asynchronously computed copy text to
// `expected_copy_text`. Polls inside a single async `EvalJs` call so renderer
// microtasks resolving `adjustedCopyResult` do not depend on browser UI-thread
// wakeups.
bool WaitForWebUIOmniboxSelectedText(content::WebContents* toolbar_contents,
                                     std::u16string_view text,
                                     std::u16string_view expected_copy_text) {
  constexpr char kScript[] = R"(
    (async () => {
      const deadline = performance.now() + $3;
      while (performance.now() < deadline) {
        const omnibox = document.querySelector('toolbar-app')
            ?.shadowRoot?.querySelector('location-bar')
            ?.shadowRoot?.querySelector('readonly-omnibox');
        const textInput = omnibox?.shadowRoot?.querySelector('#textInput');
        const input = textInput?.shadowRoot?.querySelector('#input');
        if (document.hasFocus() && !!input &&
            omnibox.shadowRoot.activeElement === textInput &&
            textInput.shadowRoot.activeElement === input &&
            input.value === $1 && input.selectionStart === 0 &&
            input.selectionEnd === $1.length &&
            omnibox.adjustedCopyResult?.adjustedText === $2) {
          return true;
        }
        await new Promise(resolve => setTimeout(resolve, 10));
      }
      return false;
    })()
  )";
  return content::EvalJs(
             toolbar_contents,
             content::JsReplace(
                 kScript, text, expected_copy_text,
                 static_cast<int>(
                     TestTimeouts::action_timeout().InMilliseconds())))
      .ExtractBool();
}

}  // namespace

void WaitUntilInitialWebUIPaintAndFlushMetricsForTesting(
    BrowserWindowInterface* browser) {
  if (headless::ShouldProcessHeadlessCommands()) {
    return;
  }
  if (!browser || !features::IsWebUIToolbarEnabled()) {
    return;
  }

  base::RunLoop run_loop;
  BrowserElements* browser_elements = BrowserElements::From(browser);
  if (!browser_elements) {
    return;
  }
  ui::TrackedElement* element =
      browser_elements->GetElement(kWebUIToolbarElementIdentifier);
  if (!element) {
    return;
  }
  WebUIToolbarWebView* webui_toolbar = views::AsViewClass<WebUIToolbarWebView>(
      element->AsA<views::TrackedElementViews>()->view());
  if (!webui_toolbar) {
    return;
  }

  WaitForInitialWebUIToolbar(browser);

  webui_toolbar->SetDidFirstNonEmptyPaintCallbackForTesting(
      run_loop.QuitClosure());
  run_loop.Run();

  // Wait for the initial post-layout TrackedElement report so tests that
  // immediately anchor bubbles to the WebUI location bar do not race with
  // TrackedElementManager's IntersectionObserver delivery.
  views::WebView* web_view = webui_toolbar->GetWebViewForTesting();
  content::WebContents* web_contents =
      web_view ? web_view->web_contents() : nullptr;
  if (WebUILocationBar* location_bar = webui_toolbar->GetLocationBar();
      location_bar && webui_toolbar->IsDrawn() &&
      !webui_toolbar->bounds().IsEmpty() && web_contents &&
      web_contents->GetVisibility() == content::Visibility::VISIBLE) {
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return location_bar->GetAnchorOrNull() != nullptr; }));
  }

  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
}

void WaitForInitialWebUIToolbar(BrowserWindowInterface* browser) {
  base::RunLoop run_loop;
  InitialWebUIManager* manager = InitialWebUIManager::From(browser);
  if (!manager ||
      !manager->RegisterWebUIReadyCallback(run_loop.QuitClosure())) {
    return;
  }
  run_loop.Run();
}

namespace {

::testing::AssertionResult FocusOmniboxAndSelectImpl(
    BrowserWindowInterface* browser,
    std::optional<std::u16string_view> text) {
  if (text.has_value() && text->empty()) {
    return ::testing::AssertionFailure() << "Omnibox text must be non-empty.";
  }
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  if (!browser_view || !browser_view->GetWidget() ||
      !browser_view->GetWidget()->IsActive()) {
    return ::testing::AssertionFailure() << "Browser widget is not active.";
  }
  LocationBar* location_bar = browser_view->GetLocationBar();
  if (!location_bar) {
    return ::testing::AssertionFailure() << "No LocationBar.";
  }
  OmniboxView* omnibox_view = location_bar->GetOmniboxView();
  if (!omnibox_view) {
    return ::testing::AssertionFailure() << "No OmniboxView.";
  }

  WaitForInitialWebUIToolbar(browser);
  // Focus and set the text without starting autocomplete (e.g. zero-suggest or
  // a query for `text`). If the test ends while a HistoryURLProvider query is
  // still pending, its params are leaked at shutdown (see the comment on
  // ~HistoryURLProvider()) with AutocompleteMatch::provider pointing at the
  // freed provider, which fails the dangling raw_ptr check.
  location_bar->FocusLocation(/*is_user_initiated=*/false,
                              /*clear_focus_if_failed=*/false);
  if (!base::test::RunUntil([&]() { return location_bar->IsFocusWithin(); })) {
    return ::testing::AssertionFailure() << "LocationBar never got focus.";
  }

  std::u16string text_str;
  if (text.has_value()) {
    text_str = std::u16string(*text);
    omnibox_view->SetUserText(text_str, /*update_popup=*/false);
  } else {
    text_str = omnibox_view->GetText();
    if (text_str.empty()) {
      return ::testing::AssertionFailure() << "Omnibox text is empty.";
    }
  }
  omnibox_view->SelectAll(/*reversed=*/false);
  if (!omnibox_view->IsSelectAll() || omnibox_view->GetText() != text_str) {
    return ::testing::AssertionFailure() << "OmniboxView state not updated.";
  }

  if (features::IsWebUILocationBarEnabled()) {
    if (WebUIToolbarWebView* toolbar = GetWebUIToolbarWebView(browser)) {
      toolbar->FlushPendingToolbarState();
    }
    content::WebContents* toolbar_contents =
        WebUIElementTestSupport::GetToolbarWebContents(browser);
    if (!toolbar_contents) {
      return ::testing::AssertionFailure() << "No WebUI toolbar WebContents.";
    }
    std::u16string expected_copy_text = text_str;
    GURL unused_url;
    bool unused_write_url = false;
    location_bar->GetOmniboxController()->edit_model()->AdjustTextForCopy(
        /*sel_min=*/0, &expected_copy_text, &unused_url, &unused_write_url);
    if (!WaitForWebUIOmniboxSelectedText(toolbar_contents, text_str,
                                         expected_copy_text)) {
      return ::testing::AssertionFailure()
             << "WebUI omnibox never reflected the selected text.";
    }
  }
  return ::testing::AssertionSuccess();
}

}  // namespace

::testing::AssertionResult FocusOmniboxAndSelectAll(
    BrowserWindowInterface* browser) {
  return FocusOmniboxAndSelectImpl(browser, std::nullopt);
}

::testing::AssertionResult FocusOmniboxAndSelectText(
    BrowserWindowInterface* browser,
    std::u16string_view text) {
  return FocusOmniboxAndSelectImpl(browser, text);
}

void SetUpWebUI(const ui::ElementIdentifier& element_id,
                ui::TrackedElement** element_out,
                WebUIToolbarWebView** webui_toolbar_view_out,
                views::WebView** web_view_out,
                BrowserWindowInterface* browser) {
  // Wait for the WebUIToolbarWebView to be available.
  *webui_toolbar_view_out = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
    if (!browser_view || !browser_view->toolbar()) {
      return false;
    }
    ToolbarButtonProvider* provider = browser_view->toolbar();
    *webui_toolbar_view_out = provider->GetWebUIToolbarViewForTesting();
    return *webui_toolbar_view_out != nullptr;
  }));
  ASSERT_TRUE(*webui_toolbar_view_out);

  if (element_id == kWebUIToolbarElementIdentifier) {
    // We already have the view, and the Basic test doesn't strictly need the
    // TrackedElement. ElementTracker might be flaky or slow here.
    *element_out = views::ElementTrackerViews::GetInstance()->GetElementForView(
        *webui_toolbar_view_out);
  } else {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      *element_out = BrowserElements::From(browser)->GetElement(element_id);
      return *element_out != nullptr;
    }));
    ASSERT_TRUE(*element_out);
  }

  ASSERT_EQ((*webui_toolbar_view_out)->children().size(), 1u);
  *web_view_out = views::AsViewClass<views::WebView>(
      (*webui_toolbar_view_out)->children()[0].get());
  ASSERT_TRUE(*web_view_out);

  WaitForInitialWebUIToolbar(browser);

  // Wait for the WebView to finish composition.
  content::WaitForCopyableViewInWebContents((*web_view_out)->GetWebContents());
}

WebUIToolbarWebView* GetWebUIToolbarWebView(BrowserWindowInterface* browser) {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  if (!browser_view || !browser_view->toolbar_button_provider()) {
    return nullptr;
  }
  return browser_view->toolbar_button_provider()
      ->GetWebUIToolbarViewForTesting();
}

::testing::AssertionResult WaitForWebUIToolbarAccessibilityNode(
    BrowserWindowInterface* browser,
    std::string_view accessible_name) {
  WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser);
  if (!webui_toolbar) {
    return ::testing::AssertionFailure() << "No WebUIToolbarWebView found.";
  }
  views::WebView* toolbar_web_view = webui_toolbar->GetWebViewForTesting();
  if (!toolbar_web_view) {
    return ::testing::AssertionFailure()
           << "No child WebView on WebUIToolbarWebView.";
  }
  content::WebContents* toolbar_web_contents =
      toolbar_web_view->GetWebContents();
  if (!toolbar_web_contents) {
    return ::testing::AssertionFailure()
           << "No WebContents in WebUIToolbarWebView.";
  }
  if (!content::WaitForLoadStop(toolbar_web_contents)) {
    return ::testing::AssertionFailure()
           << "WaitForLoadStop failed for WebUI toolbar WebContents.";
  }
  content::WaitForAccessibilityTreeToContainNodeWithName(toolbar_web_contents,
                                                         accessible_name);
  return ::testing::AssertionSuccess();
}

AvatarButtonUpdateWaiter::AvatarButtonUpdateWaiter(
    AvatarToolbarButtonInterface* button)
    : quit_closure_(run_loop_.QuitClosure()) {
  if (button) {
    scoped_observation_.Observe(button);
  }
}

AvatarButtonUpdateWaiter::~AvatarButtonUpdateWaiter() = default;

void AvatarButtonUpdateWaiter::Wait() {
  if (updated_) {
    return;
  }
  run_loop_.Run();
}

void AvatarButtonUpdateWaiter::OnIconUpdated() {
  updated_ = true;
  quit_closure_.Run();
}

AvatarToolbarButtonTestAccessor::AvatarToolbarButtonTestAccessor(
    BrowserWindowInterface* browser)
    : browser_(browser) {
  WaitForAvatarButton();
}

AvatarToolbarButtonTestAccessor::~AvatarToolbarButtonTestAccessor() = default;

void AvatarToolbarButtonTestAccessor::WaitForAvatarButton() {
  ui::ElementContext context;
  if (BrowserElements* browser_elements = BrowserElements::From(browser_)) {
    context = browser_elements->GetContext();
  } else {
    auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
    if (!browser_view) {
      return;
    }
    context = views::ElementTrackerViews::GetContextForView(browser_view);
  }

  if (ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          kToolbarAvatarButtonElementId, context)) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  // The avatar button is only added to normal browsers (those with a tab
  // strip).
  if (!browser_ ||
      !WindowFeatureController::From(browser_)->SupportsWindowFeature(
          WindowFeatureController::WindowFeature::kFeatureTabStrip)) {
    return;
  }
#endif

  Profile* const profile = browser_->GetProfile();
  bool show_avatar_toolbar_button = true;
#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS only badges Incognito, Guest, and captive portal signin icons in
  // the browser window.
  show_avatar_toolbar_button =
      profile->IsPrimaryOTRProfileWithRegularParent() ||
      profile->IsGuestSession() ||
      (profile->IsOffTheRecord() &&
       profile->GetOTRProfileID().IsCaptivePortal());
#else
  // DevTools profiles are OffTheRecord, so hide it there.
  show_avatar_toolbar_button =
      profile->IsPrimaryOTRProfileWithRegularParent() ||
      profile->IsGuestSession() || profile->IsRegularProfile();
#endif

  if (!show_avatar_toolbar_button) {
    return;
  }

  base::RunLoop run_loop;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
          kToolbarAvatarButtonElementId, context,
          base::BindRepeating(
              [](base::RunLoop* run_loop, ui::TrackedElement* element) {
                run_loop->Quit();
              },
              &run_loop));
  run_loop.Run();
}

bool AvatarToolbarButtonTestAccessor::WaitForText(const std::u16string& text) {
  return base::test::RunUntil([this, text]() { return GetText() == text; });
}

bool AvatarToolbarButtonTestAccessor::WaitForTextNotEqual(
    const std::u16string& text) {
  return base::test::RunUntil([this, text]() { return GetText() != text; });
}

bool AvatarToolbarButtonTestAccessor::WaitForState(
    AvatarToolbarButtonState state) {
  return base::test::RunUntil([this, state]() { return GetState() == state; });
}

std::unique_ptr<AvatarButtonUpdateWaiter>
AvatarToolbarButtonTestAccessor::CreateUpdateWaiter() {
  AvatarToolbarButtonInterface* button = GetInterface();
  return std::make_unique<AvatarButtonUpdateWaiter>(button);
}

AvatarToolbarButtonState AvatarToolbarButtonTestAccessor::GetState() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> AvatarToolbarButtonState {
            return button ? button->state_manager_.GetActiveState()
                          : AvatarToolbarButtonState::kNormal;
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button)
              -> AvatarToolbarButtonState {
            if (!button) {
              return AvatarToolbarButtonState::kNormal;
            }
            if (ShouldUseCppFallback(button)) {
              return button->state_manager_
                         ? button->state_manager_->GetActiveState()
                         : AvatarToolbarButtonState::kNormal;
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return AvatarToolbarButtonState::kNormal;
            }
            int state_val =
                content::EvalJs(
                    contents,
                    "(async () => {"
                    "  const app = document.querySelector('toolbar-app');"
                    "  if (!app) return -1;"
                    "  await app.updateComplete;"
                    "  const btn = "
                    "app.shadowRoot?.querySelector('avatar-button');"
                    "  if (!btn) return -1;"
                    "  await btn.updateComplete;"
                    "  return btn.state?.state !== undefined ? btn.state.state "
                    ": -1;"
                    "})()")
                    .ExtractInt();
            if (state_val == -1) {
              return AvatarToolbarButtonState::kNormal;
            }
            return MapMojomAvatarState(
                static_cast<toolbar_ui_api::mojom::AvatarToolbarButtonState>(
                    state_val));
          },
      },
      GetButton());
}

bool AvatarToolbarButtonTestAccessor::WaitForRenderedTooltipText(
    const std::u16string& text) {
  return base::test::RunUntil(
      [this, text]() { return GetRenderedTooltipText(gfx::Point()) == text; });
}

bool AvatarToolbarButtonTestAccessor::WaitForAccessibilityLabel(
    const std::u16string& text) {
  return base::test::RunUntil(
      [this, text]() { return GetAccessibilityLabel() == text; });
}

bool AvatarToolbarButtonTestAccessor::WaitForAccessibilityDescription(
    const std::u16string& text) {
  return base::test::RunUntil(
      [this, text]() { return GetAccessibilityDescription() == text; });
}

bool AvatarToolbarButtonTestAccessor::WaitForEnabled(bool enabled) {
  return base::test::RunUntil(
      [this, enabled]() { return GetEnabled() == enabled; });
}

AvatarToolbarButtonInterface* AvatarToolbarButtonTestAccessor::GetInterface() {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  if (!browser_view) {
    return nullptr;
  }
  return browser_view->toolbar_button_provider()
      ->GetAvatarToolbarButtonInterface();
}

content::WebContents* AvatarToolbarButtonTestAccessor::GetWebContents() {
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  if (!browser_view) {
    return nullptr;
  }
  views::View* webui_toolbar =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kWebUIToolbarElementIdentifier,
          views::ElementTrackerViews::GetContextForView(browser_view));
  if (!webui_toolbar) {
    return nullptr;
  }
  return views::AsViewClass<WebUIToolbarWebView>(webui_toolbar)
      ->GetWebViewForTesting()
      ->web_contents();
}

bool AvatarToolbarButtonTestAccessor::ShouldUseCppFallback(
    WebUIAvatarToolbarButton* button) {
#if BUILDFLAG(IS_CHROMEOS)
  if (!button || !button->state_manager_) {
    return false;
  }
  // On ChromeOS, the avatar button is hidden for normal profiles. In C++ Views,
  // the button view still exists and is updated even when hidden, and many
  // tests assert on its state/text. In WebUI, we don't render the element in
  // the DOM at all when hidden. To allow these tests to pass without adding
  // ChromeOS-specific conditions to every test, we fall back to querying the
  // C++ state manager when the button is hidden.
  Profile* profile = button->state_manager_->browser()->GetProfile();
  return !AvatarToolbarButtonInterface::CanShowForProfile(profile);
#else
  // On other platforms, the button is always visible for the profiles used in
  // these tests, so we should always test the actual WebUI DOM.
  return false;
#endif
}

AvatarToolbarButtonTestAccessor::ButtonVariant
AvatarToolbarButtonTestAccessor::GetButton() {
  AvatarToolbarButtonInterface* interface = GetInterface();
  if (!interface) {
    return static_cast<AvatarToolbarButton*>(nullptr);
  }
  if (features::IsWebUIAvatarButtonEnabled() &&
      GetWebUIToolbarWebView(browser_)) {
    return static_cast<WebUIAvatarToolbarButton*>(interface);
  }
  return static_cast<AvatarToolbarButton*>(interface);
}

bool AvatarToolbarButtonTestAccessor::GetEnabled() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> bool {
            return button ? button->GetEnabled() : false;
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) -> bool {
            if (!button) {
              return false;
            }
            if (ShouldUseCppFallback(button)) {
#if BUILDFLAG(IS_CHROMEOS)
              Profile* profile =
                  button->state_manager_->browser()->GetProfile();
              return profile->IsOffTheRecord() && !profile->IsGuestSession() &&
                     !profile->GetOTRProfileID().IsCaptivePortal();
#else
              return true;
#endif
            }
            content::WebContents* contents = GetWebContents();
            return contents &&
                   content::EvalJs(
                       contents,
                       "(async () => {"
                       "  const app = document.querySelector('toolbar-app');"
                       "  if (!app) return false;"
                       "  await app.updateComplete;"
                       "  const btn = "
                       "app.shadowRoot?.querySelector('avatar-button');"
                       "  if (!btn) return false;"
                       "  await btn.updateComplete;"
                       "  const chip = "
                       "btn.shadowRoot?.querySelector('#button');"
                       "  if (!chip) return false;"
                       "  await chip.updateComplete;"
                       "  return !chip.disabled;"
                       "})()")
                       .ExtractBool();
          },
      },
      GetButton());
}

bool AvatarToolbarButtonTestAccessor::GetVisible() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) {
            return button ? button->GetVisible() : false;
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) {
            if (!button) {
              return false;
            }
            content::WebContents* contents = GetWebContents();
            return contents &&
                   content::EvalJs(
                       contents,
                       "!!document.querySelector('toolbar-app')"
                       "?.shadowRoot?.querySelector('avatar-button')")
                       .ExtractBool();
          },
      },
      GetButton());
}

std::u16string AvatarToolbarButtonTestAccessor::GetText() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> std::u16string {
            return button ? std::u16string(button->GetText())
                          : std::u16string();
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) -> std::u16string {
            if (!button) {
              return std::u16string();
            }
            if (ShouldUseCppFallback(button)) {
              StateProvider* active_provider =
                  button->state_manager_->GetActiveStateProvider();
              return active_provider->GetText();
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return std::u16string();
            }
            return base::UTF8ToUTF16(
                content::EvalJs(
                    contents,
                    "(async () => {"
                    "  const app = document.querySelector('toolbar-app');"
                    "  if (!app) return '';"
                    "  await app.updateComplete;"
                    "  const btn = "
                    "app.shadowRoot?.querySelector('avatar-button');"
                    "  if (!btn) return '';"
                    "  await btn.updateComplete;"
                    // Use `state.text` rather than the #text element, which
                    // may be hidden or visually elided, to match Views'
                    // unelided GetText().
                    "  return btn.state?.text || '';"
                    "})()")
                    .ExtractString());
          },
      },
      GetButton());
}

void AvatarToolbarButtonTestAccessor::Click() {
  std::visit(
      [](auto button) {
        if (!button) {
          return;
        }
        using T = std::decay_t<decltype(*button)>;
        if constexpr (std::is_same_v<T, AvatarToolbarButton>) {
          views::test::InteractionTestUtilSimulatorViews::PressButton(
              button, ui::test::InteractionTestUtil::InputType::kMouse);
        } else {
          button->ButtonPressed(/*is_source_accelerator=*/false);
        }
      },
      GetButton());
}

void AvatarToolbarButtonTestAccessor::SetAnnounceCallbackForTesting(
    base::OnceCallback<void(std::u16string)> callback) {
  if (AvatarToolbarButtonInterface* interface = GetInterface()) {
    interface->SetAnnounceCallbackForTesting(std::move(callback));
  }
}

views::Widget* AvatarToolbarButtonTestAccessor::GetWidget() {
  return std::visit(absl::Overload{
                        [](raw_ptr<AvatarToolbarButton> button) {
                          return button ? button->GetWidget() : nullptr;
                        },
                        [this](raw_ptr<WebUIAvatarToolbarButton> button) {
                          auto* const browser_view =
                              BrowserView::GetBrowserViewForBrowser(browser_);
                          return browser_view ? browser_view->GetWidget()
                                              : nullptr;
                        },
                    },
                    GetButton());
}

gfx::ImageSkia AvatarToolbarButtonTestAccessor::GetImage(
    views::Button::ButtonState state) {
  return std::visit(absl::Overload{
                        [state](raw_ptr<AvatarToolbarButton> button) {
                          return button ? button->GetImage(state)
                                        : gfx::ImageSkia();
                        },
                        [](raw_ptr<WebUIAvatarToolbarButton> button) {
                          NOTIMPLEMENTED();
                          return gfx::ImageSkia();
                        },
                    },
                    GetButton());
}

std::string AvatarToolbarButtonTestAccessor::GetImageUrl() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> std::string {
            return std::string();
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) -> std::string {
            if (!button) {
              return std::string();
            }
            if (ShouldUseCppFallback(button)) {
              if (button->avatar_icon_handle_.is_null()) {
                return std::string();
              }
              auto updates = button->delegate_->GetIconTable().GetFullState();
              for (const auto& update : updates) {
                if (update->handle_id ==
                    button->avatar_icon_handle_.HandleId().value()) {
                  return update->icon_url_or_name.value_or(std::string());
                }
              }
              return std::string();
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return std::string();
            }
            return content::EvalJs(
                       contents,
                       "(async () => {"
                       "  const app = document.querySelector('toolbar-app');"
                       "  if (!app) return '';"
                       "  await app.updateComplete;"
                       "  const btn = "
                       "app.shadowRoot?.querySelector('avatar-button');"
                       "  if (!btn) return '';"
                       "  await btn.updateComplete;"
                       "  const iconEl = "
                       "btn.shadowRoot?.querySelector('#icon');"
                       "  if (!iconEl) return '';"
                       "  if (iconEl.tagName === 'ICON-FROM-TABLE') {"
                       "    return iconEl.iconInfo_?.urlOrName || '';"
                       "  }"
                       "  return iconEl.getAttribute('icon') || '';"
                       "})()")
                .ExtractString();
          },
      },
      GetButton());
}

std::u16string AvatarToolbarButtonTestAccessor::GetRenderedTooltipText(
    const gfx::Point& p) {
  return std::visit(
      absl::Overload{
          [p](raw_ptr<AvatarToolbarButton> button) {
            return button ? button->GetRenderedTooltipText(p)
                          : std::u16string();
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) {
            if (!button) {
              return std::u16string();
            }
            if (ShouldUseCppFallback(button)) {
              StateProvider* active_provider =
                  button->state_manager_->GetActiveStateProvider();
              return active_provider->GetAvatarTooltipText();
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return std::u16string();
            }
            return base::UTF8ToUTF16(
                content::EvalJs(
                    contents,
                    "(async () => {"
                    "  const app = document.querySelector('toolbar-app');"
                    "  if (!app) return '';"
                    "  await app.updateComplete;"
                    "  const btn = "
                    "app.shadowRoot?.querySelector('avatar-button');"
                    "  if (!btn) return '';"
                    "  await btn.updateComplete;"
                    "  const chip = "
                    "btn.shadowRoot?.querySelector('#button');"
                    "  if (!chip) return '';"
                    "  await chip.updateComplete;"
                    "  const innerButton = "
                    "chip.shadowRoot?.querySelector('#button');"
                    "  return innerButton?.title || btn.state?.tooltip || '';"
                    "})()")
                    .ExtractString());
          },
      },
      GetButton());
}

std::u16string AvatarToolbarButtonTestAccessor::GetAccessibilityLabel() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> std::u16string {
            return button ? button->GetViewAccessibility().GetCachedName()
                          : std::u16string();
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) -> std::u16string {
            if (!button) {
              return std::u16string();
            }
            if (ShouldUseCppFallback(button)) {
              StateProvider* active_provider =
                  button->state_manager_->GetActiveStateProvider();
              auto labels = button->state_manager_->GetAccessibilityLabels(
                  active_provider->GetText());
              return labels.first;
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return std::u16string();
            }
            return base::UTF8ToUTF16(
                content::EvalJs(
                    contents,
                    "(async () => {"
                    "  const app = document.querySelector('toolbar-app');"
                    "  if (!app) return '';"
                    "  await app.updateComplete;"
                    "  const btn = "
                    "app.shadowRoot?.querySelector('avatar-button');"
                    "  if (!btn) return '';"
                    "  await btn.updateComplete;"
                    "  const chip = "
                    "btn.shadowRoot?.querySelector('#button');"
                    "  if (!chip) return '';"
                    "  await chip.updateComplete;"
                    "  const innerButton = "
                    "chip.shadowRoot?.querySelector('#button');"
                    "  return innerButton?.getAttribute('aria-label') || '';"
                    "})()")
                    .ExtractString());
          },
      },
      GetButton());
}

std::u16string AvatarToolbarButtonTestAccessor::GetAccessibilityDescription() {
  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> std::u16string {
            return button
                       ? button->GetViewAccessibility().GetCachedDescription()
                       : std::u16string();
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button) -> std::u16string {
            if (!button) {
              return std::u16string();
            }
            if (ShouldUseCppFallback(button)) {
              StateProvider* active_provider =
                  button->state_manager_->GetActiveStateProvider();
              auto labels = button->state_manager_->GetAccessibilityLabels(
                  active_provider->GetText());
              return labels.second;
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return std::u16string();
            }
            return base::UTF8ToUTF16(
                content::EvalJs(
                    contents,
                    "(async () => {"
                    "  const app = document.querySelector('toolbar-app');"
                    "  if (!app) return '';"
                    "  await app.updateComplete;"
                    "  const btn = "
                    "app.shadowRoot?.querySelector('avatar-button');"
                    "  if (!btn) return '';"
                    "  await btn.updateComplete;"
                    "  const chip = "
                    "btn.shadowRoot?.querySelector('#button');"
                    "  if (!chip) return '';"
                    "  await chip.updateComplete;"
                    "  const innerButton = "
                    "chip.shadowRoot?.querySelector('#button');"
                    "  return innerButton?.getAttribute('aria-description') || "
                    "'';"
                    "})()")
                    .ExtractString());
          },
      },
      GetButton());
}

AvatarLayoutAttributes AvatarToolbarButtonTestAccessor::GetLayoutAttributes() {
  static constexpr char kGetLayoutAttributesScript[] = R"(
    (async () => {
      const app = document.querySelector('toolbar-app');
      if (!app) return [];
      await app.updateComplete;
      const btn = app.shadowRoot?.querySelector('avatar-button');
      if (!btn) return [];
      await btn.updateComplete;
      const chip = btn.shadowRoot?.querySelector('#button');
      if (!chip) return [];
      await chip.updateComplete;
      const innerButton = chip.shadowRoot?.querySelector('#button');
      const icon = btn.shadowRoot?.querySelector('#icon');
      if (!icon) return [];
      const textEl = btn.shadowRoot?.querySelector('#text');
      const btnRect = (innerButton || chip).getBoundingClientRect();
      const iconRect = icon.getBoundingClientRect();
      const hasLabel = chip.hasAttribute('has-label') && textEl &&
                       textEl.textContent.trim().length > 0;
      const rightInset = hasLabel
          ? Math.round(btnRect.right - textEl.getBoundingClientRect().right)
          : Math.round(btnRect.right - iconRect.right);
      return [
        chip.hasAttribute('has-linear-gradient-ring'),
        Math.round(iconRect.width),
        Math.round(iconRect.height),
        Math.round(iconRect.top - btnRect.top),
        Math.round(iconRect.left - btnRect.left),
        Math.round(btnRect.bottom - iconRect.bottom),
        rightInset,
      ];
    })()
  )";

  return std::visit(
      absl::Overload{
          [](raw_ptr<AvatarToolbarButton> button) -> AvatarLayoutAttributes {
            AvatarLayoutAttributes attrs;
            if (!button) {
              return attrs;
            }
            std::optional<ui::ImageModel> icon =
                button->GetImageModel(views::Button::ButtonState::STATE_NORMAL);
            if (icon) {
              attrs.icon_width = icon->Size().width();
              attrs.icon_height = icon->Size().height();
            }
            attrs.insets = button->GetLayoutInsets().value_or(gfx::Insets());
            StateProvider* provider =
                button->state_manager_.GetActiveStateProvider();
            attrs.has_linear_gradient_ring =
                provider ? provider->ShouldShowGradientAvatarRing() : false;
            return attrs;
          },
          [this](raw_ptr<WebUIAvatarToolbarButton> button)
              -> AvatarLayoutAttributes {
            AvatarLayoutAttributes attrs;
            if (!button) {
              return attrs;
            }
            if (ShouldUseCppFallback(button)) {
              if (button->state_manager_) {
                StateProvider* active_provider =
                    button->state_manager_->GetActiveStateProvider();
                if (active_provider) {
                  attrs.has_linear_gradient_ring =
                      active_provider->ShouldShowGradientAvatarRing();
                  attrs.insets = active_provider->GetLayoutInsets(
                      /*total_size=*/attrs.has_linear_gradient_ring ? 20 : 16,
                      /*avatar_size=*/16,
                      /*is_label_visible=*/!active_provider->GetText().empty());
                  attrs.icon_width = attrs.has_linear_gradient_ring ? 20 : 16;
                  attrs.icon_height = attrs.icon_width;
                }
              }
              return attrs;
            }
            content::WebContents* contents = GetWebContents();
            if (!contents) {
              return attrs;
            }
            auto eval_result =
                content::EvalJs(contents, kGetLayoutAttributesScript);
            if (eval_result.is_list()) {
              const base::ListValue& list = eval_result.ExtractList();
              if (list.size() == 7) {
                attrs.has_linear_gradient_ring = list[0].GetBool();
                attrs.icon_width = list[1].GetInt();
                attrs.icon_height = list[2].GetInt();
                attrs.insets =
                    gfx::Insets::TLBR(list[3].GetInt(), list[4].GetInt(),
                                      list[5].GetInt(), list[6].GetInt());
              }
            }
            return attrs;
          },
      },
      GetButton());
}

bool AvatarToolbarButtonTestAccessor::WaitForLinearGradientRing(bool has_ring) {
  return base::test::RunUntil([this, has_ring]() {
    auto attrs = GetLayoutAttributes();
    return attrs.icon_width > 0 && attrs.has_linear_gradient_ring == has_ring;
  });
}

void LeftClickExtensionButton(content::WebContents* web_contents,
                              const std::string& id) {
  EXPECT_TRUE(content::ExecJs(
      web_contents, base::StringPrintf(kClickExtensionButtonScript, id.c_str(),
                                       "btn.click();")));
}

void RightClickExtensionButton(content::WebContents* web_contents,
                               const std::string& id) {
  EXPECT_TRUE(content::ExecJs(
      web_contents,
      base::StringPrintf(kClickExtensionButtonScript, id.c_str(), R"(
        btn.dispatchEvent(new MouseEvent('contextmenu', {
          bubbles: true,
          cancelable: true,
          view: window,
          button: 2
        }));
      )")));
}

const char kGetCoordinatesJS[] =
    "const rect = target.getBoundingClientRect(); "
    "const x = rect.left + rect.width / 2; "
    "const y = rect.top + rect.height / 2; ";

std::string GetButtonAppJS(const std::string& selector) {
  return base::StringPrintf(
      "document.querySelector('toolbar-app')?.shadowRoot?.querySelector('%s')",
      selector.c_str());
}

bool IsButtonVisible(content::WebContents* web_contents,
                     const std::string& selector) {
  static constexpr char kScript[] = R"(
    (() => {
      const btn = %s;
      return !!btn && btn.checkVisibility();
    })();
  )";

  return content::EvalJs(
             web_contents,
             base::StringPrintf(kScript, GetButtonAppJS(selector).c_str()))
      .ExtractBool();
}

bool WaitForButtonVisible(content::WebContents* web_contents,
                          const std::string& selector) {
  return base::test::RunUntil(
      [&]() { return IsButtonVisible(web_contents, selector); });
}

bool WaitForButtonHidden(content::WebContents* web_contents,
                         const std::string& selector) {
  return base::test::RunUntil(
      [&]() { return !IsButtonVisible(web_contents, selector); });
}

void PinButton(BrowserWindowInterface* browser,
               views::WebView* web_view,
               const char* pref) {
  browser->GetProfile()->GetPrefs()->SetBoolean(pref, true);
  content::WaitForCopyableViewInWebContents(web_view->GetWebContents());
}

WebUIToolbarWebView* SetUpAndPinHomeButton(BrowserWindowInterface* browser) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  PinButton(browser, web_view, prefs::kShowHomeButton);
  EXPECT_TRUE(WaitForButtonVisible(web_view->GetWebContents(), "#home"));
  return webui_toolbar_view;
}

std::string GetButtonIconJS(const std::string& selector) {
  return base::StrCat(
      {GetButtonAppJS(selector),
       "?.shadowRoot?.querySelector('cr-icon-button, toolbar-chip-button')"});
}

std::string AddMockPointerCaptureFunctions(const char* target) {
  return base::StringPrintf(
      R"({
        var element = %s;
        var elements = [element, element?.parentElement].filter(Boolean);
        var hasCapture = null;
        for (var el of elements) {
          el.setPointerCapture = (id) => { hasCapture = id; };
          el.hasPointerCapture = (id) => { return id == hasCapture; };
          el.releasePointerCapture = (id) => {
            if (id == hasCapture || id == '*') {
              hasCapture = null;
            }
          };
        }
      })",
      target);
}

std::string DispatchEventScript(const std::string& selector,
                                const std::string& event_class,
                                const std::string& type,
                                const std::string& options) {
  return base::StringPrintf(
      "(() => { const target = %s; "
      "if (target) { "
      "  %s"
      "  %s"
      "  target.dispatchEvent(new %s('%s', "
      "  {bubbles: true, cancelable: true, view: window, clientX: x, clientY: "
      "y, "
      "  %s}));"
      "} })();",
      GetButtonIconJS(selector).c_str(), kGetCoordinatesJS,
      AddMockPointerCaptureFunctions("target").c_str(), event_class.c_str(),
      type.c_str(), options.c_str());
}

std::string DispatchPointerDownAndUp(const std::string& selector,
                                     const std::string& pointer_type,
                                     const std::string& opts) {
  return base::StringPrintf(
      "(() => { const target = %s; "
      "%s"
      "%s"
      "target.dispatchEvent(new PointerEvent('pointerdown', {bubbles: true, "
      "cancelable: true, view: window, pointerType: '%s', clientX: x, clientY: "
      "y, "
      "%s}));"
      "target.dispatchEvent(new PointerEvent('pointerup', {bubbles: true, "
      "cancelable: true, view: window, pointerType: '%s', clientX: x, clientY: "
      "y, "
      "%s})); })();",
      GetButtonIconJS(selector).c_str(), kGetCoordinatesJS,
      AddMockPointerCaptureFunctions("target").c_str(), pointer_type.c_str(),
      opts.c_str(), pointer_type.c_str(), opts.c_str());
}

NavigationCounter::NavigationCounter(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents) {}

NavigationCounter::~NavigationCounter() = default;

void NavigationCounter::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->IsInPrimaryMainFrame()) {
    navigation_count_++;
  }
}

void NavigationCounter::WaitForNoNavigations() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
  run_loop.Run();
  EXPECT_EQ(navigation_count_, 0u);
}

WebUIToolbarDropSimulator::WebUIToolbarDropSimulator(
    views::View* toolbar_view,
    content::WebContents* toolbar_web_contents)
    : toolbar_view_(toolbar_view),
      toolbar_web_contents_(toolbar_web_contents) {}

WebUIToolbarDropSimulator::~WebUIToolbarDropSimulator() = default;

bool WebUIToolbarDropSimulator::PerformDrop(content::DropData drop_data,
                                            bool drag_exited_before_drop) {
  const gfx::PointF screen_pt(
      drop_point_ + toolbar_view_->GetBoundsInScreen().OffsetFromOrigin());

  content::RenderWidgetHost* rwh =
      toolbar_web_contents_->GetPrimaryMainFrame()->GetRenderWidgetHost();
  EXPECT_TRUE(rwh);
  if (!rwh) {
    return false;
  }

  // Filter the drop data via `RenderWidgetHost::FilterDropData` before sending
  // `DragTargetDragEnter`, matching `WebContentsViewAura::DragEnteredCallback`.
  content::DropData filtered_drop_data = drop_data;
  rwh->FilterDropData(&filtered_drop_data);
  rwh->DragTargetDragEnter(filtered_drop_data, drop_point_, screen_pt,
                           blink::kDragOperationEvery, /*key_modifiers=*/0,
                           base::DoNothing());

  // Pass the unfiltered drop data to `PreHandleDragUpdate` before sending
  // `DragTargetDragOver`, matching `WebContentsViewAura::DragUpdatedCallback`.
  toolbar_web_contents_->GetDelegate()->PreHandleDragUpdate(drop_data,
                                                            drop_point_);
  base::test::TestFuture<ui::mojom::DragOperation, bool> drag_over_future;
  rwh->DragTargetDragOver(drop_point_, screen_pt, blink::kDragOperationEvery,
                          /*key_modifiers=*/0, drag_over_future.GetCallback());
  const bool drag_over_replied = drag_over_future.Wait();
  EXPECT_TRUE(drag_over_replied);
  if (!drag_over_replied) {
    return false;
  }
  if (drag_over_future.Get<0>() == ui::mojom::DragOperation::kNone) {
    rwh->DragTargetDragLeave(drop_point_, screen_pt);
    toolbar_web_contents_->GetDelegate()->PreHandleDragExit();
    return false;
  }
  EXPECT_TRUE(drag_over_future.Get<1>());

  if (drag_exited_before_drop) {
    toolbar_web_contents_->GetDelegate()->PreHandleDragExit();
  }

  // Pass the filtered drop data through `HandleOnPerformingDrop` before
  // sending `DragTargetDrop`, matching
  // `WebContentsViewAura::PerformDropCallback`.
  filtered_drop_data.document_is_handling_drag = drag_over_future.Get<1>();
  base::test::TestFuture<std::optional<content::DropData>>
      performing_drop_future;
  HandleOnPerformingDrop(toolbar_web_contents_, std::move(filtered_drop_data),
                         performing_drop_future.GetCallback());
  std::optional<content::DropData> final_drop_data =
      performing_drop_future.Take();
  EXPECT_TRUE(final_drop_data.has_value());
  if (!final_drop_data.has_value()) {
    return true;
  }

  base::test::TestFuture<void> drop_future;
  rwh->DragTargetDrop(*final_drop_data, drop_point_, screen_pt,
                      /*key_modifiers=*/0, drop_future.GetCallback());
  EXPECT_TRUE(drop_future.Wait());
  return true;
}

void WebUIToolbarDropSimulator::SendDrop(content::DropData drop_data,
                                         int key_modifiers) {
  const gfx::PointF screen_pt(
      drop_point_ + toolbar_view_->GetBoundsInScreen().OffsetFromOrigin());

  content::RenderWidgetHost* rwh =
      toolbar_web_contents_->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  content::DropData filtered_drop_data = drop_data;
  rwh->FilterDropData(&filtered_drop_data);
  rwh->DragTargetDragEnter(filtered_drop_data, drop_point_, screen_pt,
                           blink::kDragOperationEvery, key_modifiers,
                           base::DoNothing());
  toolbar_web_contents_->GetDelegate()->PreHandleDragUpdate(drop_data,
                                                            drop_point_);
  rwh->DragTargetDragOver(drop_point_, screen_pt, blink::kDragOperationEvery,
                          key_modifiers, base::DoNothing());

  base::test::TestFuture<std::optional<content::DropData>>
      performing_drop_future;
  HandleOnPerformingDrop(toolbar_web_contents_, std::move(filtered_drop_data),
                         performing_drop_future.GetCallback());
  ASSERT_TRUE(performing_drop_future.IsReady());
  std::optional<content::DropData> final_drop_data =
      performing_drop_future.Take();
  ASSERT_TRUE(final_drop_data.has_value());

  rwh->DragTargetDrop(*final_drop_data, drop_point_, screen_pt, key_modifiers,
                      base::DoNothing());
}

void WebUIToolbarDropSimulator::SimulateLinkDrop(const std::string& url,
                                                 DragOrigin origin) {
  content::DropData drop_data;
  drop_data.did_originate_from_renderer = origin == DragOrigin::kWebPage;
  drop_data.url_infos.emplace_back(GURL(url), std::u16string());
  EXPECT_TRUE(PerformDrop(drop_data));
}

bool WebUIToolbarDropSimulator::SimulateTextDrop(const std::string& text,
                                                 DragOrigin origin) {
  ui::OSExchangeData data;
  if (origin == DragOrigin::kWebPage) {
    data.MarkRendererTaintedFromOrigin(url::Origin());
  }
  data.SetString(base::UTF8ToUTF16(text));

  content::DropData drop_data;
  drop_data.did_originate_from_renderer = origin == DragOrigin::kWebPage;
  drop_data.text = data.GetString();
  drop_data.url_infos =
      data.GetURLs(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES);
  const bool has_synthesized_url = !drop_data.url_infos.empty();
  EXPECT_TRUE(PerformDrop(drop_data));
  return has_synthesized_url;
}

void WebUIToolbarDropSimulator::SimulateLinkWithTextDrop(const std::string& url,
                                                         DragOrigin origin) {
  content::DropData drop_data;
  drop_data.did_originate_from_renderer = origin == DragOrigin::kWebPage;
  drop_data.url_infos.emplace_back(GURL(url), std::u16string());
  drop_data.text = base::UTF8ToUTF16(url);
  EXPECT_TRUE(PerformDrop(drop_data));
}

bool WebUIToolbarDropSimulator::SimulateFileDrop(const base::FilePath& path,
                                                 DragOrigin origin,
                                                 bool drag_exited_before_drop) {
  content::DropData drop_data;
  drop_data.did_originate_from_renderer = origin == DragOrigin::kWebPage;
  drop_data.filenames.emplace_back(path, path.BaseName());
  return PerformDrop(drop_data, drag_exited_before_drop);
}

namespace {

const char kGetAllAnimationsJS[] = R"(
  function getAllAnimations(root) {
    const anims = [];
    function traverse(node) {
      if (!node) return;
      if (node.shadowRoot) {
        anims.push(...node.shadowRoot.getAnimations());
        for (const child of node.shadowRoot.children) {
          traverse(child);
        }
      }
      anims.push(...node.getAnimations());
      for (const child of node.children || []) {
        traverse(child);
      }
    }

    anims.push(...document.getAnimations());
    traverse(root);
    return Array.from(new Set(anims));
  }
)";

}  // namespace

::testing::AssertionResult FinishWebUIAnimations(
    content::WebContents* web_contents,
    std::string_view custom_wait_js) {
  if (!web_contents) {
    return ::testing::AssertionFailure() << "web_contents is null";
  }
  const std::string script = base::StringPrintf(
      R"((async () => {
        %s
        %s
        %s
        // Await an animation frame so that style and layout calculations run,
        // ensuring any CSS transitions triggered by the preceding state changes
        // or Lit renders are instantiated before we query animations.
        await new Promise(resolve => requestAnimationFrame(resolve));
        const anims = getAllAnimations(document.body);
        for (const anim of anims) {
          try {
            anim.finish();
          } catch (e) {
            // anim.finish() throws an
            // InvalidStateError/InvalidModificationError if the animation has
            // infinite iterations (e.g. infinite spin loaders) or an unresolved
            // playback rate. In that case, attempt to fast-forward currentTime
            // to the end of the duration as a fallback.
            try {
              anim.currentTime = anim.effect?.getTiming()?.duration || 0;
            } catch (e2) {}
          }
        }
        // Await a final animation frame so layout updates after fast-forwarding
        // animations are committed and painted.
        await new Promise(resolve => requestAnimationFrame(resolve));
      })())",
      kFindDeepJS, kGetAllAnimationsJS,
      custom_wait_js.empty() ? "" : std::string(custom_wait_js).c_str());
  return content::ExecJs(web_contents, script);
}

::testing::AssertionResult FlushWebUIToolbarPipes(
    BrowserWindowInterface* browser) {
  WebUIToolbarWebView* toolbar = GetWebUIToolbarWebView(browser);
  if (!toolbar) {
    return ::testing::AssertionFailure() << "no WebUI toolbar";
  }
  WebUIToolbarUI* toolbar_ui = toolbar->GetWebUIToolbarUIForTesting();
  if (!toolbar_ui || !toolbar_ui->is_initialized()) {
    return ::testing::AssertionFailure() << "WebUI toolbar is not bound";
  }

  // Send any state push that PostPushToolbarState() has coalesced into a
  // pending task, so the observer flush below covers it.
  toolbar->FlushPendingToolbarState();

  // browser -> WebUI.
  toolbar_ui->FlushToolbarUIObserversForTesting();

  // WebUI -> browser. Go through the page's BrowserProxy so the flush is done
  // on the ToolbarUIService remote the page actually uses (a fresh
  // `ToolbarUIService.getRemote()` would be a different pipe).
  static constexpr char kFlushJS[] = R"((async () => {
    const app = document.querySelector('toolbar-app');
    if (!app) {
      throw new Error('toolbar-app not found');
    }
    await app.browserProxyForTesting.flushToolbarUiHandlerForTesting();
  })())";
  return content::ExecJs(toolbar->GetWebViewForTesting()->web_contents(),
                         kFlushJS);
}

::testing::AssertionResult SetWebUIToolbarClickSuppressionThreshold(
    BrowserWindowInterface* browser,
    base::TimeDelta threshold) {
  WebUIToolbarWebView* toolbar = GetWebUIToolbarWebView(browser);
  if (!toolbar) {
    return ::testing::AssertionFailure() << "no WebUI toolbar";
  }

  // Native-side suppressors (page info, content settings, permission chip).
  if (WebUILocationBar* location_bar = toolbar->GetLocationBar()) {
    location_bar->SetSuppressionThresholdForTesting(threshold);  // IN-TEST
  }

  // WebUI-side suppression (HighlightTracker in toolbar_button.ts). Import the
  // setter via the page's entry module (which re-exports it) rather than
  // '/shared/toolbar_button.js' directly: in optimized builds the shared module
  // is bundled, so importing it by its own URL would create a second module
  // instance that the toolbar's buttons don't use.
  content::WebContents* web_contents =
      toolbar->GetWebViewForTesting()->web_contents();
  if (!web_contents) {
    return ::testing::AssertionFailure() << "WebUI toolbar has no WebContents";
  }
  if (!content::WaitForLoadStop(web_contents)) {
    return ::testing::AssertionFailure() << "WebUI toolbar failed to load";
  }
  return content::ExecJs(
      web_contents,
      content::JsReplace(
          "import('/webui_toolbar.js').then(m => "
          "m.HighlightTracker.setClickSuppressionThresholdForTesting($1))",
                         threshold.InMillisecondsF()));
}
