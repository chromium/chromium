// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/unbounded_surface_window_mac.h"

#import <Cocoa/Cocoa.h>

#include "base/apple/foundation_util.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/input/web_input_event_builders_mac.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/surfaces/surface_info.h"
#include "components/viz/host/host_frame_sink_manager.h"
#import "content/app_shim_remote_cocoa/render_widget_host_view_cocoa.h"
#include "content/browser/compositor/surface_utils.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/renderer_host/render_widget_host_view_mac.h"
#include "content/public/browser/context_factory.h"
#include "content/public/common/content_switches.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accelerated_widget_mac/display_ca_layer_tree.h"
#import "ui/base/cocoa/base_view.h"
#include "ui/base/cocoa/cursor_utils.h"
#import "ui/base/cocoa/nsmenu_additions.h"
#include "ui/base/cocoa/remote_layer_api.h"
#include "ui/base/cursor/cursor.h"
#include "ui/compositor/recyclable_compositor_mac.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/blink/blink_event_util.h"
#include "ui/gfx/apple/owned_objc.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/mac/coordinate_conversion.h"
#include "ui/latency/latency_info.h"

// UnboundedNSView inherits from BaseView, which installs a CrTrackingArea in
// its constructor. On macOS, floating and non-key windows do not receive mouse
// moved events unless an active tracking area is installed on a view within the
// window. BaseView funnels mouse and key events to -mouseEvent: and -keyEvent:,
// which route events to the owner.
//
// The view also sets the renderer cursor itself; see
// UnboundedSurfaceWindowMac::DisplayCursor() for why. Whether the pointer is
// inside is tracked from the event stream (and synced with
// NSEvent.mouseLocation when SetBounds() moves or resizes the window) so that
// synthesized events in tests behave like real ones.
@interface UnboundedNSView : BaseView {
  raw_ptr<content::UnboundedSurfaceWindowMac> _owner;
  RenderWidgetHostViewCocoa* __weak _ownerCocoaView;
  NSCursor* __strong _currentCursor;
  NSWindow* __weak _cursorRectsDisabledWindow;
  BOOL _pointerInside;
}
// Whether the pointer is over the view according to the mouse events seen.
@property(nonatomic, readonly, getter=isPointerInside) BOOL pointerInside;
- (instancetype)initWithFrame:(NSRect)frame
                        owner:(content::UnboundedSurfaceWindowMac*)owner
               ownerCocoaView:(RenderWidgetHostViewCocoa*)ownerCocoaView
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithFrame:(NSRect)frame
                     tracking:(BOOL)tracking NS_UNAVAILABLE;
- (instancetype)initWithFrame:(NSRect)frame NS_UNAVAILABLE;
- (void)clearOwner;
- (void)updateCursor:(NSCursor*)cursor;
- (void)updatePointerInsideFromMouseLocation;
@end

@implementation UnboundedNSView
@synthesize pointerInside = _pointerInside;

- (instancetype)initWithFrame:(NSRect)frame
                        owner:(content::UnboundedSurfaceWindowMac*)owner
               ownerCocoaView:(RenderWidgetHostViewCocoa*)ownerCocoaView {
  if (self = [super initWithFrame:frame tracking:YES]) {
    _owner = owner;
    _ownerCocoaView = ownerCocoaView;
    _currentCursor = NSCursor.arrowCursor;
  }
  return self;
}

- (void)dealloc {
  [_cursorRectsDisabledWindow enableCursorRects];
}

- (void)clearOwner {
  const BOOL should_reset_cursor = [self shouldChangeCurrentCursor];
  [self setPointerInside:NO];
  _owner = nullptr;
  // The window goes away without a mouse exit, so hand the cursor back to
  // the default here when the surface was controlling it. The view under the
  // pointer re-applies its own cursor on the next mouse move.
  if (should_reset_cursor) {
    [NSCursor.arrowCursor set];
  }
}

