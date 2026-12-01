// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TOOLBAR_TEST_SUPPORT_WEBUI_ELEMENT_TEST_SUPPORT_H_
#define CHROME_BROWSER_UI_VIEWS_TOOLBAR_TEST_SUPPORT_WEBUI_ELEMENT_TEST_SUPPORT_H_

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/interaction_test_util.h"

class BrowserWindowInterface;
class WebUIToolbarWebView;

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class TrackedElement;
class TrackedElementWebUI;
}  // namespace ui

// JavaScript snippet defining `findDeep(root, selectorOrPredicate)` to search
// through open Shadow DOM trees to find an element matching either a CSS
// selector string or a predicate function.
extern const char kFindDeepJS[];

// JavaScript helper defining `getSubtreeAnimations(root)` to collect active
// Web Animations across `root` (including pseudo-elements) and any nested open
// Shadow DOM trees.
extern const char kGetSubtreeAnimationsJS[];

// Shared helper for locating, waiting on, interacting with, and reading DOM or
// computed style properties from a WebUI toolbar element in `TestAccessor`s.
class WebUIElementTestSupport {
 public:
  // Targets an element reached by traversing `selector_path` across Shadow DOM
  // roots starting from `toolbar-app`, optionally paired with `element_id`.
  WebUIElementTestSupport(
      BrowserWindowInterface* browser,
      std::initializer_list<std::string_view> selector_path,
      ui::ElementIdentifier element_id = ui::ElementIdentifier());

  // Targets an element resolved via `element_id` in `TrackedElementManager`,
  // falling back to `findDeep(document.body, <find_deep_predicate_js>)` while
  // TrackedElements support for page actions (crbug.com/526715177) is pending.
  static WebUIElementTestSupport ForTrackedOrMatchingElement(
      BrowserWindowInterface* browser,
      ui::ElementIdentifier element_id,
      std::string find_deep_predicate_js = "");

  WebUIElementTestSupport(const WebUIElementTestSupport&);
  WebUIElementTestSupport& operator=(const WebUIElementTestSupport&);
  WebUIElementTestSupport(WebUIElementTestSupport&&) noexcept;
  WebUIElementTestSupport& operator=(WebUIElementTestSupport&&) noexcept;
  ~WebUIElementTestSupport();

  // Returns the `WebUIToolbarWebView` or its `WebContents` for `browser`, or
  // `nullptr` when the WebUI toolbar is not present.
  static WebUIToolbarWebView* GetToolbarWebView(
      BrowserWindowInterface* browser);
  static content::WebContents* GetToolbarWebContents(
      BrowserWindowInterface* browser);

  // Queries or waits on `ElementTracker` state for `element_id` in `browser`.
  static ui::ElementContext GetElementContext(BrowserWindowInterface* browser);
  static ui::TrackedElement* GetTrackedElement(
      BrowserWindowInterface* browser,
      ui::ElementIdentifier element_id);
  static bool IsElementVisible(BrowserWindowInterface* browser,
                               ui::ElementIdentifier element_id);
  static ui::TrackedElement* WaitForElementShown(
      BrowserWindowInterface* browser,
      ui::ElementIdentifier element_id);
  [[nodiscard]] static bool WaitForElementHidden(
      BrowserWindowInterface* browser,
      ui::ElementIdentifier element_id);

  // Presses `element` (Views or WebUI) and flushes WebUI toolbar Mojo pipes
  // when `element` is backed by `ui::TrackedElementWebUI`.
  static void PressTrackedElement(
      BrowserWindowInterface* browser,
      ui::TrackedElement* element,
      ui::test::InteractionTestUtil::InputType input_type =
          ui::test::InteractionTestUtil::InputType::kMouse);

  // Flushes pending C++->WebUI state pushes and WebUI->C++ service messages.
  // Use only when there is no observable state change to wait for instead.
  [[nodiscard]] static ::testing::AssertionResult FlushToolbarPipes(
      BrowserWindowInterface* browser);

