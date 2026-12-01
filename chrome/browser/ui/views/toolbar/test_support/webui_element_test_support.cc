// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/test_support/webui_element_test_support.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/color_parser.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/interaction_test_util.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/webui/tracked_element/interaction_test_util_web_ui.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

namespace {

constexpr char kFlushLitUpdatesDeepJS[] = R"(
  async function flushLitUpdatesDeep(root) {
    if (!root) return;
    if (root.updateComplete) await root.updateComplete;
    const sr = root.shadowRoot || root;
    if (!sr.querySelectorAll) return;
    for (const child of sr.querySelectorAll('*')) {
      if (child.updateComplete || child.shadowRoot) {
        await flushLitUpdatesDeep(child);
      }
    }
  }
)";

std::optional<content::EvalJsResult> EvalNonNullResult(
    content::WebContents* web_contents,
    std::string_view script) {
  content::EvalJsResult result = content::EvalJs(web_contents, script);
  if (!result.is_ok() || result.is_none()) {
    return std::nullopt;
  }
  return result;
}

// Matches the primary button/chip element inside a WebUI toolbar control's
// shadow root regardless of element id (such as `#button`, `#chip`, or none).
constexpr char kButtonSelector[] =
    "toolbar-chip-button, cr-icon-button, button";

// Wraps a JS `({el, chip, inner}) => ...` function so button helpers share
// two-level button/chip shadow-root lookup without repeating it per method.
std::string WithButtonElements(std::string_view fn_js) {
  return base::StrCat(
      {"el => {"
       "  const chip = el.shadowRoot?.querySelector('",
       kButtonSelector,
       "') ?? el;"
       "  const inner = chip.shadowRoot?.querySelector('",
       kButtonSelector,
       "') ?? chip;"
       "  return (",
       fn_js, ")({el, chip, inner});}"});
}

}  // namespace

const char kFindDeepJS[] = R"(
  function findDeep(root, selectorOrPredicate) {
    if (!root) return null;
    if (typeof selectorOrPredicate === 'string') {
      if (root.matches?.(selectorOrPredicate)) return root;
      const found = root.querySelector(selectorOrPredicate) ||
                    root.shadowRoot?.querySelector(selectorOrPredicate);
      if (found) return found;
    } else if (selectorOrPredicate(root)) {
      return root;
    }
    const children = [
      ...(root.children || []),
      ...(root.shadowRoot ? Array.from(root.shadowRoot.children) : []),
    ];
    for (const child of children) {
      const found = findDeep(child, selectorOrPredicate);
      if (found) return found;
    }
    return null;
  }
)";

const char kGetSubtreeAnimationsJS[] = R"(
  function getSubtreeAnimations(root) {
    if (!root) return [];
    const anims = [];
    if (root.getAnimations) {
      anims.push(...(root.nodeType === Node.ELEMENT_NODE
                         ? root.getAnimations({subtree: true})
                         : root.getAnimations()));
    }
    function traverseShadowRoots(node) {
      if (node.shadowRoot) {
        anims.push(...node.shadowRoot.getAnimations());
        for (const child of node.shadowRoot.children) {
          traverseShadowRoots(child);
        }
      }
      for (const child of (node.children || [])) {
        traverseShadowRoots(child);
      }
    }
    traverseShadowRoots(root);
    return Array.from(new Set(anims));
  }
)";

WebUIElementTestSupport::WebUIElementTestSupport(
    BrowserWindowInterface* browser,
    std::initializer_list<std::string_view> selector_path,
    ui::ElementIdentifier element_id)
    : browser_(browser), element_id_(element_id) {
  if (selector_path.size() == 0) {
    return;
  }
  base::ListValue selectors =
      base::ListValue::with_capacity(selector_path.size());
  for (std::string_view selector : selector_path) {
    selectors.Append(selector);
  }
  eval_preamble_ = content::JsReplace(
      R"(let el = document.querySelector('toolbar-app');
         if (!el) return null;
         if (el.updateComplete) await el.updateComplete;
         for (const sel of $1) {
           el = el.shadowRoot?.querySelector(sel) ?? el.querySelector(sel);
           if (!el) return null;
           if (el.updateComplete) await el.updateComplete;
         }
         const chip = el.shadowRoot?.querySelector($2);
         if (chip?.updateComplete) await chip.updateComplete;)",
      std::move(selectors), kButtonSelector);
}