- (void)setPointerInside:(BOOL)pointerInside {
  if (_pointerInside == pointerInside) {
    return;
  }
  const BOOL could_change_cursor = [self shouldChangeCurrentCursor];
  _pointerInside = pointerInside;
  // -[RenderWidgetHostViewCocoa updateCursor:] calls
  // invalidateCursorRectsForView: on the parent window, which schedules
  // AppKit's run-loop observer to reset the cursor from the parent window's
  // cursor rects when the run loop sleeps. Disable cursor rects on the parent
  // window while the pointer is over the surface so parts of the surface
  // extending outside RenderWidgetHostViewCocoa do not get reset to the arrow.
  //
  // -[NSWindow disableCursorRects] and -enableCursorRects toggle a boolean
  // flag (areCursorRectsEnabled) on NSWindow rather than maintaining a
  // reference count, so this toggle must stay balanced: only disable cursor
  // rects when they are currently enabled on the parent window, and re-enable
  // them on that same saved window on exit or teardown.
  if (_pointerInside) {
    DCHECK(!_cursorRectsDisabledWindow);
    NSWindow* parent_window = self.window.parentWindow;
    if (parent_window.areCursorRectsEnabled) {
      _cursorRectsDisabledWindow = parent_window;
      [_cursorRectsDisabledWindow disableCursorRects];
    }
  } else if (_cursorRectsDisabledWindow) {
    NSCursor* preserved_cursor =
        could_change_cursor ? nil : [NSCursor currentCursor];
    [_cursorRectsDisabledWindow enableCursorRects];
    _cursorRectsDisabledWindow = nil;
    if (preserved_cursor && [NSCursor currentCursor] != preserved_cursor) {
      [preserved_cursor set];
    }
  }
}

- (BOOL)acceptsFirstMouse:(NSEvent*)theEvent {
  return YES;
}

- (BOOL)shouldChangeCurrentCursor {
  // Only change the cursor while the pointer is over the surface and the
  // owning RenderWidgetHostViewCocoa permits cursor updates (its
  // keyTrackingWindow is key, covering immersive fullscreen, and neither
  // cursor autohide nor a context menu is active).
  if (!_pointerInside) {
    return NO;
  }
  if (_ownerCocoaView) {
    return [_ownerCocoaView canChangeCurrentCursor];
  }
  return self.window.parentWindow.isKeyWindow;
}

- (BOOL)isMouseLocationInBounds {
  if (!self.window) {
    return NO;
  }
  NSPoint location = [self.window convertPointFromScreen:NSEvent.mouseLocation];
  location = [self convertPoint:location fromView:nil];
  return [self mouse:location inRect:[self bounds]];
}

- (void)updatePointerInsideFromMouseLocation {
  const BOOL is_inside = [self isMouseLocationInBounds];
  if (_pointerInside == is_inside) {
    return;
  }
  if (is_inside) {
    [self setPointerInside:YES];
    if ([self shouldChangeCurrentCursor]) {
      [_currentCursor set];
    }
  } else {
    const BOOL should_reset_cursor = [self shouldChangeCurrentCursor];
    [self setPointerInside:NO];
    if (should_reset_cursor) {
      [NSCursor.arrowCursor set];
    }
  }
}

- (void)updateCursor:(NSCursor*)cursor {
  _currentCursor = cursor ?: NSCursor.arrowCursor;
  if ([self shouldChangeCurrentCursor]) {
    [_currentCursor set];
  }
}

// Keeps `_pointerInside` and the displayed cursor in sync with `event`. Mouse
// moves and presses count as entry because AppKit delivers the first mouse
// event without a mouse enter when the window appears under a stationary
// pointer.
- (void)trackCursorForMouseEvent:(NSEvent*)event {
  switch (event.type) {
    case NSEventTypeMouseEntered:
      [self setPointerInside:YES];
      // Apply the cursor remembered while the pointer was outside.
      if ([self shouldChangeCurrentCursor]) {
        [_currentCursor set];
      }
      break;
    case NSEventTypeMouseExited: {
      const BOOL should_reset_cursor = [self shouldChangeCurrentCursor];
      [self setPointerInside:NO];
      // -updateCursor: changed the current cursor, so reset it to the default
      // on exit when the surface was allowed to change it. The view the
      // pointer moved to sets its own cursor afterwards.
      if (should_reset_cursor) {
        [NSCursor.arrowCursor set];
      }
      break;
    }
    case NSEventTypeMouseMoved:
    case NSEventTypeLeftMouseDown:
    case NSEventTypeRightMouseDown:
    case NSEventTypeOtherMouseDown:
      [self setPointerInside:YES];
      [[fallthrough]];
    case NSEventTypeLeftMouseDragged:
    case NSEventTypeRightMouseDragged:
    case NSEventTypeOtherMouseDragged:
      // AppKit resets the cursor to the arrow on its own in some situations
      // (for example when the pointer crosses certain window boundaries), and
      // the exit from the owning view may be delivered after the entry into
      // this window. Re-apply the renderer cursor whenever the application or
      // system cursor diverged from it.
      if ([self shouldChangeCurrentCursor] &&
          ([NSCursor currentCursor] != _currentCursor ||
           [NSCursor currentSystemCursor] != _currentCursor)) {
        [_currentCursor set];
      }
      break;
    default:
      break;
  }
}

