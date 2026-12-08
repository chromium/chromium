// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/root_view.h"

#include <algorithm>
#include <memory>
#include <string_view>

#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-shared.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/gestures/gesture_recognizer.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/drag_controller.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_tracker.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/root_view_targeter.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if BUILDFLAG(IS_MAC)
#include "ui/accessibility/accessibility_features.h"
#endif

using DispatchDetails = ui::EventDispatchDetails;

namespace views::internal {

namespace {

class MouseEnterExitEvent : public ui::MouseEvent {
 public:
  MouseEnterExitEvent(const ui::MouseEvent& event, ui::EventType type)
      : ui::MouseEvent(event,
                       static_cast<View*>(nullptr),
                       static_cast<View*>(nullptr)) {
    CHECK(type == ui::EventType::kMouseEntered ||
              type == ui::EventType::kMouseExited,
          base::NotFatalUntil::M163);
    SetType(type);
  }

  ~MouseEnterExitEvent() override = default;

  // Event:
  std::unique_ptr<ui::Event> Clone() const override {
    return std::make_unique<MouseEnterExitEvent>(*this);
  }
};

}  // namespace

// Used by RootView to create a hidden child that can be used to make screen
// reader announcements on platforms that don't have a reliable system API call
// to do that.
//
// We use a separate view because the RootView itself supplies the widget's
// accessible name and cannot serve double-duty (the inability for views to make
// their own announcements without changing their accessible name or description
// is the reason this system exists at all).
class AnnounceTextView : public View {
  METADATA_HEADER(AnnounceTextView, View)

 public:
  AnnounceTextView() {
    // When constructed the view will have no name, but will change as soon as
    // text needs to be announced.
    UpdateAccessibleAttributes(std::u16string());
  }

  ~AnnounceTextView() override = default;

  void AnnounceTextAs(const std::u16string& text,
                      ui::AXPlatformNode::AnnouncementType announcement_type) {
    UpdateAccessibleAttributes(text, announcement_type);
    CHECK(HasValidRole());

    NotifyAccessibilityEventDeprecated(AnnounceEventType(announcement_type),
                                       /*send_native_event=*/true);
  }

  ax::mojom::Event AnnounceEventType(
      ui::AXPlatformNode::AnnouncementType announcement_type) const {
    CHECK(HasValidRole());

    ax::mojom::Event event_type = ax::mojom::Event::kNone;
    switch (announcement_type) {
      case ui::AXPlatformNode::AnnouncementType::kAlert:
        event_type = ax::mojom::Event::kAlert;
        break;
      case ui::AXPlatformNode::AnnouncementType::kPolite:
        event_type = ax::mojom::Event::kLiveRegionChanged;
        break;
    }

    CHECK(IsValidEvent(event_type));
    return event_type;
  }

  void UpdateAccessibleAttributes(
      const std::u16string& announce_text,
      std::optional<ui::AXPlatformNode::AnnouncementType> announcement_type =
          std::nullopt) {
    // Since this view is a unique view that is hidden and only to provide a
    // mechanism for Views to make their own announcements, we should not fire
    // events that are not `announce_event_type_` which may otherwise be
    // generated when we, for example, update the name of the view.
    ScopedAccessibilityEventBlocker scoped_event_blocker(
        GetViewAccessibility());

    // View should have a initial accessible role, and it will later change
    // depending on the `announce_role` accordingly.
    ax::mojom::Role announce_role = ax::mojom::Role::kStatus;
    if (announcement_type.has_value()) {
      switch (announcement_type.value()) {
        case ui::AXPlatformNode::AnnouncementType::kAlert:
          announce_role = ax::mojom::Role::kAlert;
          break;
        case ui::AXPlatformNode::AnnouncementType::kPolite:
          announce_role = ax::mojom::Role::kStatus;
          break;
      }
    }

    UpdateAccessibleRole(announce_role);
    GetViewAccessibility().SetIsInvisible(true);
    GetViewAccessibility().SetLiveRegionContainer(
        ViewAccessibility::LiveRegionStatus::kPolite,
        ViewAccessibility::kLiveRegionRelevantDefault,
        /*atomic=*/true);

    if (announce_text.empty()) {
      GetViewAccessibility().SetName(
          announce_text, ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    } else {
      GetViewAccessibility().SetName(announce_text);
    }
  }

  void UpdateAccessibleRole(ax::mojom::Role announce_role) {
#if BUILDFLAG(IS_CHROMEOS)
    // On ChromeOS, kAlert role can invoke an unnecessary event on reparenting.
    GetViewAccessibility().SetRole(ax::mojom::Role::kStaticText);
#else
    GetViewAccessibility().SetRole(announce_role);
#endif
  }

  bool HasValidRole() const {
    return GetViewAccessibility().GetCachedRole() ==
               ax::mojom::Role::kStaticText ||
           GetViewAccessibility().GetCachedRole() == ax::mojom::Role::kAlert ||
           GetViewAccessibility().GetCachedRole() == ax::mojom::Role::kStatus;
  }

  bool IsValidEvent(ax::mojom::Event announce_event_type) const {
    return announce_event_type == ax::mojom::Event::kAlert ||
           announce_event_type == ax::mojom::Event::kLiveRegionChanged;
  }
};

BEGIN_METADATA(AnnounceTextView)
END_METADATA

// This event handler receives events in the pre-target phase and takes care of
// the following:
//   - Shows keyboard-triggered context menus.
class PreEventDispatchHandler : public ui::EventHandler {
 public:
  explicit PreEventDispatchHandler(View* owner) : owner_(owner) {
    owner_->AddPreTargetHandler(this);
  }
  PreEventDispatchHandler(const PreEventDispatchHandler&) = delete;
  PreEventDispatchHandler& operator=(const PreEventDispatchHandler&) = delete;
  ~PreEventDispatchHandler() override { owner_->RemovePreTargetHandler(this); }