// static
WebUIElementTestSupport WebUIElementTestSupport::ForTrackedOrMatchingElement(
    BrowserWindowInterface* browser,
    ui::ElementIdentifier element_id,
    std::string find_deep_predicate_js) {
  return WebUIElementTestSupport(browser, element_id,
                                 std::move(find_deep_predicate_js));
}

WebUIElementTestSupport::WebUIElementTestSupport(
    BrowserWindowInterface* browser,
    ui::ElementIdentifier element_id,
    std::string find_deep_predicate_js)
    : browser_(browser),
      element_id_(element_id),
      find_deep_predicate_js_(std::move(find_deep_predicate_js)),
      use_tracked_or_predicate_lookup_(true) {}

WebUIElementTestSupport::WebUIElementTestSupport(
    const WebUIElementTestSupport&) = default;
WebUIElementTestSupport& WebUIElementTestSupport::operator=(
    const WebUIElementTestSupport&) = default;
WebUIElementTestSupport::WebUIElementTestSupport(
    WebUIElementTestSupport&&) noexcept = default;
WebUIElementTestSupport& WebUIElementTestSupport::operator=(
    WebUIElementTestSupport&&) noexcept = default;
WebUIElementTestSupport::~WebUIElementTestSupport() = default;

// static
WebUIToolbarWebView* WebUIElementTestSupport::GetToolbarWebView(
    BrowserWindowInterface* browser) {
  if (!browser) {
    return nullptr;
  }
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser);
  if (!browser_view || !browser_view->toolbar_button_provider()) {
    return nullptr;
  }
  return browser_view->toolbar_button_provider()
      ->GetWebUIToolbarViewForTesting();
}

// static
content::WebContents* WebUIElementTestSupport::GetToolbarWebContents(
    BrowserWindowInterface* browser) {
  WebUIToolbarWebView* const toolbar_view = GetToolbarWebView(browser);
  if (!toolbar_view || !toolbar_view->GetWebViewForTesting()) {
    return nullptr;
  }
  return toolbar_view->GetWebViewForTesting()->web_contents();
}

// static
ui::ElementContext WebUIElementTestSupport::GetElementContext(
    BrowserWindowInterface* browser) {
  if (!browser) {
    return ui::ElementContext();
  }
  if (BrowserElements* const browser_elements =
          BrowserElements::From(browser)) {
    return browser_elements->GetContext();
  }
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser);
  return browser_view
             ? views::ElementTrackerViews::GetContextForView(browser_view)
             : ui::ElementContext();
}

// static
ui::TrackedElement* WebUIElementTestSupport::GetTrackedElement(
    BrowserWindowInterface* browser,
    ui::ElementIdentifier element_id) {
  if (!browser || !element_id) {
    return nullptr;
  }
  if (BrowserElements* const browser_elements =
          BrowserElements::From(browser)) {
    return browser_elements->GetElement(element_id);
  }
  const ui::ElementContext context = GetElementContext(browser);
  return context
             ? ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
                   element_id, context)
             : nullptr;
}

// static
bool WebUIElementTestSupport::IsElementVisible(
    BrowserWindowInterface* browser,
    ui::ElementIdentifier element_id) {
  if (!element_id) {
    return false;
  }
  const ui::ElementContext context = GetElementContext(browser);
  return context && ui::ElementTracker::GetElementTracker()->IsElementVisible(
                        element_id, context);
}

// static
ui::TrackedElement* WebUIElementTestSupport::WaitForElementShown(
    BrowserWindowInterface* browser,
    ui::ElementIdentifier element_id) {
  if (!element_id) {
    return nullptr;
  }
  const ui::ElementContext context = GetElementContext(browser);
  if (!context) {
    return nullptr;
  }
  ui::ElementTracker* const tracker = ui::ElementTracker::GetElementTracker();
  if (ui::TrackedElement* const existing =
          tracker->GetFirstMatchingElement(element_id, context)) {
    return existing;
  }
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  const auto subscription = tracker->AddElementShownCallback(
      element_id, context,
      base::IgnoreArgs<ui::TrackedElement*>(run_loop.QuitClosure()));
  run_loop.Run();
  return tracker->GetFirstMatchingElement(element_id, context);
}