- (void)mouseEvent:(NSEvent*)theEvent {
  if (!_owner) {
    return;
  }
  [self trackCursorForMouseEvent:theEvent];
  _owner->RouteMouseEvent(theEvent);
}

- (void)scrollWheel:(NSEvent*)theEvent {
  if (_owner) {
    _owner->RouteWheelEvent(theEvent);
  }
}

- (EventHandled)keyEvent:(NSEvent*)theEvent {
  if (_owner) {
    _owner->RouteKeyboardEvent(theEvent);
    return kEventHandled;
  }
  return kEventNotHandled;
}

// The unbounded surface is a visual compositor and input-routing overlay for
// DOM content hosted in the owning RenderWidgetHostViewCocoa accessibility
// tree. Exclude this view from macOS accessibility so assistive technologies
// interact solely with the owning web contents tree.
- (BOOL)isAccessibilityElement {
  return NO;
}

- (BOOL)accessibilityIsIgnored {
  return YES;
}

- (NSArray*)accessibilityChildren {
  return @[];
}
@end

@interface UnboundedNSWindow : NSWindow
@end

@implementation UnboundedNSWindow
- (BOOL)canBecomeKeyWindow {
  return NO;
}

- (BOOL)canBecomeMainWindow {
  return NO;
}

// Exclude the unbounded surface window from macOS accessibility so ordering it
// front does not expose a separate AXWindow or trigger VoiceOver's "has new
// window" announcement. Accessible DOM nodes remain in the parent window's
// RenderWidgetHostViewCocoa tree.
- (BOOL)isAccessibilityElement {
  return NO;
}

- (BOOL)accessibilityIsIgnored {
  return YES;
}

- (NSAccessibilityRole)accessibilityRole {
  return NSAccessibilityUnknownRole;
}

- (NSArray*)accessibilityChildren {
  return @[];
}

- (NSRect)constrainFrameRect:(NSRect)frameRect toScreen:(NSScreen*)screen {
  // AppKit's default implementation pushes child windows down below the menu
  // bar. Return `frameRect` unchanged so unbounded surfaces can be positioned
  // anywhere on screen.
  return frameRect;
}
@end

