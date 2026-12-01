// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/strings/stringprintf.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/page_action/page_action_model.h"
#include "chrome/browser/ui/page_action/page_action_properties_provider.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/page_action/page_action_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/page_action/webui_page_action_control.h"
#include "chrome/browser/ui/views/page_action/webui_page_action_view.h"
#include "chrome/browser/ui/views/toolbar/test_support/webui_element_test_support.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "content/public/common/color_parser.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/action_id.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

namespace page_actions {

// Note: `kFindDeepJS` is defined in `webui_element_test_support.h` for
// traversing shadow DOM trees to find an element matching a CSS selector or
// predicate.

PageActionTestAccessor::PageActionTestAccessor(BrowserWindowInterface* browser,
                                               actions::ActionId action_id)
    : browser_(browser), action_id_(action_id) {}

PageActionTestAccessor::~PageActionTestAccessor() = default;

page_actions::PageActionViewInterface* PageActionTestAccessor::GetInterface()
    const {
  if (!browser_) {
    return nullptr;
  }
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  if (!browser_view || !browser_view->toolbar_button_provider()) {
    return nullptr;
  }
  return browser_view->toolbar_button_provider()->GetPageActionViewInterface(
      action_id_);
}

page_actions::WebUIPageActionControl*
PageActionTestAccessor::GetWebUIPageActionControl() const {
  if (!browser_) {
    return nullptr;
  }
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  if (!browser_view || !browser_view->toolbar_button_provider()) {
    return nullptr;
  }
  if (features::IsWebUILocationBarEnabled()) {
    if (auto* const webui_view = browser_view->toolbar_button_provider()
                                     ->GetWebUIToolbarViewForTesting()) {
      if (auto* const loc_bar = webui_view->GetLocationBar()) {
        return &loc_bar->page_action_control();
      }
    }
  }
  return nullptr;
}

const page_actions::PageActionModelInterface* PageActionTestAccessor::GetModel()
    const {
  if (auto* const control = GetWebUIPageActionControl()) {
    return control->GetObservedModel(action_id_);
  }
  return nullptr;
}

page_actions::PageActionView* PageActionTestAccessor::GetPageActionView()
    const {
  if (GetWebUIPageActionControl()) {
    return nullptr;
  }
  auto* interface_ptr = GetInterface();
  if (!interface_ptr) {
    return nullptr;
  }
  return static_cast<page_actions::PageActionView*>(interface_ptr);
}

ui::TrackedElementWebUI* PageActionTestAccessor::GetTrackedElement() const {
  if (!browser_) {
    return nullptr;
  }
  PageActionPropertiesProvider provider;
  if (!provider.Contains(action_id_)) {
    return nullptr;
  }
  ui::ElementIdentifier element_id =
      provider.GetProperties(action_id_).element_identifier;
  if (!element_id) {
    return nullptr;
  }
  BrowserElements* browser_elements = BrowserElements::From(browser_);
  if (!browser_elements) {
    return nullptr;
  }
  ui::TrackedElement* element = browser_elements->GetElement(element_id);
  if (!element) {
    return nullptr;
  }
  return element->AsA<ui::TrackedElementWebUI>();
}

views::View* PageActionTestAccessor::GetView() const {
  return GetPageActionView();
}

content::WebContents* PageActionTestAccessor::GetWebContents() const {
  if (!browser_) {
    return nullptr;
  }
  auto* const browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  if (!browser_view || !browser_view->toolbar_button_provider()) {
    return nullptr;
  }
  WebUIToolbarWebView* webui_view =
      browser_view->toolbar_button_provider()->GetWebUIToolbarViewForTesting();
  if (!webui_view || !webui_view->GetWebViewForTesting()) {
    return nullptr;
  }
  return webui_view->GetWebViewForTesting()->web_contents();
}

std::optional<content::EvalJsResult>
PageActionTestAccessor::EvaluateWebUIResult(
    std::string_view element_fn_js) const {
  if (auto* tracked_el = GetTrackedElement()) {
    if (content::WebContents* contents = GetWebContents()) {
      const std::string script = base::StringPrintf(
          R"((() => {
            const manager = window._trackedElementManager;
            if (!manager) return null;
            const tracked = manager.getElementWithId({
              nativeIdentifier: "%s",
              secondaryIdentifier: "%s"
            });
            if (!tracked || !tracked.element) return null;
            const el = tracked.element;
            return (%s)(el);
          })())",
          tracked_el->identifier().GetName().c_str(),
          tracked_el->GetSecondaryIdentifier().c_str(),
          std::string(element_fn_js).c_str());
      content::EvalJsResult result = content::EvalJs(contents, script);
      if (result.is_ok() && !result.is_none()) {
        return result;
      }
    }
  }
  // TODO(crbug.com/526715177): Remove this fallback once support for
  // TrackedElements in page actions is implemented.
  content::WebContents* contents = GetWebContents();
  if (contents) {
    const int action_id_int = static_cast<int>(
        webui_toolbar::ActionIdToMojomPageActionId(action_id_));
    const std::string script = base::StringPrintf(
        R"((() => {
          %s
          const el = findDeep(document.body,
                              e => e.state?.pageActionId === %d);
          if (!el) return null;
          return (%s)(el);
        })())",
        kFindDeepJS, action_id_int, std::string(element_fn_js).c_str());
    content::EvalJsResult result = content::EvalJs(contents, script);
    if (result.is_ok() && !result.is_none()) {
      return result;
    }
  }
  return std::nullopt;
}