// static
bool WebUIElementTestSupport::WaitForElementHidden(
    BrowserWindowInterface* browser,
    ui::ElementIdentifier element_id) {
  if (!element_id) {
    return false;
  }
  const ui::ElementContext context = GetElementContext(browser);
  if (!context) {
    return false;
  }
  ui::ElementTracker* const tracker = ui::ElementTracker::GetElementTracker();
  if (!tracker->IsElementVisible(element_id, context)) {
    return true;
  }
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  const auto subscription = tracker->AddElementHiddenCallback(
      element_id, context,
      base::IgnoreArgs<ui::TrackedElement*>(run_loop.QuitClosure()));
  run_loop.Run();
  return !tracker->IsElementVisible(element_id, context);
}

// static
void WebUIElementTestSupport::PressTrackedElement(
    BrowserWindowInterface* browser,
    ui::TrackedElement* element,
    ui::test::InteractionTestUtil::InputType input_type) {
  ASSERT_TRUE(element);
  const bool is_webui = element->IsA<ui::TrackedElementWebUI>();
  ui::test::InteractionTestUtil test_util;
  test_util.AddSimulator(
      std::make_unique<views::test::InteractionTestUtilSimulatorViews>());
  test_util.AddSimulator(
      std::make_unique<ui::InteractionTestUtilSimulatorWebUI>());
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            test_util.PressButton(element, input_type));
  if (is_webui) {
    EXPECT_TRUE(FlushToolbarPipes(browser));
  }
}

// static
::testing::AssertionResult WebUIElementTestSupport::FlushToolbarPipes(
    BrowserWindowInterface* browser) {
  WebUIToolbarWebView* const toolbar = GetToolbarWebView(browser);
  if (!toolbar) {
    return ::testing::AssertionFailure() << "no WebUI toolbar";
  }
  WebUIToolbarUI* const toolbar_ui = toolbar->GetWebUIToolbarUIForTesting();
  if (!toolbar_ui || !toolbar_ui->is_initialized()) {
    return ::testing::AssertionFailure() << "WebUI toolbar is not bound";
  }

  // Send any state push coalesced into a pending task before flushing Mojo.
  toolbar->FlushPendingToolbarState();
  toolbar_ui->FlushToolbarUIObserversForTesting();

  // Flush WebUI->browser via the page's BrowserProxy so both Mojo service
  // pipes used by the toolbar UI are round-tripped.
  static constexpr char kFlushJS[] = R"((async () => {
    const app = document.querySelector('toolbar-app');
    if (!app) {
      throw new Error('toolbar-app not found');
    }
    await Promise.all([
      app.browserProxyForTesting.flushBrowserControlsHandlerForTesting(),
      app.browserProxyForTesting.flushToolbarUiHandlerForTesting(),
    ]);
  })())";
  content::WebContents* const web_contents = GetToolbarWebContents(browser);
  if (!web_contents) {
    return ::testing::AssertionFailure() << "no WebUI toolbar WebContents";
  }
  return content::ExecJs(web_contents, kFlushJS);
}