namespace content {

namespace {

// Returns true if the first responder of the window receiving `event` is the
// `RenderWidgetHostViewCocoa` of `owner_view`, or a descendant of it.
bool IsOwnerFirstResponder(NSEvent* event,
                           RenderWidgetHostViewBase* owner_view) {
  if (!owner_view) {
    return false;
  }
  NSView* owner_ns_view =
      static_cast<RenderWidgetHostViewMac*>(owner_view)->GetInProcessNSView();
  if (!owner_ns_view) {
    return false;
  }
  NSView* responder =
      base::apple::ObjCCast<NSView>(event.window.firstResponder);
  return responder && [responder isDescendantOf:owner_ns_view];
}

bool IsEditingAction(SEL action) {
  return action == @selector(copy:) || action == @selector(cut:) ||
         action == @selector(paste:) ||
         action == @selector(pasteAndMatchStyle:) ||
         action == @selector(selectAll:) || action == @selector(undo:) ||
         action == @selector(redo:) || action == @selector(delete:);
}

// TODO(crbug.com/567606684): Mirrors Chrome's zoom menu items in
// chrome/browser/ui/cocoa/accelerators_cocoa.mm (and IsZoomShortcut() in
// render_widget_host_impl.cc). Delegate to the embedder if non-Chrome
// embedders adopt unbounded elements or if zoom shortcuts diverge.
bool IsZoomCommand(NSMenuItem* item) {
  if (item.action != @selector(commandDispatch:)) {
    return false;
  }
  const NSEventModifierFlags modifiers =
      item.keyEquivalentModifierMask &
      (NSEventModifierFlagDeviceIndependentFlagsMask &
       ~NSEventModifierFlagShift);
  if (modifiers != NSEventModifierFlagCommand) {
    return false;
  }
  NSString* key = item.keyEquivalent;
  return [key isEqualToString:@"-"] || [key isEqualToString:@"+"] ||
         [key isEqualToString:@"="] || [key isEqualToString:@"0"];
}

// Returns true if `event`, seen by the local event monitor, should dismiss
// the unbounded surface shown in `surface_window` for `owner_view`.
bool ShouldDismissForLocalEvent(NSEvent* event,
                                RenderWidgetHostViewBase* owner_view,
                                NSWindow* surface_window) {
  if (event.window == surface_window) {
    return false;
  }
  if (event.type == NSEventTypeKeyDown) {
    if (!IsOwnerFirstResponder(event, owner_view)) {
      return true;
    }
    // Reserved browser shortcuts on macOS (e.g. Cmd+T, Cmd+W) are intercepted
    // by ChromeCommandDispatcherDelegate::prePerformKeyEquivalent during
    // -[NSWindow performKeyEquivalent:] before reaching
    // RenderWidgetHostViewCocoa or RenderWidgetHostImpl. When a menu item in
    // the main menu matches this event, dismiss the surface for browser
    // commands, but avoid dismissing on text editing commands (e.g. Cmd+C,
    // Cmd+V, Cmd+X, Cmd+A, Cmd+Z), page zoom commands (Cmd+-, Cmd++, Cmd+0),
    // or unhandled shortcuts.
    if ((event.modifierFlags & NSEventModifierFlagCommand) != 0) {
      NSMenuItem* item =
          [[NSApp mainMenu] cr_menuItemForKeyEquivalentEvent:event];
      if (item && !IsEditingAction(item.action) && !IsZoomCommand(item)) {
        return true;
      }
      return false;
    }
    return false;
  }
  // Avoid dismissing when clicking inside a child popup window (such as an
  // <input type=date> picker) opened from the owning RenderWidgetHostView.
  auto* parent_view_mac = static_cast<RenderWidgetHostViewMac*>(owner_view);
  if (parent_view_mac && parent_view_mac->PopupChildHostView()) {
    NSView* popup_view =
        parent_view_mac->PopupChildHostView()->GetInProcessNSView();
    if (popup_view && event.window == [popup_view window]) {
      return false;
    }
  }
  return true;
}

}  // namespace

struct UnboundedSurfaceWindowMac::ObjCStorage {
  NSWindow* __strong window = nil;
  id __strong local_event_monitor = nil;
};

UnboundedSurfaceWindowMac::UnboundedSurfaceWindowMac(
    RenderWidgetHostViewMac* parent_view,
    const gfx::Rect& bounds_in_screen,
    base::WeakPtr<RenderWidgetHostViewBase> subframe_view)
    : UnboundedSurfaceWindow(parent_view ? parent_view->GetWeakPtr() : nullptr,
                             std::move(subframe_view)),
      objc_storage_(std::make_unique<ObjCStorage>()),
      frame_sink_id_(content::AllocateFrameSinkId()) {
  CHECK(base::FeatureList::IsEnabled(blink::features::kUnboundedElement),
        base::NotFatalUntil::M152);
  InitWindow(bounds_in_screen);
}

bool UnboundedSurfaceWindowMac::IsValid() const {
  return objc_storage_->window != nil;
}

gfx::NativeWindow UnboundedSurfaceWindowMac::GetNativeWindow() const {
  return gfx::NativeWindow(objc_storage_->window);
}

UnboundedSurfaceWindowMac::~UnboundedSurfaceWindowMac() {
  if (parent_view_ && parent_view_->host()) {
    GetHostFrameSinkManager()->UnregisterFrameSinkHierarchy(
        parent_view_->host()->GetFrameSinkId(), frame_sink_id_);
  }
  if (recyclable_compositor_) {
    GetHostFrameSinkManager()->UnregisterFrameSinkHierarchy(
        recyclable_compositor_->compositor()->frame_sink_id(), frame_sink_id_);
    recyclable_compositor_->widget()->ResetNSView();
    recyclable_compositor_->compositor()->SetRootLayer(nullptr);
    recyclable_compositor_.reset();
  }
  display_ca_layer_tree_.reset();
  root_layer_.reset();

  if (objc_storage_->local_event_monitor) {
    [NSEvent removeMonitor:objc_storage_->local_event_monitor];
    objc_storage_->local_event_monitor = nil;
  }

  if (objc_storage_->window) {
    UnboundedNSView* view = base::apple::ObjCCast<UnboundedNSView>(
        [objc_storage_->window contentView]);
    [view clearOwner];
    if (NSWindow* parent = [objc_storage_->window parentWindow]) {
      [parent removeChildWindow:objc_storage_->window];
    }
    [objc_storage_->window orderOut:nil];
    [objc_storage_->window close];
    objc_storage_->window = nil;
  }
  GetHostFrameSinkManager()->InvalidateFrameSinkId(frame_sink_id_, this, {});
}

base::WeakPtr<UnboundedSurfaceWindow> UnboundedSurfaceWindowMac::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

UnboundedSurfaceWindowMac::DisplayInfo
UnboundedSurfaceWindowMac::GetDisplayInfo() const {
  DisplayInfo info;
  if (parent_view_) {
    display::ScreenInfo screen_info = parent_view_->GetScreenInfo();
    info.scale_factor = screen_info.device_scale_factor;
    info.display_color_spaces = screen_info.display_color_spaces;
    info.display_id = screen_info.display_id;
    info.display_frequency = screen_info.display_frequency;
  } else {
    display::Display display = display::Screen::Get()->GetPrimaryDisplay();
    info.scale_factor = display.device_scale_factor();
    info.display_color_spaces = display.GetColorSpaces();
    info.display_id = display.id();
    info.display_frequency = display.display_frequency();
  }
  return info;
}

void UnboundedSurfaceWindowMac::InitWindow(const gfx::Rect& bounds_in_screen) {
  NSRect ns_rect = gfx::ScreenRectToNSRect(bounds_in_screen);

  objc_storage_->window =
      [[UnboundedNSWindow alloc] initWithContentRect:ns_rect
                                           styleMask:NSWindowStyleMaskBorderless
                                             backing:NSBackingStoreBuffered
                                               defer:NO];
  [objc_storage_->window setReleasedWhenClosed:NO];
  [objc_storage_->window setBackgroundColor:[NSColor clearColor]];
  [objc_storage_->window setOpaque:NO];
  [objc_storage_->window setLevel:NSFloatingWindowLevel];
  [objc_storage_->window setAcceptsMouseMovedEvents:YES];

  auto* parent_view_mac =
      static_cast<RenderWidgetHostViewMac*>(parent_view_.get());
  RenderWidgetHostViewCocoa* owner_cocoa_view =
      parent_view_mac ? parent_view_mac->GetInProcessNSView() : nil;
  NSRect client_rect =
      NSMakeRect(0, 0, ns_rect.size.width, ns_rect.size.height);
  UnboundedNSView* content_view =
      [[UnboundedNSView alloc] initWithFrame:client_rect
                                       owner:this
                              ownerCocoaView:owner_cocoa_view];
  [content_view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];

  CALayer* background_layer = [CALayer layer];
  background_layer.backgroundColor = [[NSColor clearColor] CGColor];
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kUnboundedWindowDebug)) {
    background_layer.borderColor = [[NSColor redColor] CGColor];
    background_layer.borderWidth = 3.0;
  }

  display_ca_layer_tree_ =
      std::make_unique<ui::DisplayCALayerTree>(background_layer);

  [content_view setLayer:background_layer];
  [content_view setWantsLayer:YES];
  [objc_storage_->window setContentView:content_view];

  GetHostFrameSinkManager()->RegisterFrameSinkId(
      frame_sink_id_, this, viz::ReportFirstSurfaceActivation::kYes,
      GetTargetViewFrameSinkId());
  GetHostFrameSinkManager()->SetFrameSinkDebugLabel(frame_sink_id_,
                                                    "UnboundedSurfaceWindow");

  local_surface_id_allocator_.GenerateId();

  // Set up the recyclable compositor
  recyclable_compositor_ = std::make_unique<ui::RecyclableCompositorMac>(
      content::GetContextFactory());

  root_layer_ = std::make_unique<ui::LayerSurface>();
  root_layer_->SetName("UnboundedSurfaceWindowMac:Root");
  root_layer_->SetFallbackBackgroundColor(SkColors::kTransparent);
  root_layer_->SetFillsBoundsOpaquely(false);
  root_layer_->SetBounds(gfx::Rect(bounds_in_screen.size()));

  DisplayInfo display_info = GetDisplayInfo();
  last_surface_size_ = bounds_in_screen.size();
  last_scale_factor_ = display_info.scale_factor;

  gfx::Size size_pixels = gfx::ToRoundedSize(gfx::ConvertSizeToPixels(
      bounds_in_screen.size(), display_info.scale_factor));

  recyclable_compositor_->UpdateSurface(
      size_pixels, display_info.scale_factor, display_info.display_color_spaces,
      display_info.display_id, display_info.display_frequency);

  recyclable_compositor_->compositor()->SetRootLayer(root_layer_.get());
  recyclable_compositor_->compositor()->SetBackgroundColor(SK_ColorTRANSPARENT);
  recyclable_compositor_->widget()->SetNSView(this);
  recyclable_compositor_->Unsuspend();

  GetHostFrameSinkManager()->RegisterFrameSinkHierarchy(
      recyclable_compositor_->compositor()->frame_sink_id(), frame_sink_id_);
  if (parent_view_ && parent_view_->host()) {
    GetHostFrameSinkManager()->RegisterFrameSinkHierarchy(
        parent_view_->host()->GetFrameSinkId(), frame_sink_id_);
  }

  root_layer_->SetShowSurface(
      viz::SurfaceId(frame_sink_id_, GetLocalSurfaceId()),
      bounds_in_screen.size(), cc::DeadlinePolicy::UseDefaultDeadline(),
      /*stretch_content_to_fill_bounds=*/false);

  if (owner_cocoa_view) {
    if (NSWindow* parent_window = [owner_cocoa_view window]) {
      [parent_window addChildWindow:objc_storage_->window
                            ordered:NSWindowAbove];
      [objc_storage_->window setLevel:[parent_window level] + 1];
    }
  }
  [objc_storage_->window orderFront:nil];
  // Dismiss when clicking anywhere in the application outside `window_` (such
  // as the browser tab strip, toolbar, or another web contents) that does not
  // route through the owning `RenderWidgetHostImpl`, or when pressing a key
  // while `firstResponder` is outside the owning `RenderWidgetHostViewCocoa`
  // (e.g. a browser shortcut while focus is in the omnibox or another tab). If
  // a click lands on the owning `RenderWidgetHostViewCocoa` outside `window_`,
  // both this monitor and
  // `RenderWidgetHostImpl::ForwardMouseEventWithLatencyInfo()` call
  // `Dismiss()`; that is safe because
  // `UnboundedSurfaceHostImpl::OnDismissRequested()` is idempotent while
  // `dismiss_pending_` is true, and if `beforetoggle` is canceled,
  // `local_event_monitor_` remains installed for subsequent events. The
  // handler always returns `event` so that it is never swallowed.
  base::WeakPtr<UnboundedSurfaceWindow> weak_this = GetWeakPtr();
  base::WeakPtr<RenderWidgetHostViewBase> weak_parent_view = parent_view_;
  NSEvent* (^handler)(NSEvent*) = ^NSEvent*(NSEvent* event) {
    if (weak_this && ShouldDismissForLocalEvent(
                         event, weak_parent_view.get(),
                         weak_this->GetNativeWindow().GetNativeNSWindow())) {
      weak_this->Dismiss();
    }
    return event;
  };
  objc_storage_->local_event_monitor =
      [NSEvent addLocalMonitorForEventsMatchingMask:(NSEventMaskLeftMouseDown |
                                                     NSEventMaskRightMouseDown |
                                                     NSEventMaskOtherMouseDown |
                                                     NSEventMaskKeyDown)
                                            handler:handler];
}

