// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/tracked_element/tracked_element_handler.h"

#include <string>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/debug/crash_logging.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "third_party/blink/public/mojom/frame/viewport_intersection_state.mojom.h"
#include "ui/base/interaction/anchored_dialog_registry.h"
#include "ui/base/interaction/element_highlighter.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/webui/tracked_element/anchored_dialog_registry_webui.h"
#include "ui/webui/tracked_element/element_highlighter_webui.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#endif

namespace ui {

#if !BUILDFLAG(IS_ANDROID)
namespace {

views::WebView* FindWebViewWithContentsRecursive(
    views::View* from_view,
    const content::WebContents* contents) {
  if (!from_view || !contents) {
    return nullptr;
  }
  auto* const web_view = views::AsViewClass<views::WebView>(from_view);
  if (web_view && web_view->web_contents() == contents) {
    return web_view;
  }

  for (views::View* const child_view : from_view->children()) {
    auto* const result = FindWebViewWithContentsRecursive(child_view, contents);
    if (result) {
      return result;
    }
  }

  return nullptr;
}

}  // namespace
#endif

TrackedElementHandler::TrackedElementHandler(
    content::WebUIController* controller)
    : TrackedElementHandler(
          controller->web_ui()->GetWebContents(),
          ui::ElementContext(controller,
                             base::PassKey<TrackedElementHandler>())) {}

TrackedElementHandler::TrackedElementHandler(content::WebContents* web_contents,
                                             ui::ElementContext context)
    : context_(context), receiver_(this) {
  ui::ElementHighlighter::GetElementHighlighter()
      ->MaybeRegisterBackend<ElementHighlighterWebUI>();
  ui::AnchoredDialogRegistry::GetInstance()
      ->MaybeRegisterBackend<AnchoredDialogRegistryWebUI>();

  if (web_contents) {
    Observe(web_contents);
    is_web_contents_visible_ =
        web_contents->GetVisibility() == content::Visibility::VISIBLE;
  }
}

TrackedElementHandler::TrackedElementHandler(
    content::WebContents* web_contents,
    mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
        receiver,
    ui::ElementContext context,
    const std::vector<ui::ElementIdentifier>& identifiers,
    content::RenderFrameHost* render_frame_host)
    : context_(context),
      receiver_(this, std::move(receiver)),
      rfh_id_(render_frame_host ? render_frame_host->GetGlobalId()
                                : content::GlobalRenderFrameHostId()) {
  ui::ElementHighlighter::GetElementHighlighter()
      ->MaybeRegisterBackend<ElementHighlighterWebUI>();
  ui::AnchoredDialogRegistry::GetInstance()
      ->MaybeRegisterBackend<AnchoredDialogRegistryWebUI>();

  if (web_contents) {
    Observe(web_contents);
    is_web_contents_visible_ =
        web_contents->GetVisibility() == content::Visibility::VISIBLE;
  }

  RegisterIdentifiers(identifiers);
}

TrackedElementHandler::~TrackedElementHandler() {
  // Stop observing WebContents and incoming Mojo calls before destroying
  // tracked elements so callbacks fired from `~TrackedElementWebUI()` (for
  // example, closing an anchored bubble and recomputing window occlusion)
  // cannot re-enter this handler while `elements_` is being torn down.
  Observe(nullptr);
  receiver_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
  help_bubble_handler_.reset();

  // Move `elements_` out before destroying its entries so `elements_` is empty
  // and all other handler members (such as `manager_remote_`) remain valid
  // while `~TrackedElementWebUI()` notifies observers.
  MapType<std::string, SecondaryIdentifierMapType> elements_to_destroy;
  elements_.swap(elements_to_destroy);
}

void TrackedElementHandler::BindInterface(
    mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
        receiver) {
  receiver_.Bind(std::move(receiver));
}

void TrackedElementHandler::OnVisibilityChanged(
    content::Visibility new_visibility) {
  const bool visible = new_visibility == content::Visibility::VISIBLE;
  if (visible == is_web_contents_visible_) {
    return;
  }
  is_web_contents_visible_ = visible;
  UpdateAllEffectiveVisibilities();
}

void TrackedElementHandler::RenderFrameDeleted(content::RenderFrameHost* rfh) {
  if (rfh && occluded_subframes_.erase(rfh->GetGlobalId()) > 0) {
    UpdateAllEffectiveVisibilities(
        /*bounds_changed=*/is_subframe_unoccluded());
  }
}

void TrackedElementHandler::OnRemoteSubframeViewportIntersectionStateChanged(
    content::RenderFrameHost* rfh,
    const blink::mojom::ViewportIntersectionState&
        viewport_intersection_state) {
  if (!rfh) {
    return;
  }
  for (content::RenderFrameHost* frame = render_frame_host(); frame;
       frame = frame->GetParentOrOuterDocument()) {
    if (frame == rfh) {
      const bool is_frame_unoccluded =
          !viewport_intersection_state.is_hidden_for_media_playback &&
          viewport_intersection_state.occlusion_state !=
              blink::mojom::FrameOcclusionState::kPossiblyOccluded &&
          (viewport_intersection_state.occlusion_state ==
               blink::mojom::FrameOcclusionState::kUnknown ||
           !viewport_intersection_state.viewport_intersection.IsEmpty());
      if (is_frame_unoccluded) {
        occluded_subframes_.erase(rfh->GetGlobalId());
      } else {
        occluded_subframes_.insert(rfh->GetGlobalId());
      }
      UpdateAllEffectiveVisibilities(/*bounds_changed=*/is_frame_unoccluded);
      return;
    }
  }
}

void TrackedElementHandler::UpdateAllEffectiveVisibilities(
    bool bounds_changed) {
  // This is complicated because it is possible that UpdateEffectiveVisibility
  // could invoke this class's destructor.
  auto weak_ptr = weak_ptr_factory_.GetWeakPtr();
  for (auto& [_, elements] : elements_) {
    for (auto& [_, element] : elements) {
      element->UpdateEffectiveVisibility(bounds_changed);
      if (!weak_ptr) {
        return;
      }
    }
  }
}

void TrackedElementHandler::SetHighlightState(
    TrackedElementWebUI& element,
    bool highlight,
    base::PassKey<TrackedElementWebUI>) {
  if (manager_remote_) {
    manager_remote_->OnElementHighlightChanged(
        tracked_element::mojom::TrackedElementIdentifier::New(
            element.identifier().GetName(), element.GetSecondaryIdentifier()),
        highlight);
  }
}

void TrackedElementHandler::SetHasAnchoredDialog(
    TrackedElementWebUI& element,
    bool has_anchored_dialog,
    base::PassKey<TrackedElementWebUI>) {
  if (manager_remote_) {
    manager_remote_->OnElementAnchoredDialogChanged(
        tracked_element::mojom::TrackedElementIdentifier::New(
            element.identifier().GetName(), element.GetSecondaryIdentifier()),
        has_anchored_dialog);
  }
}

content::RenderFrameHost* TrackedElementHandler::render_frame_host() const {
  return content::RenderFrameHost::FromID(rfh_id_);
}

void TrackedElementHandler::FlushManagerRemoteForTesting() {
  manager_remote_.FlushForTesting();  // IN-TEST
}

bool TrackedElementHandler::ClickElement(
    TrackedElementWebUI& element,
    tracked_element::mojom::InputType input_type) {
  CHECK_IS_TEST();
  if (!manager_remote_) {
    return false;
  }
  bool success = false;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  manager_remote_->ClickElement(
      tracked_element::mojom::TrackedElementIdentifier::New(
          element.identifier().GetName(), element.GetSecondaryIdentifier()),
      input_type,
      base::BindOnce(
          [](bool* success_ptr, base::OnceClosure quit_closure, bool result) {
            *success_ptr = result;
            std::move(quit_closure).Run();
          },
          &success, run_loop.QuitClosure()));
  run_loop.Run();
  return success;
}

bool TrackedElementHandler::FocusElement(TrackedElementWebUI& element) {
  CHECK_IS_TEST();
  if (!manager_remote_) {
    return false;
  }
  bool success = false;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  manager_remote_->FocusElement(
      tracked_element::mojom::TrackedElementIdentifier::New(
          element.identifier().GetName(), element.GetSecondaryIdentifier()),
      base::BindOnce(
          [](bool* success_ptr, base::OnceClosure quit_closure, bool result) {
            *success_ptr = result;
            std::move(quit_closure).Run();
          },
          &success, run_loop.QuitClosure()));
  run_loop.Run();
  return success;
}

bool TrackedElementHandler::SelectTab(TrackedElementWebUI& element,
                                      size_t index) {
  CHECK_IS_TEST();
  if (!manager_remote_) {
    return false;
  }
  bool success = false;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  manager_remote_->SelectTab(
      tracked_element::mojom::TrackedElementIdentifier::New(
          element.identifier().GetName(), element.GetSecondaryIdentifier()),
      index,
      base::BindOnce(
          [](bool* success_ptr, base::OnceClosure quit_closure, bool result) {
            *success_ptr = result;
            std::move(quit_closure).Run();
          },
          &success, run_loop.QuitClosure()));
  run_loop.Run();
  return success;
}

bool TrackedElementHandler::SelectDropdownItem(TrackedElementWebUI& element,
                                               size_t index) {
  CHECK_IS_TEST();
  if (!manager_remote_) {
    return false;
  }
  bool success = false;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  manager_remote_->SelectDropdownItem(
      tracked_element::mojom::TrackedElementIdentifier::New(
          element.identifier().GetName(), element.GetSecondaryIdentifier()),
      index,
      base::BindOnce(
          [](bool* success_ptr, base::OnceClosure quit_closure, bool result) {
            *success_ptr = result;
            std::move(quit_closure).Run();
          },
          &success, run_loop.QuitClosure()));
  run_loop.Run();
  return success;
}

bool TrackedElementHandler::EnterText(
    TrackedElementWebUI& element,
    const std::u16string& text,
    tracked_element::mojom::TextEntryMode mode) {
  CHECK_IS_TEST();
  if (!manager_remote_) {
    return false;
  }
  bool success = false;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  manager_remote_->EnterText(
      tracked_element::mojom::TrackedElementIdentifier::New(
          element.identifier().GetName(), element.GetSecondaryIdentifier()),
      text, mode,
      base::BindOnce(
          [](bool* success_ptr, base::OnceClosure quit_closure, bool result) {
            *success_ptr = result;
            std::move(quit_closure).Run();
          },
          &success, run_loop.QuitClosure()));
  run_loop.Run();
  return success;
}

bool TrackedElementHandler::Confirm(TrackedElementWebUI& element) {
  CHECK_IS_TEST();
  if (!manager_remote_) {
    return false;
  }
  bool success = false;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  manager_remote_->Confirm(
      tracked_element::mojom::TrackedElementIdentifier::New(
          element.identifier().GetName(), element.GetSecondaryIdentifier()),
      base::BindOnce(
          [](bool* success_ptr, base::OnceClosure quit_closure, bool result) {
            *success_ptr = result;
            std::move(quit_closure).Run();
          },
          &success, run_loop.QuitClosure()));
  run_loop.Run();
  return success;
}

void TrackedElementHandler::SetManager(
    mojo::PendingRemote<tracked_element::mojom::TrackedElementManager>
        manager) {
  manager_remote_.reset();
  manager_remote_.Bind(std::move(manager));
}

void TrackedElementHandler::TrackedElementVisibilityChanged(
    tracked_element::mojom::TrackedElementIdentifierPtr id,
    bool visible,
    const gfx::RectF& rect) {
  TrackedElementWebUI* const element =
      GetElement(id, /*create_if_not_present=*/visible);
  if (!element) {
    if (visible) {
      ReportBadMessage(
          "TrackedElementVisibilityChanged(true) for invalid element.", id);
    }
    return;
  }

  std::unique_ptr<TrackedElementWebUI> to_be_discarded;
  if (!visible) {
    // There are a finite and small number of registered `ui::ElementIdentifier`
    // values, so the top-level map of `elements_` stays small regardless of how
    // many elements are created or destroyed.
    //
    // However, since many elements may be created or destroyed in the same
    // WebUI, the size of each secondary ID map is potentially unbounded and
    // could grow with each new element created.
    //
    // To avoid this, and because `ui::TrackedElement` objects aren't guaranteed
    // to stick around after loss of visibility, we delete elements that have
    // lost visibility.

    // Pull the no-longer-visible element out of the map and let it go away at
    // the end of the function, after the visibility is set and callbacks have
    // been called.
    //
    // This ensures that if there are other changes to the map (up to and
    // including another element being created with the same secondary
    // identifier), everything should continue to function as normal.
    auto& secondary_map = elements_[id->native_identifier];
    const auto it = secondary_map.find(id->secondary_identifier);
    CHECK(it != secondary_map.end());
    to_be_discarded = std::move(it->second);
    secondary_map.erase(it);
  }

  element->SetRawVisible(visible, rect);
}

void TrackedElementHandler::TrackedElementActivated(
    tracked_element::mojom::TrackedElementIdentifierPtr id) {
  if (!IsValidIdentifier(id)) {
    ReportBadMessage("TrackedElementActivated for invalid element.", id);
    return;
  }
  // The element may legitimately have hidden since the WebUI dispatched the
  // activation, so this is not a bad message.
  TrackedElementWebUI* const element = GetElement(id);
  if (!element || !element->visible()) {
    return;
  }
  element->Activate();
}

void TrackedElementHandler::TrackedElementCustomEvent(
    tracked_element::mojom::TrackedElementIdentifierPtr id,
    const std::string& event_name) {
  if (!IsValidIdentifier(id)) {
    ReportBadMessage(
        base::StringPrintf(
            "TrackedElementCustomEvent of type \"%s\" for invalid element.",
            event_name),
        id);
    return;
  }
  const ui::CustomElementEventType event_type =
      ui::CustomElementEventType::FromName(event_name.c_str());
  if (!event_type) {
    ReportBadMessage(
        base::StringPrintf(
            "TrackedElementCustomEvent received invalid event name \"%s\".",
            event_name),
        id);
    return;
  }
  // The element may legitimately have hidden since the WebUI dispatched the
  // event, so this is not a bad message.
  TrackedElementWebUI* const element = GetElement(id);
  if (!element || !element->visible()) {
    return;
  }
  element->CustomEvent(event_type);
}

void TrackedElementHandler::TrackedElementCanHighlightChanged(
    tracked_element::mojom::TrackedElementIdentifierPtr id,
    bool can_highlight) {
  CHECK(id);
  TrackedElementWebUI* const element =
      GetElement(id,
                 /*create_if_not_present=*/can_highlight);
  if (!element) {
    if (can_highlight) {
      ReportBadMessage("TrackedElementCanHighlightChanged for invalid element.",
                       id);
    }
    return;
  }
  element->set_can_highlight(can_highlight);
}

void TrackedElementHandler::FocusAnchoredDialog(
    tracked_element::mojom::TrackedElementIdentifierPtr id,
    bool reverse,
    FocusAnchoredDialogCallback callback) {
  // The element and its dialog may legitimately have gone away since the WebUI
  // last heard about them, so this is not a bad message.
  TrackedElementWebUI* const element = GetElement(id);
  if (!element || !element->visible()) {
    std::move(callback).Run(false);
    return;
  }

  // This is meant to continue keyboard focus traversal, so don't let the WebUI
  // move focus into a dialog while it doesn't have keyboard focus itself.
  if (!HasKeyboardFocus()) {
    std::move(callback).Run(false);
    return;
  }

  std::move(callback).Run(element->FocusAnchoredDialog(reverse));
}

bool TrackedElementHandler::HasKeyboardFocus() const {
  if (has_keyboard_focus_for_testing_.has_value()) {
    return *has_keyboard_focus_for_testing_;
  }
  content::RenderWidgetHostView* view = nullptr;
  if (content::RenderFrameHost* const rfh = render_frame_host()) {
    view = rfh->GetView();
  } else if (web_contents()) {
    view = web_contents()->GetRenderWidgetHostView();
  }
  return view && view->HasFocus();
}

void TrackedElementHandler::RegisterIdentifier(ui::ElementIdentifier id) {
  elements_.emplace(id.GetName(), SecondaryIdentifierMapType());
}

std::vector<std::string> TrackedElementHandler::GetIdentifiers() {
  std::vector<std::string> identifiers;
  identifiers.reserve(elements_.size());
  for (const auto& [identifier, _] : elements_) {
    identifiers.emplace_back(identifier);
  }
  return identifiers;
}

bool TrackedElementHandler::IsValidIdentifier(
    const tracked_element::mojom::TrackedElementIdentifierPtr& id) const {
  CHECK(id);
  const std::string& name = id->native_identifier;
  const std::string& secondary_identifier = id->secondary_identifier;
  if (name.empty()) {
    LOG(ERROR) << "Empty ElementIdentifier for TrackedElement via IPC.";
    return false;
  }
  if (secondary_identifier.empty()) {
    LOG(ERROR) << "Empty sub-identifier received via IPC for TrackedElement "
                  "with identifier \""
               << name << "\"";
    return false;
  }
  if (!elements_.contains(name)) {
    LOG(ERROR) << "ElementIdentifier \"" << name << "\" not registered for "
               << (web_contents() ? web_contents()->GetURL() : GURL());
    return false;
  }
  return true;
}

TrackedElementWebUI* TrackedElementHandler::GetElement(
    const tracked_element::mojom::TrackedElementIdentifierPtr& id,
    bool create_if_not_present) {
  if (!IsValidIdentifier(id)) {
    return nullptr;
  }
  const std::string& name = id->native_identifier;
  const std::string& secondary_identifier = id->secondary_identifier;
  auto it = elements_.find(name);
  CHECK(it != elements_.end());
  auto it2 = it->second.find(secondary_identifier);
  if (it2 == it->second.end()) {
    if (!create_if_not_present) {
      return nullptr;
    }
    it2 = it->second
              .emplace(secondary_identifier,
                       std::make_unique<TrackedElementWebUI>(
                           this, ElementIdentifier::FromName(name.c_str()),
                           secondary_identifier, context()))
              .first;
  }
  return it2->second.get();
}

void TrackedElementHandler::ReportBadMessage(
    std::string_view description,
    const tracked_element::mojom::TrackedElementIdentifierPtr& id) {
  CHECK(id);
  LOG(ERROR) << description << " Element has native id "
             << id->native_identifier
             << " and secondary identifier: " << id->secondary_identifier;
  // Do not include element IDs in the crash message; this causes issues with
  // crash clustering. Instead store them as keys.
  SCOPED_CRASH_KEY_STRING256("tracked-element", "native-identifier",
                             id->native_identifier);
  SCOPED_CRASH_KEY_STRING256("tracked-element", "secondary-identifier",
                             id->secondary_identifier);
  receiver_.ReportBadMessage(description);
}

#if !BUILDFLAG(IS_ANDROID)
void TrackedElementHandler::SetWebViewForTesting(views::WebView* web_view) {
  web_view_tracker_.SetView(web_view);
}

views::WebView* TrackedElementHandler::GetWebView() const {
  if (!web_contents()) {
    return nullptr;
  }
  if (auto* const view = web_view_tracker_.view()) {
    if (auto* const web_view = views::AsViewClass<views::WebView>(view)) {
      if (web_view->web_contents() == web_contents()) {
        return web_view;
      }
    }
  }
  auto* const widget = views::Widget::GetWidgetForNativeWindow(
      web_contents()->GetTopLevelNativeWindow());
  if (!widget) {
    return nullptr;
  }
  auto* const web_view = FindWebViewWithContentsRecursive(
      widget->GetContentsView(), web_contents());
  if (web_view) {
    web_view_tracker_.SetView(web_view);
  }
  return web_view;
}
#endif

}  // namespace ui