// static
::testing::AssertionResult WebUIElementTestSupport::FinishAnimations(
    content::WebContents* web_contents,
    std::string_view custom_wait_js) {
  if (!web_contents) {
    return ::testing::AssertionFailure() << "web_contents is null";
  }
  const std::string wrapped_wait_js =
      custom_wait_js.empty() ? std::string()
                             : base::StrCat({"await (async () => {\n",
                                             custom_wait_js, "\n})();\n"});
  const std::string script =
      base::StrCat({"(async () => {\n", kFindDeepJS, "\n",
                    kGetSubtreeAnimationsJS, "\n", wrapped_wait_js,
                    R"(
        // Await an animation frame so that style and layout calculations run,
        // ensuring any CSS transitions triggered by the preceding state changes
        // or Lit renders are instantiated before we query animations.
        await new Promise(resolve => requestAnimationFrame(resolve));
        const anims = getSubtreeAnimations(document);
        for (const anim of anims) {
          try {
            anim.finish();
          } catch (e) {
            if (e?.name !== 'InvalidStateError') {
              throw e;
            }
            // `anim.finish()` throws `InvalidStateError` when `playbackRate` is
            // 0 or the target effect end is infinite (such as infinite spin
            // loaders). Fast-forward `currentTime` to one computed iteration
            // duration when finite on a `DocumentTimeline`.
            const duration = anim.effect?.getComputedTiming()?.duration;
            if (typeof duration === 'number' && Number.isFinite(duration) &&
                (!anim.timeline || anim.timeline instanceof DocumentTimeline)) {
              anim.currentTime = duration;
            }
          }
        }
        // Await a final animation frame so layout updates after fast-forwarding
        // animations are committed and painted.
        await new Promise(resolve => requestAnimationFrame(resolve));
      )",
                    "})()"});
  return content::ExecJs(web_contents, script);
}

content::WebContents* WebUIElementTestSupport::GetWebContents() const {
  return GetToolbarWebContents(browser_);
}

ui::TrackedElement* WebUIElementTestSupport::GetTrackedElement() const {
  return GetTrackedElement(browser_, element_id_);
}

ui::TrackedElementWebUI* WebUIElementTestSupport::GetTrackedWebUIElement()
    const {
  ui::TrackedElement* const element = GetTrackedElement();
  return element ? element->AsA<ui::TrackedElementWebUI>() : nullptr;
}

bool WebUIElementTestSupport::IsElementTrackedVisible() const {
  return IsElementVisible(browser_, element_id_);
}

bool WebUIElementTestSupport::WaitForVisible() const {
  return WaitForElementShown(browser_, element_id_) != nullptr;
}

bool WebUIElementTestSupport::WaitForHidden() const {
  return WaitForElementHidden(browser_, element_id_);
}

std::optional<content::EvalJsResult> WebUIElementTestSupport::EvalOnElement(
    std::string_view element_fn_js) const {
  content::WebContents* const web_contents = GetWebContents();
  if (!web_contents) {
    return std::nullopt;
  }

  if (!use_tracked_or_predicate_lookup_) {
    if (eval_preamble_.empty()) {
      return std::nullopt;
    }
    const std::string script =
        base::StrCat({"(async () => {\n", eval_preamble_, "\nreturn await (",
                      element_fn_js, ")(el);\n})()"});
    return EvalNonNullResult(web_contents, script);
  }

  ui::TrackedElementWebUI* const tracked_el = GetTrackedWebUIElement();
  if (!tracked_el && find_deep_predicate_js_.empty()) {
    return std::nullopt;
  }

  std::string tracked_lookup_js;
  if (tracked_el) {
    tracked_lookup_js = content::JsReplace(
        R"(el = window._trackedElementManager?.getElementWithId({
             nativeIdentifier: $1,
             secondaryIdentifier: $2,
           })?.element ?? null;)",
        tracked_el->identifier().GetName(),
        tracked_el->GetSecondaryIdentifier());
  }

  std::string fallback_lookup_js;
  if (!find_deep_predicate_js_.empty()) {
    fallback_lookup_js =
        base::StrCat({"if (!el) {\n"
                      "  el = findDeep(document.body, ",
                      find_deep_predicate_js_,
                      ");\n"
                      "}"});
  }

  const std::string script = base::StrCat(
      {"(async () => {\n", find_deep_predicate_js_.empty() ? "" : kFindDeepJS,
       "\n", kFlushLitUpdatesDeepJS,
       "\nconst app = document.querySelector('toolbar-app');"
       "\nawait flushLitUpdatesDeep(app);"
       "\nlet el = null;\n",
       tracked_lookup_js, "\n", fallback_lookup_js,
       "\nif (!el) return null;"
       "\nif (el.updateComplete) await el.updateComplete;"
       "\nconst chip = el.shadowRoot?.querySelector('#button');"
       "\nif (chip?.updateComplete) await chip.updateComplete;"
       "\nreturn await (",
       element_fn_js, ")(el);\n})()"});
  return EvalNonNullResult(web_contents, script);
}