void UnboundedSurfaceWindowMac::SetBounds(const gfx::Rect& bounds_in_screen) {
  if (!objc_storage_->window) {
    return;
  }
  NSRect ns_rect = gfx::ScreenRectToNSRect(bounds_in_screen);
  const bool frame_changed =
      !NSEqualRects([objc_storage_->window frame], ns_rect);
  [objc_storage_->window setFrame:ns_rect display:YES];
  [objc_storage_->window.contentView
      setFrame:NSMakeRect(0, 0, ns_rect.size.width, ns_rect.size.height)];
  if (frame_changed) {
    UnboundedNSView* view = base::apple::ObjCCast<UnboundedNSView>(
        [objc_storage_->window contentView]);
    [view updatePointerInsideFromMouseLocation];
  }

  DisplayInfo display_info = GetDisplayInfo();
  const bool scale_changed = display_info.scale_factor != last_scale_factor_;
  if (bounds_in_screen.size() == last_surface_size_ && !scale_changed) {
    return;
  }
  last_surface_size_ = bounds_in_screen.size();
  last_scale_factor_ = display_info.scale_factor;

  if (root_layer_) {
    root_layer_->SetBounds(gfx::Rect(bounds_in_screen.size()));
  }

  if (recyclable_compositor_) {
    gfx::Size size_pixels = gfx::ToRoundedSize(gfx::ConvertSizeToPixels(
        bounds_in_screen.size(), display_info.scale_factor));

    recyclable_compositor_->UpdateSurface(
        size_pixels, display_info.scale_factor,
        display_info.display_color_spaces, display_info.display_id,
        display_info.display_frequency);
  }

  if (scale_changed) {
    local_surface_id_allocator_.GenerateId();
    if (root_layer_) {
      root_layer_->SetShowSurface(
          viz::SurfaceId(frame_sink_id_, GetLocalSurfaceId()),
          bounds_in_screen.size(), cc::DeadlinePolicy::UseDefaultDeadline(),
          /*stretch_content_to_fill_bounds=*/false);
    }
  } else if (root_layer_) {
    root_layer_->SetSurfaceSize(bounds_in_screen.size());
  }
}