 private:
  // ui::EventHandler:
  void OnKeyEvent(ui::KeyEvent* event) override {
    CHECK_EQ(ui::EP_PRETARGET, event->phase());
    if (event->handled()) {
      return;
    }

    View* v = nullptr;
    if (owner_->GetFocusManager()) {  // Can be NULL in unittests.
      v = owner_->GetFocusManager()->GetFocusedView();
    }
    bool is_shift_f10 =
#if BUILDFLAG(IS_MAC)
        false;
#else
        event->key_code() == ui::VKEY_F10 && event->IsShiftDown();
#endif

    // Special case to handle keyboard-triggered context menus.
    bool is_valid_menu_key = event->key_code() == ui::VKEY_APPS;
#if BUILDFLAG(IS_MAC)
    // ui::VKEY_APPS aliases right command on macOS. Avoid using command
    // modifier transitions as context menu triggers.
    is_valid_menu_key &=
        event->type() == ui::EventType::kKeyPressed && !event->IsCommandDown();
#endif
    if (v && v->GetEnabledInViewsSubtree() &&
        (is_valid_menu_key || is_shift_f10)) {
      // Clamp the menu location within the visible bounds of each ancestor view
      // to avoid showing the menu over a completely different view or window.
      gfx::Point location = v->GetKeyboardContextMenuLocation();
      for (View* parent = v->parent(); parent; parent = parent->parent()) {
        const gfx::Rect& parent_bounds = parent->GetBoundsInScreen();
        location.SetToMax(parent_bounds.origin());
        location.SetToMin(parent_bounds.bottom_right());
      }
      v->ShowContextMenu(location, ui::mojom::MenuSourceType::kKeyboard);
      event->StopPropagation();
    }
  }

  std::string_view GetLogContext() const override {
    return "PreEventDispatchHandler";
  }

  raw_ptr<View> owner_;
};

// This event handler receives events in the post-target phase and takes care of
// the following:
//   - Generates context menu, or initiates drag-and-drop, from gesture events.
class PostEventDispatchHandler : public ui::EventHandler {
 public:
  PostEventDispatchHandler()
      : touch_dnd_enabled_(::features::IsTouchDragAndDropEnabled()) {}
  PostEventDispatchHandler(const PostEventDispatchHandler&) = delete;
  PostEventDispatchHandler& operator=(const PostEventDispatchHandler&) = delete;
  ~PostEventDispatchHandler() override = default;

 private:
  // Overridden from ui::EventHandler:
  void OnGestureEvent(ui::GestureEvent* event) override {
    CHECK_EQ(ui::EP_POSTTARGET, event->phase(), base::NotFatalUntil::M163);
    if (event->handled()) {
      return;
    }

    View* target = static_cast<View*>(event->target());
    if (!target->GetEnabledInViewsSubtree()) {
      return;
    }

    gfx::Point location = event->location();
    if (touch_dnd_enabled_ &&
        event->type() == ui::EventType::kGestureLongPress &&
        (!target->drag_controller() ||
         target->drag_controller()->CanStartDragForView(target, location,
                                                        location))) {
      if (target->DoDrag(*event, location,
                         ui::mojom::DragEventSource::kTouch)) {
        event->StopPropagation();
        return;
      }
    }

    if (target->context_menu_controller() &&
        (event->type() == ui::EventType::kGestureLongPress ||
         event->type() == ui::EventType::kGestureLongTap ||
         event->type() == ui::EventType::kGestureTwoFingerTap)) {
      gfx::Point screen_location(location);
      View::ConvertPointToScreen(target, &screen_location);
      target->ShowContextMenu(screen_location,
                              ui::mojom::MenuSourceType::kTouch);
      event->StopPropagation();
    }
  }