bool WebUIElementTestSupport::EvalBool(std::string_view element_fn_js,
                                       bool default_value) const {
  const std::optional<content::EvalJsResult> result =
      EvalOnElement(element_fn_js);
  return (result && result->is_bool()) ? result->ExtractBool() : default_value;
}

int WebUIElementTestSupport::EvalInt(std::string_view element_fn_js,
                                     int default_value) const {
  const std::optional<content::EvalJsResult> result =
      EvalOnElement(element_fn_js);
  return (result && result->is_int()) ? result->ExtractInt() : default_value;
}

std::optional<double> WebUIElementTestSupport::EvalDouble(
    std::string_view element_fn_js) const {
  const std::optional<content::EvalJsResult> result =
      EvalOnElement(element_fn_js);
  if (result && (result->is_double() || result->is_int())) {
    return result->ExtractDouble();
  }
  return std::nullopt;
}

std::string WebUIElementTestSupport::EvalString(
    std::string_view element_fn_js) const {
  const std::optional<content::EvalJsResult> result =
      EvalOnElement(element_fn_js);
  if (result && result->is_string()) {
    return result->ExtractString();
  }
  return std::string();
}

std::u16string WebUIElementTestSupport::EvalU16String(
    std::string_view element_fn_js) const {
  return base::UTF8ToUTF16(EvalString(element_fn_js));
}

bool WebUIElementTestSupport::IsPresentInDom() const {
  return EvalBool("el => !!el");
}

bool WebUIElementTestSupport::IsButtonEnabled() const {
  return EvalBool(WithButtonElements(
      "({chip, inner}) => !inner.disabled && !chip.disabled"));
}

bool WebUIElementTestSupport::HasButtonAttribute(
    std::string_view attribute_name) const {
  return EvalBool(WithButtonElements(
      content::JsReplace("({chip}) => chip.hasAttribute($1)", attribute_name)));
}

std::string WebUIElementTestSupport::GetAriaLabel() const {
  return EvalString(WithButtonElements(
      "({chip, inner}) => inner.getAttribute('aria-label') || chip.ariaLabel "
      "|| ''"));
}

std::string WebUIElementTestSupport::GetAriaDescription() const {
  return EvalString(WithButtonElements(
      "({chip, inner}) => inner.getAttribute('aria-description') || "
      "chip.ariaDescription || ''"));
}

std::string WebUIElementTestSupport::GetTooltipText() const {
  return EvalString(WithButtonElements(
      "({el, chip, inner}) => inner.title || chip.tooltip || "
      "el.state?.tooltip || ''"));
}

std::u16string WebUIElementTestSupport::GetText() const {
  return EvalU16String(
      "el => (el.shadowRoot?.querySelector('#text, #label, #message')"
      "?.textContent ?? '').trim()");
}

SkColor WebUIElementTestSupport::GetComputedColor(std::string_view css_property,
                                                  SkColor fallback) const {
  const std::string css_color = EvalString(WithButtonElements(
      content::JsReplace("({inner}) => window.getComputedStyle(inner)[$1] ?? "
                         "''",
                         css_property)));
  SkColor parsed = fallback;
  if (content::ParseCssColorString(css_color, &parsed)) {
    return parsed;
  }
  ADD_FAILURE() << "Failed to resolve computed CSS color for property: "
                << css_property;
  return fallback;
}

bool WebUIElementTestSupport::IsAnimating() const {
  return EvalBool(base::StrCat({"el => {\n", kGetSubtreeAnimationsJS,
                                "\nreturn getSubtreeAnimations(el).some("
                                "a => a.playState === 'running');\n}"}));
}

bool WebUIElementTestSupport::Click() const {
  return EvalBool(
      WithButtonElements("({inner}) => { inner.click(); return true; }"));
}

bool WebUIElementTestSupport::RightClick() const {
  return EvalBool(WithButtonElements(
      "({chip}) => { chip.dispatchEvent(new MouseEvent('contextmenu', "
      "{button: 2, bubbles: true, composed: true})); return true; }"));
}

bool WebUIElementTestSupport::Focus() const {
  return EvalBool(
      WithButtonElements("({chip}) => { chip.focus(); return true; }"));
}