void UnboundedSurfaceWindowMac::OnFirstSurfaceActivation(
    const viz::SurfaceInfo& surface_info) {
  // Only called for `frame_sink_id_`, with a valid activated `SurfaceId`.
  if (!root_layer_) {
    return;
  }
  const ActivatedSurfaceId result = MergeActivatedSurfaceId(
      local_surface_id_allocator_, surface_info.id().local_surface_id());
  if (result == ActivatedSurfaceId::kNone) {
    return;
  }
  root_layer_->SetShowSurface(
      viz::SurfaceId(frame_sink_id_, GetLocalSurfaceId()),
      cc::DeadlinePolicy::UseDefaultDeadline(),
      /*stretch_content_to_fill_bounds=*/false);
  if (result == ActivatedSurfaceId::kNewAllocationGroup) {
    NotifyLocalSurfaceIdChanged();
  }
}

viz::FrameSinkId UnboundedSurfaceWindowMac::GetFrameSinkId() const {
  return frame_sink_id_;
}

viz::LocalSurfaceId UnboundedSurfaceWindowMac::GetLocalSurfaceId() const {
  return local_surface_id_allocator_.GetCurrentLocalSurfaceId();
}

void UnboundedSurfaceWindowMac::GetCompositorFrameSink(
    mojo::PendingReceiver<viz::mojom::CompositorFrameSink> sink,
    mojo::PendingRemote<viz::mojom::CompositorFrameSinkClient> client) {
  GetHostFrameSinkManager()->CreateCompositorFrameSink(
      frame_sink_id_, std::move(sink), std::move(client),
      /*render_input_router_config=*/nullptr);
}