  // Fast-forwards and finishes all active animations across `web_contents`,
  // optionally awaiting `custom_wait_js` first (with `findDeep` in scope).
  [[nodiscard]] static ::testing::AssertionResult FinishAnimations(
      content::WebContents* web_contents,
      std::string_view custom_wait_js = "");

  // Queries or waits on the tracked element configured at construction.
  content::WebContents* GetWebContents() const;
  ui::TrackedElement* GetTrackedElement() const;
  ui::TrackedElementWebUI* GetTrackedWebUIElement() const;
  bool IsElementTrackedVisible() const;
  [[nodiscard]] bool WaitForVisible() const;
  [[nodiscard]] bool WaitForHidden() const;

  // Evaluates `element_fn_js` (a JS `(el) => ...` or `async (el) => ...`
  // function) on the target DOM element after awaiting pending Lit updates.
  // Returns `std::nullopt` if the target element is not found, if JS
  // evaluation fails, or if `element_fn_js` returns `null` or `undefined`.
  std::optional<content::EvalJsResult> EvalOnElement(
      std::string_view element_fn_js) const;

  // Typed `EvalOnElement()` wrappers returning `default_value` if
  // `EvalOnElement()` returns `std::nullopt` or a value of another type.
  bool EvalBool(std::string_view element_fn_js,
                bool default_value = false) const;
  int EvalInt(std::string_view element_fn_js, int default_value = -1) const;

  // Evaluates `element_fn_js` as a double, returning `std::nullopt` if
  // `EvalOnElement()` returns `std::nullopt` or a non-numeric value.
  std::optional<double> EvalDouble(std::string_view element_fn_js) const;

  // Evaluates `element_fn_js` as a string, returning an empty string if
  // `EvalOnElement()` returns `std::nullopt` or a non-string value.
  std::string EvalString(std::string_view element_fn_js) const;
  std::u16string EvalU16String(std::string_view element_fn_js) const;

  // Queries standard WebUI toolbar button/chip DOM properties and styles.
  bool IsPresentInDom() const;
  bool IsButtonEnabled() const;
  bool HasButtonAttribute(std::string_view attribute_name) const;
  std::string GetAriaLabel() const;
  std::string GetAriaDescription() const;
  std::string GetTooltipText() const;
  std::u16string GetText() const;
  SkColor GetComputedColor(std::string_view css_property,
                           SkColor fallback = SK_ColorTRANSPARENT) const;

  // Returns true if any Web Animation in this element's subtree (including
  // pseudo-elements and nested open Shadow DOM trees) is currently running,
  // or false if the element is not found.
  bool IsAnimating() const;

  // Performs common DOM interactions on the inner button element.
  bool Click() const;
  bool RightClick() const;
  bool Focus() const;

 private:
  // Constructs an instance resolved via `TrackedElementManager` and/or
  // `findDeep` for `ForTrackedOrMatchingElement()`.
  WebUIElementTestSupport(BrowserWindowInterface* browser,
                          ui::ElementIdentifier element_id,
                          std::string find_deep_predicate_js);

  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  // Precomputed JS preamble traversing `selector_path` from `toolbar-app` and
  // awaiting Lit updates; empty when constructed with an empty selector path.
  std::string eval_preamble_;
  ui::ElementIdentifier element_id_;
  // Optional JS predicate passed to `findDeep(document.body, ...)` when
  // `use_tracked_or_predicate_lookup_` is true and tracked lookup misses.
  std::string find_deep_predicate_js_;
  // When true, `EvalOnElement()` resolves the target via
  // `TrackedElementManager` (falling back to `find_deep_predicate_js_`)
  // instead of `eval_preamble_`.
  bool use_tracked_or_predicate_lookup_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TOOLBAR_TEST_SUPPORT_WEBUI_ELEMENT_TEST_SUPPORT_H_