bool PageActionTestAccessor::EvaluateWebUI(
    std::string_view element_predicate_js) const {
  const auto result = EvaluateWebUIResult(element_predicate_js);
  return result && result->is_bool() && result->ExtractBool();
}

std::optional<std::string> PageActionTestAccessor::EvaluateWebUIString(
    std::string_view element_extractor_js) const {
  const auto result = EvaluateWebUIResult(element_extractor_js);
  if (result && result->is_string()) {
    return result->ExtractString();
  }
  return std::nullopt;
}

std::optional<double> PageActionTestAccessor::EvaluateWebUIDouble(
    std::string_view element_extractor_js) const {
  const auto result = EvaluateWebUIResult(element_extractor_js);
  if (result && (result->is_double() || result->is_int())) {
    return result->ExtractDouble();
  }
  return std::nullopt;
}

bool PageActionTestAccessor::GetVisible() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetVisible();
  }
  if (const auto* model = GetModel()) {
    return model->GetVisible();
  }
  return EvaluateWebUI(
      "(el) => !el.hidden && window.getComputedStyle(el).display !== 'none'");
}

bool PageActionTestAccessor::ShouldShowSuggestionChip() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetVisible() && pav->IsChipVisible();
  }
  if (const auto* model = GetModel()) {
    return model->GetVisible() && model->ShouldShowSuggestionChip();
  }
  return EvaluateWebUI(
      R"((el) => {
        if (el.hidden || window.getComputedStyle(el).display === 'none') {
          return false;
        }
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        return !!chipBtn && chipBtn.hasAttribute('has-label');
      })");
}

bool PageActionTestAccessor::IsChipShowing() const {
  if (GetPageActionView()) {
    return ShouldShowSuggestionChip() && !IsAnimating();
  }
  if (const auto* model = GetModel()) {
    return model->GetVisible() && model->IsChipShowing();
  }
  return EvaluateWebUI(
      R"((el) => {
        if (el.hidden || window.getComputedStyle(el).display === 'none') {
          return false;
        }
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        return !!chipBtn && chipBtn.hasAttribute('has-label');
      })");
}

bool PageActionTestAccessor::IsIconVisible() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetVisible() && !pav->IsChipVisible();
  }
  if (const auto* model = GetModel()) {
    return model->GetVisible() && !model->ShouldShowSuggestionChip();
  }
  return EvaluateWebUI(
      R"((el) => {
        if (el.hidden || window.getComputedStyle(el).display === 'none') {
          return false;
        }
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        return !!chipBtn && !chipBtn.hasAttribute('has-label');
      })");
}

bool PageActionTestAccessor::HasFocus() const {
  if (auto* pav = GetPageActionView()) {
    return pav->HasFocus();
  }

  return EvaluateWebUI("(el) => el.matches(':focus')");
}

bool PageActionTestAccessor::IsLabelVisible() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetVisible() && pav->IsChipVisible() &&
           pav->GetLabelForTesting()->width() != 0;
  }
  return EvaluateWebUI(
      R"((el) => {
        if (el.hidden || window.getComputedStyle(el).display === 'none') {
          return false;
        }
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        if (!chipBtn || !chipBtn.hasAttribute('has-label')) {
          return false;
        }
        const textSpan = chipBtn.querySelector('#text');
        if (!textSpan) {
          return false;
        }
        return textSpan.getBoundingClientRect().width > 0;
      })");
}