gfx::Rect UnboundedSurfaceWindowMac::GetBounds() const {
  if (!objc_storage_->window) {
    return gfx::Rect();
  }
  return gfx::ScreenRectFromNSRect([objc_storage_->window frame]);
}

void UnboundedSurfaceWindowMac::CopyFromSurface(
    const gfx::Rect& src_subrect,
    const gfx::Size& dst_size,
    base::TimeDelta timeout,
    base::OnceCallback<void(const content::CopyFromSurfaceResult&)> callback) {
  auto request = std::make_unique<viz::CopyOutputRequest>(
      viz::CopyOutputRequest::ResultFormat::RGBA,
      viz::CopyOutputRequest::ResultDestination::kSystemMemory,
      base::BindOnce(
          [](base::OnceCallback<void(const content::CopyFromSurfaceResult&)>
                 callback,
             std::unique_ptr<viz::CopyOutputResult> result) {
            std::move(callback).Run(
                ToCopyFromSurfaceResult(result->ScopedAccessSkBitmap()
                                            .GetOutScopedBitmapAndMetadata()));
          },
          std::move(callback)));
  request->set_result_task_runner(
      base::SingleThreadTaskRunner::GetCurrentDefault());

  if (recyclable_compositor_ && recyclable_compositor_->compositor() &&
      recyclable_compositor_->compositor()->root_layer()) {
    recyclable_compositor_->compositor()->root_layer()->RequestCopyOfOutput(
        std::move(request));
    recyclable_compositor_->compositor()->ScheduleFullRedraw();
  } else if (root_layer_) {
    root_layer_->RequestCopyOfOutput(std::move(request));
  }
}