  std::string_view GetLogContext() const override {
    return "PostEventDispatchHandler";
  }

  bool touch_dnd_enabled_;
};

////////////////////////////////////////////////////////////////////////////////
// RootView, public:

// Creation and lifetime -------------------------------------------------------

RootView::RootView(Widget* widget)
    : widget_(widget),
      pre_dispatch_handler_(
          std::make_unique<internal::PreEventDispatchHandler>(this)),
      post_dispatch_handler_(
          std::make_unique<internal::PostEventDispatchHandler>()) {
  AddPostTargetHandler(post_dispatch_handler_.get());
  SetEventTargeter(
      std::unique_ptr<ViewTargeter>(new RootViewTargeter(this, this)));

  auto* widget_delegate = widget->widget_delegate();
  if (widget_delegate) {
    if (ax::mojom::Role::kUnknown == GetViewAccessibility().GetCachedRole()) {
      GetViewAccessibility().SetRole(
          widget_delegate->GetAccessibleWindowRole());

      UpdateAccessibleName();
    }

    widget_delegate->SetTitleChangedCallback(base::BindRepeating(
        &RootView::UpdateAccessibleName, weak_factory_.GetWeakPtr()));

    widget_delegate->SetAccessibleTitleChangedCallback(base::BindRepeating(
        &RootView::UpdateAccessibleName, weak_factory_.GetWeakPtr()));
  }
}

RootView::~RootView() {
  // If we have children remove them explicitly so to make sure a remove
  // notification is sent for each one of them.
  RemoveAllChildViews();
}

// Tree operations -------------------------------------------------------------

void RootView::SetContentsView(View* contents_view) {
  DCHECK(contents_view && GetWidget()->native_widget())
      << "Can't be called because the widget is not initialized or is "
         "destroyed";
  // The ContentsView must be set up _after_ the window is created so that its
  // Widget pointer is valid.
  SetUseDefaultFillLayout(true);
  if (!children().empty()) {
    RemoveAllChildViews();
  }
  AddChildViewRaw(contents_view);
}

View* RootView::GetContentsView() {
  return children().empty() ? nullptr : children().front();
}

void RootView::NotifyNativeViewHierarchyChanged() {
  PropagateNativeViewHierarchyChanged();
}

// Focus -----------------------------------------------------------------------

void RootView::SetFocusTraversableParent(FocusTraversable* focus_traversable) {
  CHECK(focus_traversable != this, base::NotFatalUntil::M163);
  focus_traversable_parent_ = focus_traversable;
}

void RootView::SetFocusTraversableParentView(View* view) {
  focus_traversable_parent_view_ = view;
}

// System events ---------------------------------------------------------------

void RootView::ThemeChanged() {
  View::PropagateThemeChanged();
}

void RootView::ResetEventHandlers() {
  explicit_mouse_handler_ = false;
  mouse_pressed_handler_ = nullptr;
  mouse_move_handler_ = nullptr;
  gesture_handler_ = nullptr;
  event_dispatch_target_ = nullptr;
  old_dispatch_target_ = nullptr;
}

void RootView::DeviceScaleFactorChanged(float old_device_scale_factor,
                                        float new_device_scale_factor) {
  View::PropagateDeviceScaleFactorChanged(old_device_scale_factor,
                                          new_device_scale_factor);
}

// Accessibility ---------------------------------------------------------------

AnnounceTextView* RootView::GetOrCreateAnnounceView() {
  if (!announce_view_) {
    announce_view_ = AddChildView(std::make_unique<AnnounceTextView>());
    announce_view_->SetProperty(kViewIgnoredByLayoutKey, true);
  }
  return announce_view_.get();
}

void RootView::AnnounceTextAs(
    const std::u16string& text,
    ui::AXPlatformNode::AnnouncementType announcement_type) {
  if (text.empty()) {
    return;
  }
#if BUILDFLAG(IS_MAC)
  gfx::NativeViewAccessible native = GetViewAccessibility().GetNativeObject();
  if (auto* ax_node = ui::AXPlatformNode::FromNativeViewAccessible(native)) {
    ax_node->AnnounceTextAs(text, announcement_type);
  }
#else
  CHECK(GetWidget());
  CHECK(GetContentsView());
  GetOrCreateAnnounceView()->AnnounceTextAs(text, announcement_type);
#endif
}

View* RootView::GetAnnounceViewForTesting() {
  return GetOrCreateAnnounceView();
}

////////////////////////////////////////////////////////////////////////////////
// RootView, FocusTraversable implementation:

FocusSearch* RootView::GetFocusSearch() {
  return &focus_search_;
}

FocusTraversable* RootView::GetFocusTraversableParent() {
  return focus_traversable_parent_;
}

View* RootView::GetFocusTraversableParentView() {
  return focus_traversable_parent_view_;
}

////////////////////////////////////////////////////////////////////////////////
// RootView, ui::EventProcessor overrides:

ui::EventTarget* RootView::GetRootForEvent(ui::Event* event) {
  return this;
}

ui::EventTargeter* RootView::GetDefaultEventTargeter() {
  return this->GetEventTargeter();
}

void RootView::OnEventProcessingStarted(ui::Event* event) {
  VLOG(5) << "RootView::OnEventProcessingStarted(" << event->ToString() << ")";
  if (!event->IsGestureEvent()) {
    return;
  }

  ui::GestureEvent* gesture_event = event->AsGestureEvent();

  // Do not process ui::EventType::kGestureBegin events.
  if (gesture_event->type() == ui::EventType::kGestureBegin) {
    event->SetHandled();
    return;
  }

  // Do not process ui::EventType::kGestureEnd events if they do not correspond
  // to the removal of the final touch point or if no gesture handler has
  // already been set.
  if (gesture_event->type() == ui::EventType::kGestureEnd &&
      (gesture_event->details().touch_points() > 1 || !gesture_handler_)) {
    event->SetHandled();
    return;
  }

  // Do not process subsequent gesture scroll events if no handler was set for
  // a ui::EventType::kGestureScrollBegin event.
  if (!gesture_handler_ &&
      (gesture_event->type() == ui::EventType::kGestureScrollUpdate ||
       gesture_event->type() == ui::EventType::kGestureScrollEnd ||
       gesture_event->type() == ui::EventType::kScrollFlingStart)) {
    event->SetHandled();
    return;
  }

  gesture_handler_set_before_processing_ = !!gesture_handler_;
}

void RootView::OnEventProcessingFinished(ui::Event* event) {
  VLOG(5) << "RootView::OnEventProcessingFinished(" << event->ToString() << ")";
  // If |event| was not handled and |gesture_handler_| was not set by the
  // dispatch of a previous gesture event, then no default gesture handler
  // should be set prior to the next gesture event being received.
  if (event->IsGestureEvent() && !event->handled() &&
      !gesture_handler_set_before_processing_) {
    gesture_handler_ = nullptr;
  }
}

////////////////////////////////////////////////////////////////////////////////
// RootView, View overrides:

const Widget* RootView::GetWidget() const {
  return widget_;
}

Widget* RootView::GetWidget() {
  return const_cast<Widget*>(const_cast<const RootView*>(this)->GetWidget());
}

bool RootView::IsDrawn() const {
  return GetVisible();
}

bool RootView::OnMousePressed(const ui::MouseEvent& event) {
  UpdateCursor(event);
  SetMouseLocationAndFlags(event);

  // If mouse_pressed_handler_ is non null, we are currently processing
  // a pressed -> drag -> released session. In that case we send the
  // event to mouse_pressed_handler_
  if (mouse_pressed_handler_) {
    ui::MouseEvent mouse_pressed_event(event, static_cast<View*>(this),
                                       mouse_pressed_handler_.get());
    drag_info_.Reset();
    ui::EventDispatchDetails dispatch_details =
        DispatchEvent(mouse_pressed_handler_, &mouse_pressed_event);
    if (dispatch_details.dispatcher_destroyed) {
      return true;
    }
    return true;
  }
  CHECK(!explicit_mouse_handler_, base::NotFatalUntil::M163);

  // Walk up the tree from the target until we find a view that wants
  // the mouse event.
  for (mouse_pressed_handler_ = GetEventHandlerForPoint(event.location());
       mouse_pressed_handler_ && (mouse_pressed_handler_ != this);
       mouse_pressed_handler_ = mouse_pressed_handler_->parent()) {
    DVLOG(1) << "OnMousePressed testing "
             << mouse_pressed_handler_->GetClassName();

    // See if this view wants to handle the mouse press.
    ui::MouseEvent mouse_pressed_event(event, static_cast<View*>(this),
                                       mouse_pressed_handler_.get());

    // Remove the double-click flag if the handler is different than the
    // one which got the first click part of the double-click.
    if (mouse_pressed_handler_ != last_click_handler_) {
      mouse_pressed_event.SetFlags(event.flags() & ~ui::EF_IS_DOUBLE_CLICK);
    }

    drag_info_.Reset();
    ui::EventDispatchDetails dispatch_details =
        DispatchEvent(mouse_pressed_handler_, &mouse_pressed_event);
    if (dispatch_details.dispatcher_destroyed) {
      return mouse_pressed_event.handled();
    }

    // The view could have removed itself from the tree when handling
    // OnMousePressed().  In this case, the removal notification will have
    // reset mouse_pressed_handler_ to NULL out from under us.  Detect this
    // case and stop.  (See comments in view.h.)
    //
    // NOTE: Don't return true here, because we don't want the frame to
    // forward future events to us when there's no handler.
    if (!mouse_pressed_handler_) {
      break;
    }

    // If the view handled the event, leave mouse_pressed_handler_ set and
    // return true, which will cause subsequent drag/release events to get
    // forwarded to that view.
    if (mouse_pressed_event.handled()) {
      last_click_handler_ = mouse_pressed_handler_;
      DVLOG(1) << "OnMousePressed handled by "
               << mouse_pressed_handler_->GetClassName();
      return true;
    }
  }

  // Reset mouse_pressed_handler_ to indicate that no processing is occurring.
  mouse_pressed_handler_ = nullptr;

  const bool last_click_was_handled = (last_click_handler_ != nullptr);
  last_click_handler_ = nullptr;

  // In the event that a double-click is not handled after traversing the
  // entire hierarchy (even as a single-click when sent to a different view),
  // it must be marked as handled to avoid anything happening from default
  // processing if it the first click-part was handled by us.
  return last_click_was_handled && (event.flags() & ui::EF_IS_DOUBLE_CLICK);
}

bool RootView::OnMouseDragged(const ui::MouseEvent& event) {
  if (mouse_pressed_handler_) {
    SetMouseLocationAndFlags(event);

    ui::MouseEvent mouse_event(event, static_cast<View*>(this),
                               mouse_pressed_handler_.get());
    ui::EventDispatchDetails dispatch_details =
        DispatchEvent(mouse_pressed_handler_, &mouse_event);
    if (dispatch_details.dispatcher_destroyed) {
      return false;
    }
    return true;
  }
  return false;
}

void RootView::OnMouseReleased(const ui::MouseEvent& event) {
  UpdateCursor(event);

  if (mouse_pressed_handler_) {
    ui::MouseEvent mouse_released(event, static_cast<View*>(this),
                                  mouse_pressed_handler_.get());
    // We allow the view to delete us from the event dispatch callback. As such,
    // configure state such that we're done first, then call View.
    ViewTracker mouse_pressed_handler_tracker(mouse_pressed_handler_.get());

    // During mouse event handling, `SetMouseAndGestureHandler()` may be called
    // to set the gesture handler. Therefore we should reset the gesture handler
    // when mouse is released.
    SetMouseAndGestureHandler(nullptr);
    if (mouse_pressed_handler_tracker.view()) {
      ui::EventDispatchDetails dispatch_details =
          DispatchEvent(mouse_pressed_handler_tracker.view(), &mouse_released);
      if (dispatch_details.dispatcher_destroyed) {
        return;
      }
    }
  }
}

void RootView::OnMouseCaptureLost() {
  if (mouse_pressed_handler_ || gesture_handler_) {
    // Synthesize a release event for UpdateCursor.
    if (mouse_pressed_handler_) {
      gfx::Point last_point(last_mouse_event_x_, last_mouse_event_y_);
      ui::MouseEvent release_event(ui::EventType::kMouseReleased, last_point,
                                   last_point, ui::EventTimeForNow(),
                                   last_mouse_event_flags_, 0);
      UpdateCursor(release_event);
    }
    // We allow the view to delete us from OnMouseCaptureLost. As such,
    // configure state such that we're done first, then call View.
    View* mouse_pressed_handler = mouse_pressed_handler_;
    View* gesture_handler = gesture_handler_;
    SetMouseAndGestureHandler(nullptr);
    if (mouse_pressed_handler) {
      mouse_pressed_handler->OnMouseCaptureLost();
    } else {
      gesture_handler->OnMouseCaptureLost();
    }
    // WARNING: we may have been deleted.
  }
}

void RootView::OnMouseMoved(const ui::MouseEvent& event) {
  HandleMouseEnteredOrMoved(event);
}

void RootView::OnMouseEntered(const ui::MouseEvent& event) {
  HandleMouseEnteredOrMoved(event);
}

void RootView::OnMouseExited(const ui::MouseEvent& event) {
  if (mouse_move_handler_ != nullptr) {
    MouseEnterExitEvent exited(event, ui::EventType::kMouseExited);
    ui::EventDispatchDetails dispatch_details =
        DispatchEvent(mouse_move_handler_, &exited);
    if (dispatch_details.dispatcher_destroyed) {
      return;
    }
    // The mouse_move_handler_ could have been destroyed in the context of the
    // mouse exit event. b/312400341
    if (!dispatch_details.target_destroyed && mouse_move_handler_) {
      dispatch_details = NotifyEnterExitOfDescendant(
          event, ui::EventType::kMouseExited, mouse_move_handler_, nullptr);
      if (dispatch_details.dispatcher_destroyed) {
        return;
      }
    }
    mouse_move_handler_ = nullptr;
  }
}

bool RootView::OnMouseWheel(const ui::MouseWheelEvent& event) {
  for (View* v = GetEventHandlerForPoint(event.location());
       v && v != this && !event.handled(); v = v->parent()) {
    ui::EventDispatchDetails dispatch_details =
        DispatchEvent(v, const_cast<ui::MouseWheelEvent*>(&event));
    if (dispatch_details.dispatcher_destroyed ||
        dispatch_details.target_destroyed) {
      return event.handled();
    }
  }
  return event.handled();
}

void RootView::MaybeNotifyGestureHandlerBeforeReplacement() {
#if defined(USE_AURA)
  ui::GestureRecognizer* gesture_recognizer =
      (gesture_handler_ && widget_ ? widget_->GetGestureRecognizer() : nullptr);
  if (!gesture_recognizer) {
    return;
  }

  ui::GestureConsumer* gesture_consumer = widget_->GetGestureConsumer();
  if (!gesture_recognizer->DoesConsumerHaveActiveTouch(gesture_consumer)) {
    return;
  }

  gesture_recognizer->SendSynthesizedEndEvents(gesture_consumer);
#endif
}

void RootView::SetMouseAndGestureHandler(View* new_handler) {
  SetMouseHandler(new_handler);

  if (new_handler == gesture_handler_) {
    return;
  }

  MaybeNotifyGestureHandlerBeforeReplacement();
  gesture_handler_ = new_handler;
}

void RootView::SetMouseHandler(View* new_mouse_handler) {
  // If we're clearing the mouse handler, clear explicit_mouse_handler_ as well.
  explicit_mouse_handler_ = (new_mouse_handler != nullptr);
  mouse_pressed_handler_ = new_mouse_handler;
  drag_info_.Reset();
}

void RootView::UpdateParentLayer() {
  if (layer()) {
    ReparentLayer(widget_->GetLayer());
  }
}

void RootView::UpdateAccessibleName() {
  auto* widget_delegate = GetWidget()->widget_delegate();
  if (widget_delegate) {
    std::u16string name = widget_delegate->GetAccessibleWindowTitle();
    if (name.empty()) {
      GetViewAccessibility().SetName(
          std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    } else {
      // TODO (crbug.com/380927771). Once VoiceOver has incorporated the name
      // change event, remove below Mac specific code.
#if BUILDFLAG(IS_MAC)
      if (::features::IsBlockRootWindowAccessibleNameChangeEventEnabled()) {
        ScopedAccessibilityEventBlocker scoped_event_blocker(
            GetViewAccessibility());

        GetViewAccessibility().SetName(name);
      } else {
        GetViewAccessibility().SetName(name);
      }
#endif

#if !BUILDFLAG(IS_MAC)
      GetViewAccessibility().SetName(name);
#endif
    }
  }
}

void RootView::UpdateAccessibleURL(const GURL& url) {
  GetViewAccessibility().SetRootViewURL(url.spec());
}

////////////////////////////////////////////////////////////////////////////////
// RootView, protected:

void RootView::ViewHierarchyChanged(
    const ViewHierarchyChangedDetails& details) {
  widget_->ViewHierarchyChanged(details);

  const bool is_removal = !details.is_add && !details.move_view;
  const bool is_moved_to_another_tree =
      !details.is_add && !Contains(details.move_view);
  if (is_removal || is_moved_to_another_tree) {
    if (mouse_pressed_handler_ == details.child) {
      SetMouseHandler(nullptr);
    }
    if (mouse_move_handler_ == details.child) {
      mouse_move_handler_ = nullptr;
    }
    if (gesture_handler_ == details.child) {
      gesture_handler_ = nullptr;
    }
    if (event_dispatch_target_ == details.child) {
      event_dispatch_target_ = nullptr;
    }
    if (old_dispatch_target_ == details.child) {
      old_dispatch_target_ = nullptr;
    }
  }
}

void RootView::VisibilityChanged(View* /*starting_from*/, bool is_visible) {
  if (!is_visible) {
    // When the root view is being hidden (e.g. when widget is minimized)
    // handlers are reset, so that after it is reshown, events are not captured
    // by old handlers.
    ResetEventHandlers();
  }
}

void RootView::OnDidSchedulePaint(const gfx::Rect& rect) {
  if (!layer()) {
    gfx::Rect xrect = ConvertRectToParent(rect);
    gfx::Rect invalid_rect = gfx::IntersectRects(GetLocalBounds(), xrect);
    if (!invalid_rect.IsEmpty()) {
      widget_->SchedulePaintInRect(invalid_rect);
    }
  }
}

void RootView::OnPaint(gfx::Canvas* canvas) {
  if (!layer() || !layer()->fills_bounds_opaquely()) {
    canvas->DrawColor(SK_ColorTRANSPARENT, SkBlendMode::kClear);
  }

  View::OnPaint(canvas);
}

View::LayerOffsetData RootView::CalculateOffsetToAncestorWithLayer(
    ui::Layer** layer_parent) {
  if (layer() || !widget_->GetLayer()) {
    return View::CalculateOffsetToAncestorWithLayer(layer_parent);
  }
  if (layer_parent) {
    *layer_parent = widget_->GetLayer();
  }
  return LayerOffsetData(widget_->GetLayer()->device_scale_factor());
}

View::DragInfo* RootView::GetDragInfo() {
  return &drag_info_;
}

////////////////////////////////////////////////////////////////////////////////
// RootView, private:

void RootView::UpdateCursor(const ui::MouseEvent& event) {
  if (!(event.flags() & ui::EF_IS_NON_CLIENT)) {
    View* v = GetEventHandlerForPoint(event.location());
    ui::MouseEvent me(event, static_cast<View*>(this), v);
    widget_->SetCursor(v->GetCursor(me));
  }
}

void RootView::SetMouseLocationAndFlags(const ui::MouseEvent& event) {
  last_mouse_event_flags_ = event.flags();
  last_mouse_event_x_ = event.x();
  last_mouse_event_y_ = event.y();
}

void RootView::HandleMouseEnteredOrMoved(const ui::MouseEvent& event) {
  View* raw_view = GetEventHandlerForPoint(event.location());
  // Check for a disabled move handler. If the move handler became
  // disabled while handling moves, it's wrong to suddenly send
  // EventType::kMouseExited and EventType::kMouseEntered events, because the
  // mouse hasn't actually exited yet.
  if (mouse_move_handler_ && !mouse_move_handler_->GetEnabledInViewsSubtree() &&
      raw_view->Contains(mouse_move_handler_)) {
    raw_view = mouse_move_handler_;
  }

  ViewTracker view_tracker(raw_view);

  if (view_tracker.view() && view_tracker.view() != this) {
    if (view_tracker.view() != mouse_move_handler_) {
      if (mouse_move_handler_ != nullptr &&
          (!mouse_move_handler_->GetNotifyEnterExitOnChild() ||
           !mouse_move_handler_->Contains(view_tracker.view()))) {
        MouseEnterExitEvent exit(event, ui::EventType::kMouseExited);
        exit.ConvertLocationToTarget(static_cast<View*>(this),
                                     mouse_move_handler_.get());
        ui::EventDispatchDetails dispatch_details =
            DispatchEvent(mouse_move_handler_, &exit);
        if (dispatch_details.dispatcher_destroyed) {
          return;
        }
        // If the entered view was destroyed by the exited view's handler,
        // return early to avoid UAF.
        if (!view_tracker.view()) {
          return;
        }
        // The mouse_move_handler_ could have been destroyed in the context of
        // the mouse exit event.
        if (!dispatch_details.target_destroyed) {
          // View was removed by EventType::kMouseExited, or
          // |mouse_move_handler_| was cleared, perhaps by a nested event
          // handler, so return and wait for the next mouse move event.
          if (!mouse_move_handler_) {
            return;
          }
          dispatch_details = NotifyEnterExitOfDescendant(
              event, ui::EventType::kMouseExited, mouse_move_handler_,
              view_tracker.view());
          if (dispatch_details.dispatcher_destroyed) {
            return;
          }
          // Check again if v was destroyed during NotifyEnterExitOfDescendant
          if (!view_tracker.view()) {
            return;
          }
        }
      }
      View* old_handler = mouse_move_handler_;
      mouse_move_handler_ = view_tracker.view();
      // TODO(crbug.com/40821061): This is for debug purpose only.
      // Remove it after resolving the issue.
      if (!mouse_move_handler_->GetNotifyEnterExitOnChild() ||
          !mouse_move_handler_->Contains(old_handler)) {
        MouseEnterExitEvent entered(event, ui::EventType::kMouseEntered);
        entered.ConvertLocationToTarget(static_cast<View*>(this),
                                        mouse_move_handler_.get());
        ui::EventDispatchDetails dispatch_details =
            DispatchEvent(mouse_move_handler_, &entered);
        if (dispatch_details.dispatcher_destroyed ||
            dispatch_details.target_destroyed) {
          return;
        }
        // View was removed by EventType::kMouseEntered, or
        // |mouse_move_handler_| was cleared, perhaps by a nested event handler,
        // so return and wait for the next mouse move event.
        if (!mouse_move_handler_) {
          return;
        }
        dispatch_details =
            NotifyEnterExitOfDescendant(event, ui::EventType::kMouseEntered,
                                        mouse_move_handler_, old_handler);
        if (dispatch_details.dispatcher_destroyed ||
            dispatch_details.target_destroyed) {
          return;
        }
      }
    }

    if (!mouse_move_handler_) {
      return;
    }

    ui::MouseEvent target_event(event, static_cast<View*>(this),
                                mouse_move_handler_.get());
    if (event.type() == ui::EventType::kMouseMoved) {
      mouse_move_handler_->OnMouseMoved(target_event);
    }
    // TODO(tdanderson): It may be possible to avoid setting the cursor twice
    //                   (once here and once from CompoundEventFilter) on a
    //                   mousemove. See crbug.com/351469.
    if (mouse_move_handler_ && !(target_event.flags() & ui::EF_IS_NON_CLIENT)) {
      widget_->SetCursor(mouse_move_handler_->GetCursor(target_event));
    }
  } else if (mouse_move_handler_ != nullptr) {
    MouseEnterExitEvent exited(event, ui::EventType::kMouseExited);
    ui::EventDispatchDetails dispatch_details =
        DispatchEvent(mouse_move_handler_, &exited);
    if (dispatch_details.dispatcher_destroyed) {
      return;
    }
    // The mouse_move_handler_ could have been destroyed in the context of the
    // mouse exit event.
    if (!dispatch_details.target_destroyed) {
      // View was removed by EventType::kMouseExited, or |mouse_move_handler_|
      // was cleared, perhaps by a nested event handler, so return and wait for
      // the next mouse move event.
      if (!mouse_move_handler_) {
        return;
      }
      dispatch_details =
          NotifyEnterExitOfDescendant(event, ui::EventType::kMouseExited,
                                      mouse_move_handler_, view_tracker.view());
      if (dispatch_details.dispatcher_destroyed) {
        return;
      }
    }
    // On Aura the non-client area extends slightly outside the root view for
    // some windows.  Let the non-client cursor handling code set the cursor
    // as we do above.
    if (!(event.flags() & ui::EF_IS_NON_CLIENT)) {
      widget_->SetCursor(ui::Cursor());
    }
    mouse_move_handler_ = nullptr;
  }
}

ui::EventDispatchDetails RootView::NotifyEnterExitOfDescendant(
    const ui::MouseEvent& event,
    ui::EventType type,
    View* view,
    View* sibling) {
  for (View* p = view->parent(); p; p = p->parent()) {
    if (!p->GetNotifyEnterExitOnChild()) {
      continue;
    }
    if (sibling && p->Contains(sibling)) {
      break;
    }
    // It is necessary to recreate the notify-event for each dispatch, since one
    // of the callbacks can mark the event as handled, and that would cause
    // incorrect event dispatch.
    MouseEnterExitEvent notify_event(event, type);
    ui::EventDispatchDetails dispatch_details = DispatchEvent(p, &notify_event);
    if (dispatch_details.dispatcher_destroyed ||
        dispatch_details.target_destroyed) {
      return dispatch_details;
    }
  }
  return ui::EventDispatchDetails();
}

bool RootView::CanDispatchToTarget(ui::EventTarget* target) {
  return event_dispatch_target_ == target;
}

ui::EventDispatchDetails RootView::PreDispatchEvent(ui::EventTarget* target,
                                                    ui::Event* event) {
  View* view = static_cast<View*>(target);
  if (event->IsGestureEvent()) {
    // Update |gesture_handler_| to indicate which View is currently handling
    // gesture events.
    // TODO(tdanderson): Look into moving this to PostDispatchEvent() and
    //                   using |event_dispatch_target_| instead of
    //                   |gesture_handler_| to detect if the view has been
    //                   removed from the tree.
    gesture_handler_ = view;
  }

  old_dispatch_target_ = event_dispatch_target_;
  event_dispatch_target_ = view;
  return DispatchDetails();
}

ui::EventDispatchDetails RootView::PostDispatchEvent(ui::EventTarget* target,
                                                     const ui::Event& event) {
  // The GESTURE_END event corresponding to the removal of the final touch
  // point marks the end of a gesture sequence, so reset |gesture_handler_|
  // to NULL.
  if (event.type() == ui::EventType::kGestureEnd) {
    // In case a drag was in progress, reset all the handlers. Otherwise, just
    // reset the gesture handler.
    if (gesture_handler_ && gesture_handler_ == mouse_pressed_handler_) {
      SetMouseAndGestureHandler(nullptr);
    } else {
      gesture_handler_ = nullptr;
    }
  }

  DispatchDetails details;
  if (target != event_dispatch_target_) {
    details.target_destroyed = true;
  }

  event_dispatch_target_ = old_dispatch_target_;
  old_dispatch_target_ = nullptr;

#ifndef NDEBUG
  CHECK(!event_dispatch_target_ || Contains(event_dispatch_target_),
        base::NotFatalUntil::M163);
#endif

  return details;
}

BEGIN_METADATA(RootView)
END_METADATA
}  // namespace views::internal