bool PageActionTestAccessor::IsAtMinimumSize() const {
  if (auto* pav = GetPageActionView()) {
    return pav->size() == pav->GetMinimumSize();
  }
  return EvaluateWebUI(
      R"((el) => {
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        if (!chipBtn) return true;
        const btn = chipBtn.shadowRoot
            ? chipBtn.shadowRoot.querySelector('#button')
            : chipBtn;
        const rect = btn.getBoundingClientRect();
        return rect.width <= rect.height;
      })");
}

bool PageActionTestAccessor::IsIconCentered() const {
  if (auto* pav = GetPageActionView()) {
    const auto* const image_container = pav->GetImageContainerView();
    return image_container->x() ==
           pav->width() - image_container->bounds().right();
  }
  return EvaluateWebUI(
      R"((el) => {
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        if (!chipBtn) return true;
        const btn = chipBtn.shadowRoot
            ? chipBtn.shadowRoot.querySelector('#button')
            : chipBtn;
        const icon = chipBtn.querySelector('#icon');
        if (!icon) return true;
        const btnRect = btn.getBoundingClientRect();
        const iconRect = icon.getBoundingClientRect();
        const leftGap = iconRect.left - btnRect.left;
        const rightGap = btnRect.right - iconRect.right;
        return Math.abs(leftGap - rightGap) <= 1;
      })");
}

bool PageActionTestAccessor::IsAnimating() const {
  if (auto* pav = GetPageActionView()) {
    return pav->is_animating_label();
  }
  return EvaluateWebUI(
      R"((el) => {
        const getAllAnims = (root) => {
          const anims = [];
          const traverse = (node) => {
            if (!node) return;
            if (node.shadowRoot) traverse(node.shadowRoot);
            if (node.getAnimations) anims.push(...node.getAnimations());
            for (const child of (node.children || [])) {
              traverse(child);
            }
          };
          traverse(root);
          return anims;
        };
        return getAllAnims(el).some(a => a.playState === 'running');
      })");
}

bool PageActionTestAccessor::HasIconHighlight() const {
  if (auto* pav = GetPageActionView()) {
    return views::InkDrop::Get(pav)->GetInkDrop()->GetTargetInkDropState() ==
           views::InkDropState::ACTIVATED;
  }

  return EvaluateWebUI(
      R"((el) => {
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        return !!chipBtn && chipBtn.hasAttribute('is-menu-open');
      })");
}

std::u16string PageActionTestAccessor::GetText() const {
  if (!ShouldShowSuggestionChip()) {
    return std::u16string();
  }
  if (auto* pav = GetPageActionView()) {
    return std::u16string(pav->GetText());
  }
  if (const auto* model = GetModel()) {
    return model->GetText();
  }
  const auto text = EvaluateWebUIString(
      R"((el) => {
        const textSpan = el.shadowRoot
            ? el.shadowRoot.querySelector('#text')
            : null;
        return (textSpan ? (textSpan.textContent || '') : '').trim();
      })");
  if (text.has_value()) {
    return base::UTF8ToUTF16(*text);
  }
  return std::u16string();
}

std::u16string PageActionTestAccessor::GetTooltipText() const {
  if (auto* interface_ptr = GetInterface()) {
    return interface_ptr->GetTooltipText();
  }
  if (const auto* model = GetModel()) {
    return model->GetTooltipText();
  }
  return std::u16string();
}

std::u16string PageActionTestAccessor::GetAccessibleName() const {
  if (auto* interface_ptr = GetInterface()) {
    return interface_ptr->GetAccessibleName();
  }
  if (const auto* model = GetModel()) {
    return model->GetAccessibleName();
  }
  return std::u16string();
}

SkColor PageActionTestAccessor::GetBackgroundColor() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetBackgroundColorForTesting();
  }
  const std::optional<std::string> color_str = EvaluateWebUIString(
      R"((el) => {
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        if (!chipBtn) return '';
        // toolbar-chip-button paints its background on #background.
        const background = chipBtn.shadowRoot
            ? (chipBtn.shadowRoot.querySelector('#background') || chipBtn)
            : chipBtn;
        return window.getComputedStyle(background).backgroundColor;
      })");
  if (color_str.has_value()) {
    SkColor color;
    if (content::ParseCssColorString(*color_str, &color)) {
      return color;
    }
  }
  return SK_ColorTRANSPARENT;
}