void UnboundedSurfaceWindowMac::EnsureSurfaceSynchronizedForWebTest() {
  if (root_layer_) {
    root_layer_->SetShowSurface(
        viz::SurfaceId(frame_sink_id_, GetLocalSurfaceId()),
        root_layer_->bounds().size(), cc::DeadlinePolicy::UseDefaultDeadline(),
        /*stretch_content_to_fill_bounds=*/false);
  }
  if (recyclable_compositor_ && recyclable_compositor_->compositor()) {
    DisplayInfo display_info = GetDisplayInfo();
    gfx::Size size_pixels = gfx::ToRoundedSize(gfx::ConvertSizeToPixels(
        root_layer_->bounds().size(), display_info.scale_factor));
    recyclable_compositor_->UpdateSurface(
        size_pixels, display_info.scale_factor,
        display_info.display_color_spaces, display_info.display_id,
        display_info.display_frequency);
  }
}

void UnboundedSurfaceWindowMac::RouteMouseEvent(NSEvent* ns_event) {
  RouteMouseEvent(input::WebMouseEventBuilder::Build(
      ns_event, objc_storage_->window.contentView));
}

void UnboundedSurfaceWindowMac::RouteWheelEvent(NSEvent* ns_event) {
  RouteMouseWheelEvent(input::WebMouseWheelEventBuilder::Build(
      ns_event, objc_storage_->window.contentView));
}

void UnboundedSurfaceWindowMac::DisplayCursor(const ui::Cursor& cursor) {
  if (!objc_storage_->window) {
    return;
  }
  UnboundedNSView* view = base::apple::ObjCCast<UnboundedNSView>(
      [objc_storage_->window contentView]);
  [view updateCursor:ui::GetNativeCursor(cursor)];
}

void UnboundedSurfaceWindowMac::RouteKeyboardEvent(NSEvent* ns_event) {
  ui::OwnedNSEvent owned_event(ns_event);
  input::NativeWebKeyboardEvent web_event(owned_event);
  RenderWidgetHostViewBase* target_view = GetTargetView();
  if (target_view && target_view->host()) {
    target_view->host()->ForwardKeyboardEvent(web_event);
  }
}

void UnboundedSurfaceWindowMac::TeardownAndDestroy() {
  if (parent_view_) {
    parent_view_->unbounded_surface_controller().Destroy(GetWeakPtr());
  }
}

void UnboundedSurfaceWindowMac::AcceleratedWidgetCALayerParamsUpdated(
    gfx::CALayerParams ca_layer_params) {
  if (display_ca_layer_tree_) {
    display_ca_layer_tree_->UpdateCALayerTree(std::move(ca_layer_params));
  }
}

}  // namespace content