SkColor PageActionTestAccessor::GetForegroundColor() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetForegroundColorForTesting();
  }
  const std::optional<std::string> color_str = EvaluateWebUIString(
      R"((el) => {
        const chipBtn = el.shadowRoot
            ? el.shadowRoot.querySelector('#button')
            : null;
        if (!chipBtn) return '';
        const btn = chipBtn.shadowRoot
            ? (chipBtn.shadowRoot.querySelector('#button') || chipBtn)
            : chipBtn;
        return window.getComputedStyle(btn).color;
      })");
  if (color_str.has_value()) {
    SkColor color;
    if (content::ParseCssColorString(*color_str, &color)) {
      return color;
    }
  }
  return SK_ColorTRANSPARENT;
}

ui::ImageModel PageActionTestAccessor::GetImage() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetImageModel(views::Button::STATE_NORMAL)
        .value_or(ui::ImageModel());
  }
  if (const auto* model = GetModel()) {
    return model->GetImage();
  }
  return ui::ImageModel();
}

ui::TrackedElement* PageActionTestAccessor::GetElement() const {
  if (auto* pav = GetPageActionView()) {
    return views::ElementTrackerViews::GetInstance()->GetElementForView(
        pav, /*assign_temporary_id=*/true);
  }
  return GetTrackedElement();
}

void PageActionTestAccessor::RequestFocus() {
  if (auto* pav = GetPageActionView()) {
    pav->RequestFocus();
    return;
  }
  EvaluateWebUI(
      R"((el) => {
        const btn = el.shadowRoot
            ? (el.shadowRoot.querySelector('#button') || el)
            : el;
        btn.focus();
        return true;
      })");
}

std::optional<size_t> PageActionTestAccessor::GetIndex() const {
  if (auto* pav = GetPageActionView()) {
    if (auto* parent = pav->parent()) {
      return parent->GetIndexOf(pav);
    }
    return std::nullopt;
  }
  if (auto* const control = GetWebUIPageActionControl()) {
    auto states = control->GetPageActionStates();
    for (size_t i = 0; i < states.size(); ++i) {
      if (webui_toolbar::MojomPageActionIdToActionId(
              states[i]->page_action_id) == action_id_) {
        return i;
      }
    }
  }
  return std::nullopt;
}

double PageActionTestAccessor::GetSlideAnimationValue() const {
  if (auto* pav = GetPageActionView()) {
    return pav->GetSlideAnimationForTesting().GetCurrentValue();
  }
  const std::optional<double> progress = EvaluateWebUIDouble(
      R"((el) => {
        const getAllAnims = (root) => {
          const anims = [];
          const traverse = (node) => {
            if (!node) return;
            if (node.shadowRoot) traverse(node.shadowRoot);
            if (node.getAnimations) anims.push(...node.getAnimations());
            for (const child of (node.children || [])) {
              traverse(child);
            }
          };
          traverse(root);
          return anims;
        };
        const anims = getAllAnims(el);
        const running = anims.find(a => a.playState === 'running');
        // For slide-and-crossfade chips, the native slide animation tracks
        // the leading/trailing icon crossfade (see
        // PageActionView::HandleSlideAndCrossfadeTransition()), so the
        // expanded state is `showTrailingIcon` rather than `shouldShowChip`.
        const isSlideAndCrossfade = el.hasAttribute('slide-and-crossfade');
        const isExpandedTarget = isSlideAndCrossfade
            ? Boolean(el.state?.showTrailingIcon)
            : Boolean(el.state?.shouldShowChip);
        if (running) {
          const p = running.effect?.getComputedTiming()?.progress;
          if (p !== null && p !== undefined) {
            return isExpandedTarget ? p : (1.0 - p);
          }
        }
        return isExpandedTarget ? 1.0 : 0.0;
      })");
  return progress.value_or(0.0);
}

void PageActionTestAccessor::FinishAnimation() const {
  if (auto* pav = GetPageActionView()) {
    auto animation = std::make_unique<gfx::AnimationTestApi>(
        &pav->GetSlideAnimationForTesting());
    auto now = base::TimeTicks::Now();
    animation->SetStartTime(now);
    animation->Step(now + base::Minutes(1));
    return;
  }
  if (content::WebContents* contents = GetWebContents()) {
    const int action_id_int = static_cast<int>(
        webui_toolbar::ActionIdToMojomPageActionId(action_id_));
    const auto* model = GetModel();
    const bool expected_chip = model && model->ShouldShowSuggestionChip();
    const std::string wait_script = base::StringPrintf(
        R"(for (let i = 0; i < %d; ++i) {
             const el = findDeep(document.body,
                                 e => e.state?.pageActionId === %d);
             if (el) {
               if (el.updateComplete) {
                 await el.updateComplete;
               }
               const chipBtn =
                   el.shadowRoot?.querySelector('toolbar-chip-button');
               if (chipBtn && chipBtn.updateComplete) {
                 await chipBtn.updateComplete;
               }
               if (Boolean(el.state?.shouldShowChip) === %s) {
                 break;
               }
             }
             await new Promise(resolve => requestAnimationFrame(resolve));
           })",
        kMaxWebUIWaitFrames, action_id_int, expected_chip ? "true" : "false");
    EXPECT_TRUE(FinishWebUIAnimations(contents, wait_script));
  }
}

void PageActionTestAccessor::Click(page_actions::PageActionTrigger trigger) {
  if (auto* pav = GetPageActionView()) {
    if (trigger == page_actions::PageActionTrigger::kKeyboard) {
      ui::test::TestEvent event(ui::EventType::kKeyPressed);
      views::test::ButtonTestApi(pav).NotifyClick(event);
    } else {
      ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                           gfx::Point(), ui::EventTimeForNow(),
                           ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
      views::test::ButtonTestApi(pav).NotifyClick(event);
    }
    return;
  }
  if (auto* tracked_el = GetTrackedElement()) {
    if (content::WebContents* contents = GetWebContents()) {
      const int click_detail =
          (trigger == page_actions::PageActionTrigger::kMouse) ? 1 : 0;
      const std::string script = base::StringPrintf(
          R"((() => {
            const manager = window._trackedElementManager;
            if (!manager) return false;
            const tracked = manager.getElementWithId({
              nativeIdentifier: "%s",
              secondaryIdentifier: "%s"
            });
            if (!tracked || !tracked.element) return false;
            const el = tracked.element;
            const btn = el.shadowRoot
                ? (el.shadowRoot.querySelector('#button') || el)
                : el;
            const detail = %d;
            if (detail > 0) {
              const bounds = btn.getBoundingClientRect();
              btn.dispatchEvent(new PointerEvent('pointerdown', {
                bubbles: true,
                composed: true,
                button: 0,
                pointerId: 1,
                isPrimary: true,
                buttons: 1,
                clientX: bounds.left + bounds.width / 2,
                clientY: bounds.top + bounds.height / 2,
              }));
              btn.dispatchEvent(new PointerEvent('pointerup', {
                bubbles: true,
                composed: true,
                button: 0,
                pointerId: 1,
                isPrimary: true,
                buttons: 0,
                clientX: bounds.left + bounds.width / 2,
                clientY: bounds.top + bounds.height / 2,
              }));
              btn.dispatchEvent(new MouseEvent('click', {
                bubbles: true,
                composed: true,
                button: 0,
                detail: 1,
                clientX: bounds.left + bounds.width / 2,
                clientY: bounds.top + bounds.height / 2,
              }));
            } else {
              btn.dispatchEvent(new MouseEvent('click', {
                bubbles: true,
                composed: true,
                button: 0,
                detail: 0,
              }));
            }
            return true;
          })())",
          tracked_el->identifier().GetName().c_str(),
          tracked_el->GetSecondaryIdentifier().c_str(), click_detail);
      content::EvalJsResult result = content::EvalJs(contents, script);
      if (result.is_bool() && result.ExtractBool()) {
        return;
      }
    }
  }
  if (auto* const control = GetWebUIPageActionControl()) {
    control->OnPageActionClick(
        webui_toolbar::ActionIdToMojomPageActionId(action_id_), trigger,
        base::DoNothing());
    return;
  }
}

void PageActionTestAccessor::SetSuppressionThreshold(
    base::TimeDelta threshold) {
  // Click suppression for page actions is only implemented by the WebUI
  // toolbar (HighlightTracker in toolbar_button.ts); there is nothing to
  // configure for the Views implementation.
  if (GetWebUIPageActionControl()) {
    EXPECT_TRUE(SetWebUIToolbarClickSuppressionThreshold(browser_, threshold));
  }
}

}  // namespace page_actions
