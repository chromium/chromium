// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/render_widget_host_view_mac.h"

#include <Carbon/Carbon.h>
#include <Cocoa/Cocoa.h>
#include <Foundation/Foundation.h>
#include <IOKit/hidsystem/IOLLEvent.h>
#import <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/apple/scoped_nsautorelease_pool.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/containers/queue.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/stack_allocated.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "cc/trees/commit_state.h"
#include "cc/trees/layer_tree_host.h"
#include "components/input/switches.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#include "components/viz/client/frame_eviction_manager.h"
#include "components/viz/common/features.h"
#include "components/viz/common/surfaces/child_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "components/viz/common/surfaces/surface_range.h"
#import "content/app_shim_remote_cocoa/render_widget_host_view_cocoa.h"
#import "content/app_shim_remote_cocoa/web_menu_runner_mac.h"
#include "content/browser/compositor/image_transport_factory.h"
#include "content/browser/gpu/compositor_util.h"
#include "content/browser/renderer_host/browser_compositor_view_mac.h"
#include "content/browser/renderer_host/delegated_frame_host.h"
#include "content/browser/renderer_host/frame_token_message_queue.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/input/motion_event_web.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#include "content/browser/renderer_host/text_input_client_mac.h"
#include "content/browser/renderer_host/text_input_manager.h"
#include "content/browser/site_instance_group.h"
#include "content/common/features.h"
#include "content/common/render_widget_host_ns_view.mojom.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/render_widget_host_view_mac_delegate.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/page_visibility_state.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "content/test/mock_render_input_router.h"
#include "content/test/mock_render_widget_host_delegate.h"
#include "content/test/mock_widget_input_handler.h"
#include "content/test/stub_render_widget_host_owner_delegate.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_render_widget_host.h"
#include "content/test/test_web_contents.h"
#include "gpu/ipc/service/image_transport_surface.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/ocmock_extensions.h"
#include "ui/base/cocoa/drag_coordinator.h"
#include "ui/base/cocoa/secure_password_input.h"
#include "ui/base/cocoa/window_size_constants.h"
#include "ui/base/ime/mojom/text_input_state.mojom.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#import "ui/base/test/cocoa_helper.h"
#import "ui/base/test/scoped_fake_nswindow_focus.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/compositor/recyclable_compositor_mac.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/blink/blink_features.h"
#include "ui/events/blink/web_input_event_traits.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/events/gesture_detection/gesture_event_data.h"
#include "ui/events/gesture_event_details.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/cocoa_test_event_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/mac/coordinate_conversion.h"
#include "ui/gfx/range/range.h"
#include "ui/latency/latency_info.h"

using testing::_;
using testing::Bool;

@interface InvalidReplacementRangeRenderWidgetHostViewCocoa
    : RenderWidgetHostViewCocoa
@end

@implementation InvalidReplacementRangeRenderWidgetHostViewCocoa

- (void)interpretKeyEvents:(NSArray<NSEvent*>*)eventArray {
  const NSUInteger invalid_location =
      static_cast<NSUInteger>(std::numeric_limits<uint32_t>::max()) + 1;
  [self setMarkedText:@"x"
         selectedRange:NSMakeRange(0, 1)
      replacementRange:NSMakeRange(invalid_location, 0)];
}

@end

// Helper class with methods used to mock -[NSEvent phase], used by
// |MockScrollWheelEventWithPhase()|.
@interface MockPhaseMethods : NSObject {
}

- (NSEventPhase)phaseNone;
- (NSEventPhase)phaseBegan;
- (NSEventPhase)phaseChanged;
- (NSEventPhase)phaseEnded;
@end

@implementation MockPhaseMethods

- (NSEventPhase)phaseNone {
  return NSEventPhaseNone;
}
- (NSEventPhase)phaseBegan {
  return NSEventPhaseBegan;
}
- (NSEventPhase)phaseChanged {
  return NSEventPhaseChanged;
}
- (NSEventPhase)phaseEnded {
  return NSEventPhaseEnded;
}

@end

@interface MockRenderWidgetHostViewMacDelegate
    : NSObject<RenderWidgetHostViewMacDelegate> {
  BOOL _unhandledWheelEventReceived;
  AcceptTooltipEvents _acceptsTooltipEvents;
}

@property(nonatomic) BOOL unhandledWheelEventReceived;
@property(nonatomic) AcceptTooltipEvents acceptsTooltipEvents;

@end

@implementation MockRenderWidgetHostViewMacDelegate

@synthesize unhandledWheelEventReceived = _unhandledWheelEventReceived;
@synthesize acceptsTooltipEvents = _acceptsTooltipEvents;

- (void)rendererHandledGestureScrollEvent:(const blink::WebGestureEvent&)event
                                 consumed:(BOOL)consumed {
  if (!consumed &&
      event.GetType() == blink::WebInputEvent::Type::kGestureScrollUpdate)
    _unhandledWheelEventReceived = true;
}

- (void)touchesBeganWithEvent:(NSEvent*)event {}
- (void)touchesMovedWithEvent:(NSEvent*)event {}
- (void)touchesCancelledWithEvent:(NSEvent*)event {}
- (void)touchesEndedWithEvent:(NSEvent*)event {}
- (void)rendererHandledOverscrollEvent:(const ui::DidOverscrollParams&)params {
}

@end

@interface FakeTextCheckingResult : NSObject<NSCopying>
@property(readonly) NSRange range;
@property(readonly) NSString* replacementString;
@end

@implementation FakeTextCheckingResult

@synthesize range = _range;
@synthesize replacementString = _replacementString;

+ (FakeTextCheckingResult*)resultWithRange:(NSRange)range
                         replacementString:(NSString*)replacementString {
  FakeTextCheckingResult* result = [[FakeTextCheckingResult alloc] init];
  result->_range = range;
  result->_replacementString = replacementString;
  return result;
}

- (id)copyWithZone:(NSZone*)zone {
  return [FakeTextCheckingResult resultWithRange:self.range
                               replacementString:self.replacementString];
}

- (NSString*)replacementString {
  return _replacementString;
}
@end

using SpellCheckerCompletionHandlerType = void (
    ^)(NSInteger sequenceNumber, NSArray<NSTextCheckingResult*>* candidates);

@interface FakeSpellChecker : NSObject
@property(readonly) NSInteger lastAssignedSequenceNumber;
@property(readonly) NSDictionary<NSNumber*, SpellCheckerCompletionHandlerType>*
    completionHandlers;
@end

@implementation FakeSpellChecker {
  NSMutableDictionary* __strong _completionHandlers;
}

@synthesize lastAssignedSequenceNumber = _lastAssignedSequenceNumber;
@synthesize completionHandlers = _completionHandlers;

- (instancetype)init {
  if (self = [super init]) {
    _completionHandlers = [NSMutableDictionary dictionary];
  }
  return self;
}

- (NSInteger)
    requestCandidatesForSelectedRange:(NSRange)selectedRange
                             inString:(NSString*)stringToCheck
                                types:(NSTextCheckingTypes)checkingTypes
                              options:(nullable
                                           NSDictionary<NSTextCheckingOptionKey,
                                                        id>*)options
               inSpellDocumentWithTag:(NSInteger)tag
                    completionHandler:
                        (void (^__nullable)(NSInteger sequenceNumber,
                                            NSArray<NSTextCheckingResult*>*
                                                candidates))completionHandler {
  _lastAssignedSequenceNumber += 1;
  _completionHandlers[@(_lastAssignedSequenceNumber)] = completionHandler;
  return _lastAssignedSequenceNumber;
}

- (void)dismissCorrectionIndicatorForView:(NSView*)view {
}

@end

namespace {

struct TouchBarCharacterPickerTestState {
  int order_front_character_palette_count = 0;
  int show_popover_count = 0;
  NSTextInputContext* __weak fake_input_context = nil;
};

TouchBarCharacterPickerTestState* g_character_picker_test_state = nullptr;

}  // namespace

@interface TouchBarCharacterPickerTestDonor : NSObject
@end

@implementation TouchBarCharacterPickerTestDonor

- (void)orderFrontCharacterPalette:(id)sender {
  if (g_character_picker_test_state) {
    ++g_character_picker_test_state->order_front_character_palette_count;
  }
}

- (void)showPopover:(id)sender {
  if (g_character_picker_test_state) {
    ++g_character_picker_test_state->show_popover_count;
  }
}

+ (NSTextInputContext*)currentInputContext {
  return g_character_picker_test_state
             ? g_character_picker_test_state->fake_input_context
             : nil;
}

@end

@interface FakeRWHVMDirectTouch : NSTouch
- (instancetype)initWithIdentity:(id<NSObject, NSCopying>)identity
                           phase:(NSTouchPhase)phase
                            type:(NSTouchType)type
                        location:(NSPoint)location NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation FakeRWHVMDirectTouch {
  id<NSObject, NSCopying> __strong _identity;
  NSTouchPhase _phase;
  NSTouchType _type;
  NSPoint _location;
}

- (instancetype)initWithIdentity:(id<NSObject, NSCopying>)identity
                           phase:(NSTouchPhase)phase
                            type:(NSTouchType)type
                        location:(NSPoint)location {
  if ((self = [super init])) {
    _identity = [identity copyWithZone:nil];
    _phase = phase;
    _type = type;
    _location = location;
  }
  return self;
}

- (id<NSObject, NSCopying>)identity {
  return _identity;
}

- (NSTouchPhase)phase {
  return _phase;
}

- (NSTouchType)type {
  return _type;
}

- (NSPoint)locationInView:(NSView*)view {
  return _location;
}

@end

// Records what reaches the responder delegate.
@interface TestDirectTouchResponderDelegate
    : NSObject <RenderWidgetHostViewMacDelegate>
@property(nonatomic, assign) int handledGestureScrollCount;
@property(nonatomic, assign) int handledOverscrollCount;
// Returned from -shouldRefuseBecomingKeyView.
@property(nonatomic, assign) BOOL refusesBecomingKeyView;
@property(nonatomic, assign, getter=isHandlingTouchscreenScroll)
    BOOL handlingTouchscreenScroll;
@end

@implementation TestDirectTouchResponderDelegate

@synthesize handledGestureScrollCount = _handledGestureScrollCount;
@synthesize handledOverscrollCount = _handledOverscrollCount;
@synthesize refusesBecomingKeyView = _refusesBecomingKeyView;
@synthesize handlingTouchscreenScroll = _handlingTouchscreenScroll;

- (BOOL)shouldRefuseBecomingKeyView {
  return _refusesBecomingKeyView;
}

- (void)touchesMovedWithEvent:(NSEvent*)event {
}

- (void)touchesBeganWithEvent:(NSEvent*)event {
}

- (void)touchesCancelledWithEvent:(NSEvent*)event {
}

- (void)touchesEndedWithEvent:(NSEvent*)event {
}

- (void)rendererHandledGestureScrollEvent:(const blink::WebGestureEvent&)event
                                 consumed:(BOOL)consumed {
  _handledGestureScrollCount++;
}

- (void)rendererHandledOverscrollEvent:(const ui::DidOverscrollParams&)params {
  _handledOverscrollCount++;
}

@end

@interface RenderWidgetHostViewCocoa (DirectTouchTesting)
- (BOOL)hasActiveDirectTouches;
- (void)windowDidResignKey:(NSNotification*)notification;
@end

// NativeWidgetMacNSWindow subclass that lets tests control the result of
// -wantsMouseEmulationForDirectTouchAtPoint:.
@interface TestMouseEmulationWindow : NativeWidgetMacNSWindow
@property(nonatomic, assign) BOOL wantsMouseEmulation;
@end

@implementation TestMouseEmulationWindow

@synthesize wantsMouseEmulation = _wantsMouseEmulation;

- (BOOL)wantsMouseEmulationForDirectTouchAtPoint:(NSPoint)windowPoint {
  return _wantsMouseEmulation;
}

@end

namespace content {

namespace {

std::string GetMessageNames(
    const MockWidgetInputHandler::MessageVector& events) {
  std::vector<std::string> result;
  for (auto& event : events)
    result.push_back(event->name());
  return base::JoinString(result, " ");
}

blink::WebPointerProperties::PointerType GetPointerType(
    const MockWidgetInputHandler::MessageVector& events) {
  EXPECT_EQ(events.size(), 1U);
  MockWidgetInputHandler::DispatchedEventMessage* event = events[0]->ToEvent();
  if (!event)
    return blink::WebPointerProperties::PointerType::kUnknown;

  if (blink::WebInputEvent::IsMouseEventType(
          event->Event()->Event().GetType())) {
    return static_cast<const blink::WebMouseEvent&>(event->Event()->Event())
        .pointer_type;
  }

  if (blink::WebInputEvent::IsTouchEventType(
          event->Event()->Event().GetType())) {
    return static_cast<const blink::WebTouchEvent&>(event->Event()->Event())
        .touches[0]
        .pointer_type;
  }
  return blink::WebPointerProperties::PointerType::kUnknown;
}

NSEvent* MockTabletEventWithParams(CGEventType type,
                                   bool is_entering_proximity,
                                   NSPointingDeviceType device_type) {
  base::apple::ScopedCFTypeRef<CGEventRef> cg_event(
      CGEventCreate(/*source=*/nullptr));
  CGEventSetType(cg_event.get(), type);
  CGEventSetIntegerValueField(cg_event.get(),
                              kCGTabletProximityEventEnterProximity,
                              is_entering_proximity);
  CGEventSetIntegerValueField(cg_event.get(),
                              kCGTabletProximityEventPointerType, device_type);
  NSEvent* event = [NSEvent eventWithCGEvent:cg_event.get()];
  return event;
}

NSEvent* MockMouseEventWithParams(CGEventType mouse_type,
                                  CGPoint location,
                                  CGMouseButton button,
                                  CGEventMouseSubtype subtype,
                                  bool is_entering_proximity = false,
                                  bool is_pen_tip = false) {
  // CGEvents have their origin at the *top* left screen corner. Converting to
  // an NSEvent, below, flips the location back to bottom left origin.
  CGPoint cg_location =
      CGPointMake(location.x, NSHeight(NSScreen.screens[0].frame) - location.y);
  base::apple::ScopedCFTypeRef<CGEventRef> cg_event(CGEventCreateMouseEvent(
      /*source=*/nullptr, mouse_type, cg_location, button));
  CGEventSetIntegerValueField(cg_event.get(), kCGMouseEventSubtype, subtype);
  CGEventSetIntegerValueField(cg_event.get(),
                              kCGTabletProximityEventEnterProximity,
                              is_entering_proximity);
  CGEventSetIntegerValueField(cg_event.get(), kCGTabletEventRotation, 300);
  if (is_pen_tip)
    CGEventSetIntegerValueField(cg_event.get(), kCGTabletEventPointButtons, 1);
  CGEventTimestamp timestamp =
      (ui::EventTimeForNow() - base::TimeTicks()).InMicroseconds() *
      base::Time::kNanosecondsPerMicrosecond;
  CGEventSetTimestamp(cg_event.get(), timestamp);
  NSEvent* event = [NSEvent eventWithCGEvent:cg_event.get()];
  return event;
}

id MockPinchEvent(NSEventPhase phase, double magnification) {
  id event = [OCMockObject mockForClass:[NSEvent class]];
  NSEventType type = NSEventTypeMagnify;
  NSPoint locationInWindow = NSMakePoint(0, 0);
  CGFloat deltaX = 0;
  CGFloat deltaY = 0;
  NSTimeInterval timestamp = 1;
  NSUInteger modifierFlags = 0;

  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(type)] type];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(phase)] phase];
  [(NSEvent*)[[event stub]
      andReturnValue:OCMOCK_VALUE(locationInWindow)] locationInWindow];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(deltaX)] deltaX];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(deltaY)] deltaY];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(timestamp)] timestamp];
  [(NSEvent*)[[event stub]
      andReturnValue:OCMOCK_VALUE(modifierFlags)] modifierFlags];
  [(NSEvent*)[[event stub]
      andReturnValue:OCMOCK_VALUE(magnification)] magnification];
  return event;
}

id MockSmartMagnifyEvent() {
  id event = [OCMockObject mockForClass:[NSEvent class]];
  NSEventType type = NSEventTypeSmartMagnify;
  NSPoint locationInWindow = NSMakePoint(0, 0);
  CGFloat deltaX = 0;
  CGFloat deltaY = 0;
  NSTimeInterval timestamp = 1;
  NSUInteger modifierFlags = 0;

  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(type)] type];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(locationInWindow)]
      locationInWindow];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(deltaX)] deltaX];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(deltaY)] deltaY];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(timestamp)] timestamp];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(modifierFlags)]
      modifierFlags];
  return event;
}

// Generates the |length| of composition rectangle vector and save them to
// |output|. It starts from |origin| and each rectangle contains |unit_size|.
void GenerateCompositionRectArray(const gfx::Point& origin,
                                  const gfx::Size& unit_size,
                                  size_t length,
                                  const std::vector<size_t>& break_points,
                                  std::vector<gfx::Rect>* output) {
  DCHECK(output);
  output->clear();

  base::queue<int> break_point_queue;
  for (unsigned long break_point : break_points) {
    break_point_queue.push(break_point);
  }
  break_point_queue.push(length);
  size_t next_break_point = break_point_queue.front();
  break_point_queue.pop();

  gfx::Rect current_rect(origin, unit_size);
  for (size_t i = 0; i < length; ++i) {
    if (i == next_break_point) {
      current_rect.set_x(origin.x());
      current_rect.set_y(current_rect.y() + current_rect.height());
      next_break_point = break_point_queue.front();
      break_point_queue.pop();
    }
    output->push_back(current_rect);
    current_rect.set_x(current_rect.right());
  }
}

gfx::Rect GetExpectedRect(const gfx::Point& origin,
                          const gfx::Size& size,
                          const gfx::Range& range,
                          int line_no) {
  return gfx::Rect(
      origin.x() + range.start() * size.width(),
      origin.y() + line_no * size.height(),
      range.length() * size.width(),
      size.height());
}

// Returns NSEventTypeScrollWheel event that mocks -phase. |mockPhaseSelector|
// should correspond to a method in |MockPhaseMethods| that returns the desired
// phase.
NSEvent* MockScrollWheelEventWithPhase(SEL mockPhaseSelector, int32_t delta) {
  base::apple::ScopedCFTypeRef<CGEventRef> cg_event(
      CGEventCreateScrollWheelEvent(
          /*source=*/nullptr, kCGScrollEventUnitLine, 1, delta, 0));
  CGEventTimestamp timestamp = 0;
  CGEventSetTimestamp(cg_event.get(), timestamp);
  NSEvent* event = [NSEvent eventWithCGEvent:cg_event.get()];
  method_setImplementation(
      class_getInstanceMethod([NSEvent class], @selector(phase)),
      [MockPhaseMethods instanceMethodForSelector:mockPhaseSelector]);
  return event;
}

NSEvent* MockScrollWheelEventWithMomentumPhase(SEL mockPhaseSelector,
                                               int32_t delta) {
  // Create a fake event with phaseNone. This is for resetting the phase info
  // of CGEventRef.
  MockScrollWheelEventWithPhase(@selector(phaseNone), 0);
  base::apple::ScopedCFTypeRef<CGEventRef> cg_event(
      CGEventCreateScrollWheelEvent(
          /*source=*/nullptr, kCGScrollEventUnitLine, 1, delta, 0));
  CGEventTimestamp timestamp = 0;
  CGEventSetTimestamp(cg_event.get(), timestamp);
  NSEvent* event = [NSEvent eventWithCGEvent:cg_event.get()];
  method_setImplementation(
      class_getInstanceMethod([NSEvent class], @selector(momentumPhase)),
      [MockPhaseMethods instanceMethodForSelector:mockPhaseSelector]);
  return event;
}

NSEvent* MockScrollWheelEventWithoutPhase(int32_t delta) {
  return MockScrollWheelEventWithMomentumPhase(@selector(phaseNone), delta);
}

class MockRenderWidgetHostOwnerDelegate
    : public StubRenderWidgetHostOwnerDelegate {
 public:
  MOCK_METHOD1(SetBackgroundOpaque, void(bool opaque));
  MOCK_METHOD(void, RenderWidgetGotFocus, (), (override));
  MOCK_METHOD(void, RenderWidgetLostFocus, (), (override));
};

}  // namespace

class MockRenderWidgetHostImpl : public RenderWidgetHostImpl {
 public:
  using RenderWidgetHostImpl::render_input_router_;

  MockRenderWidgetHostImpl(RenderWidgetHostDelegate* delegate,
                           base::SafeRef<SiteInstanceGroup> site_instance_group,
                           int32_t routing_id,
                           bool for_frame_widget,
                           FrameTree* frame_tree = nullptr,
                           bool self_owned = false)
      : RenderWidgetHostImpl(
            frame_tree,
            self_owned,
            DefaultFrameSinkId(*site_instance_group, routing_id),
            delegate,
            std::move(site_instance_group),
            routing_id,
            /*hidden=*/false,
            /*renderer_initiated_creation=*/false) {
    SetupMockRenderInputRouter();

    mojo::AssociatedRemote<blink::mojom::WidgetHost> widget_host;
    BindWidgetInterfaces(widget_host.BindNewEndpointAndPassDedicatedReceiver(),
                         TestRenderWidgetHost::CreateStubWidgetRemote());
    if (for_frame_widget) {
      mojo::AssociatedRemote<blink::mojom::FrameWidgetHost> frame_widget_host;
      BindFrameWidgetInterfaces(
          frame_widget_host.BindNewEndpointAndPassDedicatedReceiver(),
          TestRenderWidgetHost::CreateStubFrameWidgetRemote());
    }
    RendererWidgetCreated(for_frame_widget);

    ON_CALL(*this, Focus())
        .WillByDefault(
            testing::Invoke(this, &MockRenderWidgetHostImpl::FocusImpl));
    ON_CALL(*this, Blur())
        .WillByDefault(
            testing::Invoke(this, &MockRenderWidgetHostImpl::BlurImpl));
  }

  MockRenderWidgetHostImpl(const MockRenderWidgetHostImpl&) = delete;
  MockRenderWidgetHostImpl& operator=(const MockRenderWidgetHostImpl&) = delete;

  ~MockRenderWidgetHostImpl() override = default;

  // Extracts |latency_info| and stores it in |last_wheel_event_latency_info_|.
  void ForwardWheelEventWithLatencyInfo(
      const blink::WebMouseWheelEvent& wheel_event,
      const ui::LatencyInfo& ui_latency) override {
    RenderWidgetHostImpl::ForwardWheelEventWithLatencyInfo(wheel_event,
                                                           ui_latency);
    last_wheel_event_latency_info_ = ui::LatencyInfo(ui_latency);
  }

  MOCK_METHOD0(Focus, void());
  MOCK_METHOD0(Blur, void());

  MockRenderInputRouter* mock_render_input_router() {
    return static_cast<MockRenderInputRouter*>(render_input_router_.get());
  }

  MockWidgetInputHandler* input_handler() {
    return mock_render_input_router()->mock_widget_input_handler_.get();
  }

  MockWidgetInputHandler::MessageVector GetAndResetDispatchedMessages() {
    return input_handler()->GetAndResetDispatchedMessages();
  }

  input::RenderInputRouter* GetRenderInputRouter() override {
    return render_input_router_.get();
  }

  const ui::LatencyInfo& LastWheelEventLatencyInfo() const {
    return last_wheel_event_latency_info_;
  }

 private:
  void FocusImpl() { RenderWidgetHostImpl::Focus(); }
  void BlurImpl() { RenderWidgetHostImpl::Blur(); }

  void SetupMockRenderInputRouter() {
    render_input_router_ = std::make_unique<MockRenderInputRouter>(
        this, MakeFlingScheduler(), this,
        base::SingleThreadTaskRunner::GetCurrentDefault());
    SetupInputRouter();
  }

  ui::LatencyInfo last_wheel_event_latency_info_;
};

class RenderWidgetHostViewMacTest : public RenderViewHostImplTestHarness {
 public:
  RenderWidgetHostViewMacTest() : rwhv_mac_(nullptr) {
  }

  RenderWidgetHostViewMacTest(const RenderWidgetHostViewMacTest&) = delete;
  RenderWidgetHostViewMacTest& operator=(const RenderWidgetHostViewMacTest&) =
      delete;

  void SetUp() override {
    mock_clock_.Advance(base::Milliseconds(100));
    ui::SetEventTickClockForTesting(&mock_clock_);
    RenderViewHostImplTestHarness::SetUp();

    browser_context_ = std::make_unique<TestBrowserContext>();
    process_host_ =
        std::make_unique<MockRenderProcessHost>(browser_context_.get());
    process_host_->Init();
    site_instance_group_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            browser_context_.get(), process_host_.get()));
    host_ = std::make_unique<MockRenderWidgetHostImpl>(
        &delegate_, site_instance_group_->GetSafeRef(),
        process_host_->GetNextRoutingID(),
        /*for_frame_widget=*/true, &contents()->GetPrimaryFrameTree());
    host_->set_owner_delegate(&mock_owner_delegate_);
    delegate_.set_focused_widget(host_.get());
    rwhv_mac_ = new RenderWidgetHostViewMac(host_.get());
    rwhv_cocoa_ = rwhv_mac_->GetInProcessNSView();

    window_ = [[CocoaTestHelperWindow alloc] init];
    window_.releasedWhenClosed = NO;
    window_.pretendIsKeyWindow = YES;
    [window_.contentView addSubview:rwhv_cocoa_];
    [rwhv_cocoa_ setFrame:window_.contentView.bounds];
    rwhv_mac_->ShowWithVisibility(PageVisibilityState::kVisible);

    // The `MockRenderWidgetHostImpl` constructed above does not go through the
    // initilization steps seen by an actual RWH in the browser.  This test
    // needs input event processing, and the paint-holding initialiation signal
    // below enables that.
    host_->InitializePaintHolding(false);

    base::RunLoop().RunUntilIdle();
  }

  void TearDown() override {
    ui::SetEventTickClockForTesting(nullptr);
    rwhv_cocoa_ = nil;
    // RenderWidgetHostImpls with an owner delegate are not expected to be self-
    // deleting.
    host_->ShutdownAndDestroyWidget(/*also_delete=*/false);
    host_.reset();
    process_host_->Cleanup();
    site_instance_group_.reset();
    process_host_.reset();
    browser_context_.reset();
    RecycleAndWait();
    RenderViewHostImplTestHarness::TearDown();
  }

  void RecycleAndWait() {
    pool_.Recycle();
    base::RunLoop().RunUntilIdle();
    pool_.Recycle();
  }

  void ActivateViewWithTextInputManager(RenderWidgetHostViewBase* view,
                                        ui::TextInputType type) {
    if (view && view->host()) {
      delegate_.set_focused_widget(view->host());
    }
    ui::mojom::TextInputState state;
    state.type = type;
    view->TextInputStateChanged(state);
  }

 protected:
  std::string selected_text() const {
    return base::UTF16ToUTF8(rwhv_mac_->GetTextSelection()->selected_text());
  }

  // Queries the active tooltip on `rwhv_cocoa_`. Relies on ToolTipBaseView
  // being its own NSViewToolTipOwner (same pattern as NativeWidgetMacTest).
  NSString* CurrentToolTip() const {
    return [rwhv_cocoa_ view:rwhv_cocoa_
            stringForToolTip:0
                       point:NSZeroPoint
                    userData:nullptr];
  }

  // Waits until at least one input event is sent to the renderer, and returns
  // the names of the input events sent until then.
  std::string WaitForDispatchedMessageNames() {
    MockWidgetInputHandler::MessageVector events;
    EXPECT_TRUE(base::test::RunUntil([&] {
      MockWidgetInputHandler::MessageVector new_events =
          host_->GetAndResetDispatchedMessages();
      std::move(new_events.begin(), new_events.end(),
                std::back_inserter(events));
      return !events.empty();
    }));
    return GetMessageNames(events);
  }

  MockRenderWidgetHostDelegate delegate_;

  std::unique_ptr<TestBrowserContext> browser_context_;
  std::unique_ptr<MockRenderProcessHost> process_host_;
  scoped_refptr<SiteInstanceGroup> site_instance_group_;
  testing::NiceMock<MockRenderWidgetHostOwnerDelegate> mock_owner_delegate_;
  std::unique_ptr<MockRenderWidgetHostImpl> host_;
  raw_ptr<RenderWidgetHostViewMac, DanglingUntriaged> rwhv_mac_ = nullptr;
  RenderWidgetHostViewCocoa* __strong rwhv_cocoa_;
  CocoaTestHelperWindow* __strong window_;

 private:
  // This class isn't derived from PlatformTest.
  STACK_ALLOCATED_IGNORE("https://crbug.com/1424190")
  base::apple::ScopedNSAutoreleasePool pool_;

  base::SimpleTestTickClock mock_clock_;
};

class RenderWidgetHostViewMacCachedFirstRectTest
    : public RenderWidgetHostViewMacTest,
      public ::testing::WithParamInterface<bool> {
 protected:
  using GetCachedFirstRectResult =
      RenderWidgetHostViewMac::GetCachedFirstRectResult;

  RenderWidgetHostViewMacCachedFirstRectTest() {
    allow_range_outside_selection_ = GetParam();
    scoped_feature_list_.InitWithFeatureState(
        features::kCachedFirstRectAllowRangeOutsideSelection,
        allow_range_outside_selection_);
  }

  // Expect that the result of GetCachedFirstRectForCharacterRange() is
  // `expected_result`. If the expected result is kFound, also expects that the
  // outputs match `expected_rect` and `expected_range`, otherwise they're
  // ignored.
  void ExpectCachedFirstRect(
      const gfx::Range& requested_range,
      GetCachedFirstRectResult expected_result,
      const gfx::Rect& expected_rect,
      const gfx::Range& expected_range,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(::testing::Message() << "requested_range " << requested_range
                                      << ", from " << location.ToString());
    gfx::Rect rect;
    // Make sure not crashing by passing nullptr instead of `actual_range`.
    EXPECT_EQ(rwhv_mac_->GetCachedFirstRectForCharacterRange(requested_range,
                                                             &rect, nullptr),
              expected_result);
    // If the result doesn't match, log the returned rect and range for
    // debugging.
    gfx::Range actual_range;
    ASSERT_EQ(rwhv_mac_->GetCachedFirstRectForCharacterRange(
                  requested_range, &rect, &actual_range),
              expected_result)
        << "rect " << rect.ToString() << " actual_range "
        << actual_range.ToString();
    if (expected_result == GetCachedFirstRectResult::kFound) {
      EXPECT_EQ(rect, expected_rect);
      EXPECT_EQ(actual_range, expected_range);
    }
  }

  GetCachedFirstRectResult RangeOutsideSelectionResult() const {
    if (allow_range_outside_selection_) {
      return GetCachedFirstRectResult::kFound;
    }
    return GetCachedFirstRectResult::kNotBoundedBySelection;
  }

  GetCachedFirstRectResult InvalidSelectionResult() const {
    if (allow_range_outside_selection_) {
      return GetCachedFirstRectResult::kFound;
    }
    return GetCachedFirstRectResult::kInvalidSelection;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  bool allow_range_outside_selection_;
};

INSTANTIATE_TEST_SUITE_P(OptimizeCachedFirstRect,
                         RenderWidgetHostViewMacCachedFirstRectTest,
                         Bool());

TEST_F(RenderWidgetHostViewMacTest, Basic) {
}

TEST_F(RenderWidgetHostViewMacTest, AcceptsFirstResponder) {
  // The RWHVCocoa should normally accept first responder status.
  EXPECT_TRUE(rwhv_cocoa_.acceptsFirstResponder);
}

TEST_F(RenderWidgetHostViewMacTest,
       AcceptsFirstMouseForClickPostedToInactiveApp) {
  ASSERT_FALSE(NSApp.active);
  base::apple::ScopedCFTypeRef<CGEventRef> cg_event(CGEventCreateMouseEvent(
      /*source=*/nullptr, kCGEventLeftMouseDown, CGPointZero,
      kCGMouseButtonLeft));

  CGEventSetIntegerValueField(cg_event.get(), kCGEventSourceUnixProcessID, 0);
  EXPECT_FALSE([rwhv_cocoa_
      acceptsFirstMouse:[NSEvent eventWithCGEvent:cg_event.get()]]);

  CGEventSetIntegerValueField(cg_event.get(), kCGEventSourceUnixProcessID,
                              getpid());
  EXPECT_FALSE([rwhv_cocoa_
      acceptsFirstMouse:[NSEvent eventWithCGEvent:cg_event.get()]]);

  CGEventSetIntegerValueField(cg_event.get(), kCGEventSourceUnixProcessID, 1);
  EXPECT_TRUE([rwhv_cocoa_
      acceptsFirstMouse:[NSEvent eventWithCGEvent:cg_event.get()]]);
}

// A mouse exited event arriving at a hidden view (synthesized by
// -[BaseView viewDidHide] when the view hides under the cursor) must still be
// delivered to the renderer so that stale :hover state is cleared. See
// https://crbug.com/548314090.
TEST_F(RenderWidgetHostViewMacTest, HiddenViewDeliversMouseExit) {
  rwhv_cocoa_.hidden = YES;
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ mouseEvent:cocoa_test_event_utils::ExitEvent(NSMakePoint(10, 10),
                                                            window_)];

  MockWidgetInputHandler::MessageVector events;
  ASSERT_TRUE(base::test::RunUntil([&] {
    MockWidgetInputHandler::MessageVector new_events =
        host_->GetAndResetDispatchedMessages();
    std::move(new_events.begin(), new_events.end(), std::back_inserter(events));
    return !events.empty();
  }));
  EXPECT_EQ("MouseLeave", GetMessageNames(events));
}

// A nested event-tracking loop, such as the one AppKit runs for a native
// <select> popup menu, can consume the left mouse-up so that the view never
// sees it. AppKit only sends mouse moved events while no button is pressed, so
// the next one must end the open mouse-down. Otherwise the view keeps handling
// moves over an overlapping view and both views fight over the cursor, e.g.
// the inspected page over docked DevTools after using a DevTools <select>.
// See https://crbug.com/573358004.
TEST_F(RenderWidgetHostViewMacTest, MouseMoveEndsOpenMouseDownWithoutMouseUp) {
  // Cover the right half of the view with an overlapping view.
  const NSRect bounds = window_.contentView.bounds;
  NSView* overlapping_view = [[NSView alloc]
      initWithFrame:NSMakeRect(NSMidX(bounds), NSMinY(bounds),
                               NSWidth(bounds) / 2, NSHeight(bounds))];
  [window_.contentView addSubview:overlapping_view];
  const NSPoint uncovered_point =
      NSMakePoint(NSMinX(bounds) + NSWidth(bounds) / 4, NSMidY(bounds));
  const NSPoint covered_point =
      NSMakePoint(NSMaxX(bounds) - NSWidth(bounds) / 4, NSMidY(bounds));

  [rwhv_cocoa_ mouseDown:cocoa_test_event_utils::LeftMouseDownAtPointInWindow(
                             uncovered_point, window_)];
  EXPECT_EQ("MouseDown", WaitForDispatchedMessageNames());

  // While the button is held, drags over the overlapping view still go to the
  // view where the mouse-down started.
  [rwhv_cocoa_
      mouseDragged:cocoa_test_event_utils::MouseEventAtPointInWindow(
                       covered_point, NSEventTypeLeftMouseDragged, window_, 1)];
  EXPECT_EQ("MouseMove", WaitForDispatchedMessageNames());

  // The mouse-up is consumed elsewhere. The next move over the overlapping view
  // is ignored again.
  [rwhv_cocoa_
      mouseMoved:cocoa_test_event_utils::MouseEventAtPointInWindow(
                     covered_point, NSEventTypeMouseMoved, window_, 0)];
  EXPECT_EQ("MouseLeave", WaitForDispatchedMessageNames());
}

// Same as above, but for the mouse leaving the view: the next mouse moved event
// must also end the drag that BaseView tracks from the mouse-down. Otherwise
// BaseView holds back the mouse exited event until that drag ends, which never
// happens, so the page never sees the mouse leave. If the page shows e.g. a
// pointer cursor where the mouse leaves it, that cursor stays stuck over the
// browser UI next to the page, such as the bookmark bar.
TEST_F(RenderWidgetHostViewMacTest, MouseExitAfterMouseDownWithoutMouseUp) {
  const NSRect bounds = window_.contentView.bounds;
  const NSPoint down_point = NSMakePoint(NSMidX(bounds), NSMidY(bounds));
  const NSPoint moved_point = NSMakePoint(NSMidX(bounds), NSMaxY(bounds) - 1);
  const NSPoint exit_point = NSMakePoint(NSMidX(bounds), NSMaxY(bounds) + 1);

  [rwhv_cocoa_ mouseDown:cocoa_test_event_utils::LeftMouseDownAtPointInWindow(
                             down_point, window_)];
  EXPECT_EQ("MouseDown", WaitForDispatchedMessageNames());

  // The mouse-up is consumed elsewhere, then the mouse moves within the view.
  [rwhv_cocoa_ mouseMoved:cocoa_test_event_utils::MouseEventAtPointInWindow(
                              moved_point, NSEventTypeMouseMoved, window_, 0)];
  EXPECT_EQ("MouseMove", WaitForDispatchedMessageNames());

  [rwhv_cocoa_
      mouseExited:cocoa_test_event_utils::ExitEvent(exit_point, window_)];
  EXPECT_EQ("MouseLeave", WaitForDispatchedMessageNames());
}

// This test verifies that RenderWidgetHostViewCocoa's implementation of
// NSTextInputClientConformance conforms to requirements.
TEST_F(RenderWidgetHostViewMacTest, NSTextInputClientConformance) {
  EXPECT_NSEQ(NSMakeRange(0, 0), rwhv_cocoa_.selectedRange);

  rwhv_mac_->SelectionChanged(u"llo, world!", 2, gfx::Range(5, 10),
                              /*set_by_script=*/false);
  EXPECT_NSEQ(NSMakeRange(5, 5), rwhv_cocoa_.selectedRange);

  NSRange actualRange = NSMakeRange(1u, 2u);
  NSAttributedString* actualString = [rwhv_cocoa_
      attributedSubstringForProposedRange:NSMakeRange(NSNotFound, 0u)
                              actualRange:&actualRange];
  EXPECT_EQ(nil, actualString);
  EXPECT_EQ(static_cast<NSUInteger>(NSNotFound), actualRange.location);
  EXPECT_EQ(0u, actualRange.length);

  actualString = [rwhv_cocoa_
      attributedSubstringForProposedRange:NSMakeRange(NSNotFound, 15u)
                              actualRange:&actualRange];
  EXPECT_EQ(nil, actualString);
  EXPECT_EQ(static_cast<NSUInteger>(NSNotFound), actualRange.location);
  EXPECT_EQ(0u, actualRange.length);
}

// Test that NSEvent of private use character won't generate keypress event
// http://crbug.com/459089
TEST_F(RenderWidgetHostViewMacTest, FilterNonPrintableCharacter) {
  // Simulate ctrl+F12, will produce a private use character but shouldn't
  // fire keypress event
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();

  EXPECT_EQ(0U, events.size());
  [rwhv_mac_->GetInProcessNSView()
      keyEvent:cocoa_test_event_utils::KeyEventWithKeyCode(
                   0x7B, 0xF70F, NSEventTypeKeyDown,
                   NSEventModifierFlagControl)];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();

  EXPECT_EQ("RawKeyDown", GetMessageNames(events));

  // Simulate ctrl+delete, will produce a private use character but shouldn't
  // fire keypress event
  [rwhv_mac_->GetInProcessNSView()
      keyEvent:cocoa_test_event_utils::KeyEventWithKeyCode(
                   0x2E, 0xF728, NSEventTypeKeyDown,
                   NSEventModifierFlagControl)];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("RawKeyDown", GetMessageNames(events));

  // Simulate a printable char, should generate keypress event
  [rwhv_mac_->GetInProcessNSView()
      keyEvent:cocoa_test_event_utils::KeyEventWithKeyCode(
                   0x58, 'x', NSEventTypeKeyDown, NSEventModifierFlagControl)];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("RawKeyDown Char", GetMessageNames(events));
}

TEST_F(RenderWidgetHostViewMacTest, ContextMenuKeyDownSendsContextMenuKey) {
  if (@available(macOS 15.0, *)) {
    NSEvent* event = cocoa_test_event_utils::KeyEventWithKeyCode(
        ui::VKEY_CONTROL, ui::VKEY_RETURN, NSEventTypeKeyDown,
        NSEventModifierFlagControl);
    [rwhv_mac_->GetInProcessNSView() contextMenuKeyDown:event];
  } else {
    GTEST_SKIP() << "Requires macOS 15 context menu key API.";
  }

  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("RawKeyDown", GetMessageNames(events));
  EXPECT_EQ(ui::VKEY_APPS, static_cast<const blink::WebKeyboardEvent&>(
                               events[0]->ToEvent()->Event()->Event())
                               .windows_key_code);
}

// Test that invalid |keyCode| shouldn't generate key events.
// https://crbug.com/601964
TEST_F(RenderWidgetHostViewMacTest, InvalidKeyCode) {
  // Simulate "Convert" key on JIS PC keyboard, will generate a
  // |NSEventTypeFlagsChanged| NSEvent with |keyCode| == 0xFF.
  [rwhv_mac_->GetInProcessNSView()
      keyEvent:cocoa_test_event_utils::KeyEventWithKeyCode(
                   0xFF, 0, NSEventTypeFlagsChanged, 0)];
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0U, host_->GetAndResetDispatchedMessages().size());
}

// Regression test for https://crbug.com/582864500: when a key (such as Escape)
// is released during a macOS fullscreen Space transition, AppKit swallows the
// NSEventTypeKeyUp event. Verify that a balancing KeyUp is synthesized once
// NSWindowDidExitFullScreenNotification fires, and any late duplicate KeyUp is
// suppressed.
TEST_F(RenderWidgetHostViewMacTest,
       SynthesizesMissingKeyUpAfterExitFullScreen) {
  rwhv_cocoa_.isKeyDownForTesting = ^(unsigned short key_code) {
    return NO;
  };
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/true, ui::VKEY_ESCAPE, 0)];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_THAT(GetMessageNames(events), ::testing::HasSubstr("RawKeyDown"));
  EXPECT_FALSE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_Escape]);

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidExitFullScreenNotification
                    object:window_];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  ASSERT_TRUE(events[0]->ToEvent());

  const auto& key_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(ui::VKEY_ESCAPE, key_up.windows_key_code);
  EXPECT_EQ(kVK_Escape, key_up.native_key_code);
  EXPECT_EQ(static_cast<int>(ui::DomCode::ESCAPE), key_up.dom_code);
  EXPECT_EQ(ui::DomKey::ESCAPE, key_up.dom_key);
  EXPECT_TRUE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_Escape]);

  // A subsequent NSEventTypeKeyUp for Escape must be ignored as unmatched.
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/false, ui::VKEY_ESCAPE, 0)];
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());
}

// Verify that if a key is still held down when a fullscreen transition
// finishes, no premature KeyUp is synthesized and the real KeyUp is still
// delivered when the user eventually releases the key.
TEST_F(RenderWidgetHostViewMacTest,
       DoesNotSynthesizeKeyUpWhenKeyRemainsPressedAfterFullScreenTransition) {
  rwhv_cocoa_.isKeyDownForTesting = ^(unsigned short key_code) {
    return YES;
  };
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/true, ui::VKEY_ESCAPE, 0)];
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(host_->GetAndResetDispatchedMessages().empty());
  EXPECT_FALSE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_Escape]);

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidExitFullScreenNotification
                    object:window_];
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());
  EXPECT_FALSE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_Escape]);

  // Releasing the key after the transition delivers KeyUp normally.
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/false, ui::VKEY_ESCAPE, 0)];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("KeyUp", GetMessageNames(events));
  EXPECT_TRUE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_Escape]);
}

// Verify that NSWindowDidEnterFullScreenNotification also synthesizes KeyUp
// only for keys that were released during the transition while preserving keys
// that remain pressed.
TEST_F(RenderWidgetHostViewMacTest,
       SynthesizesMissingKeyUpAfterEnterFullScreen) {
  rwhv_cocoa_.isKeyDownForTesting = ^(unsigned short key_code) {
    return key_code == kVK_ANSI_A ? YES : NO;
  };
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/true, ui::VKEY_A, 0)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/true, ui::VKEY_F, 0)];
  base::RunLoop().RunUntilIdle();
  host_->GetAndResetDispatchedMessages();

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidEnterFullScreenNotification
                    object:window_];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  ASSERT_TRUE(events[0]->ToEvent());

  const auto& key_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(ui::VKEY_F, key_up.windows_key_code);
  EXPECT_EQ(kVK_ANSI_F, key_up.native_key_code);
  EXPECT_EQ(static_cast<int>(ui::DomCode::US_F), key_up.dom_code);
  EXPECT_EQ(ui::DomKey::FromCharacter('f'), key_up.dom_key);

  EXPECT_TRUE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_ANSI_F]);
  EXPECT_FALSE([rwhv_cocoa_ suppressNextKeyUpForTesting:kVK_ANSI_A]);
}

class RenderWidgetHostViewMacModifierSynthesisTest
    : public RenderWidgetHostViewMacTest {
 public:
  RenderWidgetHostViewMacModifierSynthesisTest() {
    feature_list_.InitAndEnableFeature(
        features::kSynthesizeMissingModifierKeyUps);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for https://crbug.com/40758208: when a screenshot shortcut
// (e.g., Cmd+Shift+4) invokes screencaptureui, WindowServer routes
// FlagsChanged events to the key thief so Chrome never sees the Shift/Command
// releases. Verify that balancing KeyUp events are synthesized once
// NSWindowDidBecomeKeyNotification fires, and any late duplicate real
// FlagsChanged key-up is suppressed once.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       SynthesizesMissingModifierKeyUpsOnWindowDidBecomeKey) {
  const NSEventModifierFlags left_cmd =
      NSEventModifierFlagCommand | NX_DEVICELCMDKEYMASK;
  const NSEventModifierFlags left_cmd_shift =
      left_cmd | NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_cmd_shift];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_cmd_shift)];
  EXPECT_EQ("RawKeyDown RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Both modifiers are released while screencaptureui holds stolen key focus.
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp KeyUp", GetMessageNames(events));
  ASSERT_TRUE(events[0]->ToEvent());
  ASSERT_TRUE(events[1]->ToEvent());

  const auto& meta_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(ui::VKEY_LWIN, meta_up.windows_key_code);
  EXPECT_EQ(kVK_Command, meta_up.native_key_code);
  EXPECT_EQ(static_cast<int>(ui::DomCode::META_LEFT), meta_up.dom_code);
  EXPECT_EQ(ui::DomKey::META, meta_up.dom_key);
  EXPECT_EQ(0, meta_up.GetModifiers() & (blink::WebInputEvent::kMetaKey |
                                         blink::WebInputEvent::kShiftKey));

  const auto& shift_up = static_cast<const blink::WebKeyboardEvent&>(
      events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(ui::VKEY_SHIFT, shift_up.windows_key_code);
  EXPECT_EQ(kVK_Shift, shift_up.native_key_code);
  EXPECT_EQ(static_cast<int>(ui::DomCode::SHIFT_LEFT), shift_up.dom_code);
  EXPECT_EQ(ui::DomKey::SHIFT, shift_up.dom_key);
  EXPECT_EQ(0, shift_up.GetModifiers() & (blink::WebInputEvent::kMetaKey |
                                          blink::WebInputEvent::kShiftKey));

  // Late queued real FlagsChanged key-ups must be suppressed once.
  [rwhv_cocoa_
      keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(kVK_Shift, 0)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, 0)];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());

  // Subsequent normal press and release of Shift still works.
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [rwhv_cocoa_
      keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(kVK_Shift, 0)];
  EXPECT_EQ("RawKeyDown KeyUp",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));
}

// Verify that modifiers still physically held when key focus returns are not
// prematurely released, and still receive their real KeyUp when released later.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       DoesNotSynthesizeModifierKeyUpWhileStillHeldOnWindowDidBecomeKey) {
  const NSEventModifierFlags left_cmd =
      NSEventModifierFlagCommand | NX_DEVICELCMDKEYMASK;
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  const NSEventModifierFlags left_cmd_shift = left_cmd | left_shift;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_cmd_shift];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_cmd_shift)];
  ASSERT_EQ("RawKeyDown RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Command was released while focus was stolen, but Shift is still held.
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  ASSERT_TRUE(events[0]->ToEvent());

  const auto& meta_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Command, meta_up.native_key_code);
  EXPECT_NE(0, meta_up.GetModifiers() & blink::WebInputEvent::kShiftKey);
  EXPECT_EQ(0, meta_up.GetModifiers() & blink::WebInputEvent::kMetaKey);

  // Releasing Shift later dispatches the real KeyUp normally.
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [rwhv_cocoa_
      keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(kVK_Shift, 0)];
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  const auto& shift_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Shift, shift_up.native_key_code);
}

// Verify that device-dependent flags distinguish left vs right modifier keys
// (such as kVK_RightShift, which CGEventSourceKeyState does not track).
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       SynthesizesMissingRightModifierKeyUpUsingDeviceDependentFlags) {
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  const NSEventModifierFlags both_shifts = left_shift | NX_DEVICERSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:both_shifts];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_RightShift, both_shifts)];
  ASSERT_EQ("RawKeyDown RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Right Shift was released while Left Shift remains held.
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  ASSERT_TRUE(events[0]->ToEvent());

  const auto& right_shift_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(ui::VKEY_SHIFT, right_shift_up.windows_key_code);
  EXPECT_EQ(kVK_RightShift, right_shift_up.native_key_code);
  EXPECT_EQ(static_cast<int>(ui::DomCode::SHIFT_RIGHT),
            right_shift_up.dom_code);
  EXPECT_EQ(ui::DomKey::SHIFT, right_shift_up.dom_key);
  EXPECT_NE(0, right_shift_up.GetModifiers() & blink::WebInputEvent::kShiftKey);
  EXPECT_NE(0, right_shift_up.GetModifiers() & blink::WebInputEvent::kIsRight);

  // Left Shift is still tracked and delivers its real KeyUp when released.
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [rwhv_cocoa_
      keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(kVK_Shift, 0)];
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  const auto& left_shift_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Shift, left_shift_up.native_key_code);
  EXPECT_EQ(static_cast<int>(ui::DomCode::SHIFT_LEFT), left_shift_up.dom_code);
}

// Verify that FlagsChanged with keyCode == 0 never forwards VKEY_A (preserving
// https://crbug.com/41417449), never synthesizes key-downs, and only
// synthesizes key-ups for tracked modifiers confirmed up in both event and
// system flags.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       FlagsChangedWithZeroKeyCodeSynthesizesOnlyTrackedReleasedModifiers) {
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  host_->GetAndResetDispatchedMessages();

  // AppleScript-style synthetic FlagsChanged with keyCode == 0 and no tracked
  // modifiers must be completely ignored.
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            0, NSEventModifierFlagCommand)];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());

  const NSEventModifierFlags left_cmd =
      NSEventModifierFlagCommand | NX_DEVICELCMDKEYMASK;
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  const NSEventModifierFlags left_cmd_shift = left_cmd | left_shift;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_cmd_shift];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_cmd_shift)];
  ASSERT_EQ("RawKeyDown RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // If Shift is still physically held when a synthetic keyCode == 0, flags == 0
  // arrives, only Command (which is actually up) is released.
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(0, 0)];
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  const auto& meta_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Command, meta_up.native_key_code);
  EXPECT_EQ(ui::DomKey::META, meta_up.dom_key);

  // Once Shift is also up, keyCode == 0, flags == 0 synthesizes Shift KeyUp.
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(0, 0)];
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp", GetMessageNames(events));
  const auto& shift_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Shift, shift_up.native_key_code);
  EXPECT_EQ(ui::DomKey::SHIFT, shift_up.dom_key);
}

// Verify that fullscreen transitions synthesize missing non-modifier KeyUps
// before modifier KeyUps (preserving chord modifiers on the non-modifier
// KeyUp), and also reconcile modifiers when no non-modifier key-downs are
// unmatched.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       SynthesizesMissingModifierKeyUpsAfterFullScreenTransition) {
  const NSEventModifierFlags left_cmd =
      NSEventModifierFlagCommand | NX_DEVICELCMDKEYMASK;
  const NSEventModifierFlags left_cmd_ctrl =
      left_cmd | NSEventModifierFlagControl | NX_DEVICELCTLKEYMASK;
  rwhv_cocoa_.isKeyDownForTesting = ^(unsigned short key_code) {
    return NO;
  };
  [rwhv_cocoa_ setModifierFlagsForTesting:left_cmd_ctrl];
  host_->GetAndResetDispatchedMessages();

  // Press Cmd + F and release both during a fullscreen transition.
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/true, ui::VKEY_F, left_cmd)];
  ASSERT_FALSE(host_->GetAndResetDispatchedMessages().empty());

  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidEnterFullScreenNotification
                    object:window_];

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp KeyUp", GetMessageNames(events));
  const auto& f_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  const auto& cmd_up = static_cast<const blink::WebKeyboardEvent&>(
      events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_ANSI_F, f_up.native_key_code);
  EXPECT_NE(0, f_up.GetModifiers() & blink::WebInputEvent::kMetaKey);
  EXPECT_EQ(kVK_Command, cmd_up.native_key_code);
  EXPECT_EQ(0, cmd_up.GetModifiers() & blink::WebInputEvent::kMetaKey);

  // Also verify modifier-only reconciliation when _unmatchedKeyDownEvents is
  // empty.
  [rwhv_cocoa_ setModifierFlagsForTesting:left_cmd_ctrl];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Control, left_cmd_ctrl)];
  ASSERT_EQ("RawKeyDown RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidExitFullScreenNotification
                    object:window_];

  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp KeyUp", GetMessageNames(events));
  const auto& meta_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  const auto& ctrl_up = static_cast<const blink::WebKeyboardEvent&>(
      events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Command, meta_up.native_key_code);
  EXPECT_EQ(kVK_Control, ctrl_up.native_key_code);
}

// Verify that if a modifier release is dropped without a focus notification
// (e.g., a non-focus-stealing sticky hotkey), subsequent mouse or key events
// reconcile and dispatch the missing modifier KeyUp before the new event,
// without falsely releasing on crossing events or when the event itself still
// carries the modifier.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       SynthesizesMissingModifierKeyUpsBeforeNextMouseAndKeyEvents) {
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // A mouse move that still carries Shift must not prematurely release Shift
  // even if physical hardware flags are 0 (e.g., synthetic tests).
  NSEvent* shifted_move = [NSEvent mouseEventWithType:NSEventTypeMouseMoved
                                             location:NSMakePoint(10, 10)
                                        modifierFlags:NSEventModifierFlagShift
                                            timestamp:1.0
                                         windowNumber:window_.windowNumber
                                              context:nil
                                          eventNumber:0
                                           clickCount:0
                                             pressure:0];
  [rwhv_cocoa_ mouseEvent:shifted_move];
  EXPECT_EQ("MouseMove",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Crossing events (such as BaseView's synthetic mouseExited with
  // modifierFlags == 0 on hide) must not prematurely release Shift.
  [rwhv_cocoa_ mouseEvent:cocoa_test_event_utils::ExitEvent(NSMakePoint(10, 10),
                                                            window_)];
  EXPECT_THAT(GetMessageNames(host_->GetAndResetDispatchedMessages()),
              ::testing::Not(::testing::HasSubstr("KeyUp")));

  // Once a mouse move arrives with Shift cleared (matching system flags == 0),
  // Shift KeyUp is synthesized before the MouseMove.
  NSEvent* unshifted_move = [NSEvent mouseEventWithType:NSEventTypeMouseMoved
                                               location:NSMakePoint(20, 20)
                                          modifierFlags:0
                                              timestamp:2.0
                                           windowNumber:window_.windowNumber
                                                context:nil
                                            eventNumber:0
                                             clickCount:0
                                               pressure:0];
  [rwhv_cocoa_ mouseEvent:unshifted_move];
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp MouseMove", GetMessageNames(events));
  const auto& shift_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Shift, shift_up.native_key_code);

  // Same defensive reconciliation before the next keyDown.
  const NSEventModifierFlags left_cmd =
      NSEventModifierFlagCommand | NX_DEVICELCMDKEYMASK;
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::SynthesizeKeyEvent(
                            window_, /*keyDown=*/true, ui::VKEY_A, 0)];
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_GE(events.size(), 2U);
  EXPECT_EQ("KeyUp", events[0]->name());
  const auto& meta_up = static_cast<const blink::WebKeyboardEvent&>(
      events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(kVK_Command, meta_up.native_key_code);
  EXPECT_EQ("RawKeyDown", events[1]->name());

  // When a real FlagsChanged key-up arrives for Shift after Command's release
  // was dropped, Command KeyUp is synthesized first and Shift's own real
  // FlagsChanged key-up is forwarded natively (not duplicated).
  const NSEventModifierFlags left_cmd_shift = left_cmd | left_shift;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_cmd_shift];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Command, left_cmd)];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_cmd_shift)];
  ASSERT_EQ("RawKeyDown RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [rwhv_cocoa_
      keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(kVK_Shift, 0)];
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("KeyUp KeyUp", GetMessageNames(events));
  EXPECT_EQ(kVK_Command, static_cast<const blink::WebKeyboardEvent&>(
                             events[0]->ToEvent()->Event()->Event())
                             .native_key_code);
  EXPECT_EQ(kVK_Shift, static_cast<const blink::WebKeyboardEvent&>(
                           events[1]->ToEvent()->Event()->Event())
                           .native_key_code);
}

// Verify that resigning first responder clears tracked modifiers so focus
// moving to another view (such as the omnibox) does not later synthesize stale
// modifier KeyUps into this view.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       ResignFirstResponderClearsTrackedModifierKeyDowns) {
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  [rwhv_cocoa_ resignFirstResponder];
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());
}

// Verify that hiding the view (e.g., tab switch / BFCache) clears tracked
// modifiers, and that NSWindowDidBecomeKeyNotification when the window is not
// actually key (e.g., a tab-modal dialog stole key status) defers synthesis
// until the window truly becomes key.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       ViewHideAndNonKeyWindowSuppressStaleModifierSynthesis) {
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  host_->GetAndResetDispatchedMessages();

  // When a tab-modal dialog steals key status, isKeyTrackingWindowKey is NO;
  // neither windowDidBecomeKey: nor mouseMoved: should consume and drop the
  // tracked Shift KeyUp before the window becomes key again.
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  window_.pretendIsKeyWindow = NO;
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());

  NSEvent* unshifted_move = [NSEvent mouseEventWithType:NSEventTypeMouseMoved
                                               location:NSMakePoint(20, 20)
                                          modifierFlags:0
                                              timestamp:2.0
                                           windowNumber:window_.windowNumber
                                                context:nil
                                            eventNumber:0
                                             clickCount:0
                                               pressure:0];
  [rwhv_cocoa_ mouseEvent:unshifted_move];
  EXPECT_THAT(GetMessageNames(host_->GetAndResetDispatchedMessages()),
              ::testing::Not(::testing::HasSubstr("KeyUp")));

  // Once the window actually becomes key, the tracked Shift KeyUp is
  // synthesized.
  window_.pretendIsKeyWindow = YES;
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  ASSERT_EQ("KeyUp", GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Hiding the view clears tracked modifier state so hidden/BFCached views do
  // not synthesize stale KeyUps on later window activation, even after being
  // shown again.
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  rwhv_cocoa_.hidden = YES;
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());

  rwhv_cocoa_.hidden = NO;
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());
}

// Verify that a real key-window resignation clears one-shot duplicate-release
// suppression so a real modifier release in the next focus session is not
// swallowed.
TEST_F(RenderWidgetHostViewMacModifierSynthesisTest,
       WindowDidResignKeyClearsSuppressedModifierKeyUps) {
  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Synthesize Shift KeyUp on windowDidBecomeKey: (adds Shift to the
  // suppression set).
  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  ASSERT_EQ("KeyUp", GetMessageNames(host_->GetAndResetDispatchedMessages()));

  // Real key-window resignation clears the suppression set.
  window_.pretendIsKeyWindow = NO;
  [rwhv_cocoa_
      windowDidResignKey:
          [NSNotification notificationWithName:NSWindowDidResignKeyNotification
                                        object:window_]];
  window_.pretendIsKeyWindow = YES;

  // A real modifier release in the next focus session (e.g., Shift held while
  // clicking back into Chrome, then released) must not be swallowed.
  [rwhv_cocoa_
      keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(kVK_Shift, 0)];
  EXPECT_EQ("KeyUp", GetMessageNames(host_->GetAndResetDispatchedMessages()));
}

// Verify that disabling the kill switch restores original behavior (no
// synthesized modifier KeyUps).
TEST_F(RenderWidgetHostViewMacTest,
       ModifierKeyUpSynthesisDisabledByFeatureFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kSynthesizeMissingModifierKeyUps);

  const NSEventModifierFlags left_shift =
      NSEventModifierFlagShift | NX_DEVICELSHIFTKEYMASK;
  [rwhv_cocoa_ setModifierFlagsForTesting:left_shift];
  host_->GetAndResetDispatchedMessages();

  [rwhv_cocoa_ keyEvent:cocoa_test_event_utils::KeyEventWithModifierOnly(
                            kVK_Shift, left_shift)];
  ASSERT_EQ("RawKeyDown",
            GetMessageNames(host_->GetAndResetDispatchedMessages()));

  [rwhv_cocoa_ setModifierFlagsForTesting:0];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSWindowDidBecomeKeyNotification
                    object:window_];
  EXPECT_TRUE(host_->GetAndResetDispatchedMessages().empty());
}

TEST_P(RenderWidgetHostViewMacCachedFirstRectTest,
       GetFirstRectForCharacterRangeCaretCase) {
  const std::u16string kDummyString = u"hogehoge";
  const size_t kDummyOffset = 0;

  gfx::Rect caret_rect(10, 11, 0, 10);
  gfx::Range caret_range(0, 0);

  rwhv_mac_->SelectionChanged(kDummyString, kDummyOffset, caret_range,
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);
  // `actual_range` is the requested range since it matches the caret.
  ExpectCachedFirstRect(gfx::Range(0, 0), GetCachedFirstRectResult::kFound,
                        caret_rect, gfx::Range(0, 0));
  ExpectCachedFirstRect(gfx::Range(0, 1), GetCachedFirstRectResult::kFound,
                        caret_rect, gfx::Range(0, 1));

  // Requested range outside selection. If allowed, `actual_range` is the
  // selection range.
  ExpectCachedFirstRect(gfx::Range(1, 1), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(2, 3), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);

  // Caret moved.
  caret_rect = gfx::Rect(20, 11, 0, 10);
  caret_range = gfx::Range(1, 1);
  rwhv_mac_->SelectionChanged(kDummyString, kDummyOffset, caret_range,
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);
  ExpectCachedFirstRect(gfx::Range(1, 1), GetCachedFirstRectResult::kFound,
                        caret_rect, gfx::Range(1, 1));
  ExpectCachedFirstRect(gfx::Range(0, 0), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 2), GetCachedFirstRectResult::kFound,
                        caret_rect, gfx::Range(1, 2));
  ExpectCachedFirstRect(gfx::Range(2, 3), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);

  // Caret outside selection bounds.
  caret_range = gfx::Range(1, 2);
  rwhv_mac_->SelectionChanged(kDummyString, kDummyOffset, caret_range,
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(
      caret_rect, base::i18n::LEFT_TO_RIGHT, gfx::Rect(30, 11, 0, 10),
      base::i18n::LEFT_TO_RIGHT, gfx::Rect(), false);
  ExpectCachedFirstRect(gfx::Range(0, 0), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(0, 1), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 1), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 2), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(2, 2), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
}

TEST_P(RenderWidgetHostViewMacCachedFirstRectTest, UpdateCompositionNotSent) {
  ActivateViewWithTextInputManager(rwhv_mac_, ui::TEXT_INPUT_TYPE_TEXT);

  // If there are no updates from renderer, always return selection position.
  ExpectCachedFirstRect(gfx::Range(0, 0), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(0, 1), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(1, 0), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(1, 1), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(1, 2), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());

  const std::u16string kDummyString = u"hogehoge";
  const size_t kDummyOffset = 0;

  gfx::Rect caret_rect(10, 11, 0, 10);
  gfx::Rect focus_rect(10, 11, 20, 10);
  gfx::Range caret_range(1, 2);

  rwhv_mac_->SelectionChanged(kDummyString, kDummyOffset, caret_range,
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    focus_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);

  ExpectCachedFirstRect(gfx::Range(0, 0), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(0, 1), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 0), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 1), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 2), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
}

TEST_P(RenderWidgetHostViewMacCachedFirstRectTest,
       UpdateCompositionEmptyVector) {
  ActivateViewWithTextInputManager(rwhv_mac_, ui::TEXT_INPUT_TYPE_TEXT);

  // If the firstRectForCharacterRange is failed in renderer, empty rect vector
  // is sent. Make sure this does not crash.
  rwhv_mac_->ImeCompositionRangeChanged(gfx::Range(2, 12),
                                        std::vector<gfx::Rect>());

  // Empty composition range will fall back to the selection, which doesn't
  // exist.
  ExpectCachedFirstRect(gfx::Range(2, 11), InvalidSelectionResult(),
                        gfx::Rect(), gfx::Range::InvalidRange());

  // If there's a selection, maybe fall back to it.
  const std::u16string kDummyString = u"hogehoge";
  const size_t kDummyOffset = 0;

  gfx::Rect caret_rect(10, 11, 0, 10);
  gfx::Rect focus_rect(10, 11, 50, 10);
  gfx::Range caret_range(2, 5);

  rwhv_mac_->SelectionChanged(kDummyString, kDummyOffset, caret_range,
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    focus_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);

  ExpectCachedFirstRect(gfx::Range(2, 4), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(2, 11), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
}

TEST_P(RenderWidgetHostViewMacCachedFirstRectTest,
       UpdateCompositionSingleLineCase) {
  ActivateViewWithTextInputManager(rwhv_mac_, ui::TEXT_INPUT_TYPE_TEXT);
  const gfx::Point kOrigin(10, 11);
  const gfx::Size kBoundsUnit(10, 20);

  const int kCompositionLength = 10;
  std::vector<gfx::Rect> composition_bounds;
  const int kCompositionStart = 3;
  const gfx::Range kCompositionRange(kCompositionStart,
                                    kCompositionStart + kCompositionLength);
  GenerateCompositionRectArray(kOrigin,
                               kBoundsUnit,
                               kCompositionLength,
                               std::vector<size_t>(),
                               &composition_bounds);
  rwhv_mac_->ImeCompositionRangeChanged(kCompositionRange, composition_bounds);

  // Out of range requests will fall back to the selection, which doesn't exist.
  ExpectCachedFirstRect(gfx::Range(0, 0), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(1, 1), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(1, 2), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());
  ExpectCachedFirstRect(gfx::Range(2, 2), InvalidSelectionResult(), gfx::Rect(),
                        gfx::Range::InvalidRange());

  // If there's a selection, maybe fall back to it.
  const std::u16string kDummyString = u"hogehoge";
  const size_t kDummyOffset = 0;

  gfx::Rect caret_rect(10, 11, 0, 10);
  gfx::Rect focus_rect(10, 11, 50, 10);
  gfx::Range caret_range(1, 2);

  rwhv_mac_->SelectionChanged(kDummyString, kDummyOffset, caret_range,
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    focus_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);

  // Out of composition range and outside selection.
  ExpectCachedFirstRect(gfx::Range(0, 0), RangeOutsideSelectionResult(),
                        caret_rect, caret_range);
  // Out of composition range but inside selection.
  ExpectCachedFirstRect(gfx::Range(1, 1), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(1, 2), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);
  ExpectCachedFirstRect(gfx::Range(2, 2), GetCachedFirstRectResult::kFound,
                        caret_rect, caret_range);

  // Inside composition range. Selection is ignored.

  // 10th rect starts at position 13.
  gfx::Rect tenth_rect(kOrigin, gfx::Size(0, kBoundsUnit.height()));
  tenth_rect.Offset(10 * kBoundsUnit.width(), 0);
  ExpectCachedFirstRect(gfx::Range(13, 14), GetCachedFirstRectResult::kFound,
                        tenth_rect, gfx::Range(13, 13));
  ExpectCachedFirstRect(gfx::Range(14, 15), GetCachedFirstRectResult::kFound,
                        tenth_rect, gfx::Range(13, 13));

  for (int i = 0; i <= kCompositionLength; ++i) {
    for (int j = 0; j <= kCompositionLength - i; ++j) {
      const gfx::Range range(i, i + j);
      const gfx::Rect expected_rect = GetExpectedRect(kOrigin,
                                                      kBoundsUnit,
                                                      range,
                                                      0);
      const gfx::Range request_range = gfx::Range(
          kCompositionStart + range.start(), kCompositionStart + range.end());
      ExpectCachedFirstRect(request_range, GetCachedFirstRectResult::kFound,
                            expected_rect, request_range);
    }
  }
}

TEST_P(RenderWidgetHostViewMacCachedFirstRectTest,
       UpdateCompositionMultilineCase) {
  ActivateViewWithTextInputManager(rwhv_mac_, ui::TEXT_INPUT_TYPE_TEXT);
  const gfx::Point kOrigin(10, 11);
  const gfx::Size kBoundsUnit(10, 20);

  const int kCompositionLength = 30;
  std::vector<gfx::Rect> composition_bounds;
  const gfx::Range kCompositionRange(0, kCompositionLength);
  // Set breaking point at 10 and 20.
  std::vector<size_t> break_points;
  break_points.push_back(10);
  break_points.push_back(20);
  GenerateCompositionRectArray(kOrigin,
                               kBoundsUnit,
                               kCompositionLength,
                               break_points,
                               &composition_bounds);
  rwhv_mac_->ImeCompositionRangeChanged(kCompositionRange, composition_bounds);

  // Range doesn't contain line breaking point.
  gfx::Range range;
  range = gfx::Range(5, 8);
  ExpectCachedFirstRect(range, GetCachedFirstRectResult::kFound,
                        GetExpectedRect(kOrigin, kBoundsUnit, range, 0), range);
  range = gfx::Range(15, 18);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(5, 8), 1), range);
  range = gfx::Range(25, 28);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(5, 8), 2), range);

  // Range contains line breaking point.
  range = gfx::Range(8, 12);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(8, 10), 0),
      gfx::Range(8, 10));
  range = gfx::Range(18, 22);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(8, 10), 1),
      gfx::Range(18, 20));

  // Start point is line breaking point.
  range = gfx::Range(10, 12);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(0, 2), 1),
      gfx::Range(10, 12));
  range = gfx::Range(20, 22);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(0, 2), 2),
      gfx::Range(20, 22));

  // End point is line breaking point.
  range = gfx::Range(5, 10);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(5, 10), 0),
      gfx::Range(5, 10));
  range = gfx::Range(15, 20);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(5, 10), 1),
      gfx::Range(15, 20));

  // Start and end point are same line breaking point.
  range = gfx::Range(10, 10);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(0, 0), 1),
      gfx::Range(10, 10));
  range = gfx::Range(20, 20);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(0, 0), 2),
      gfx::Range(20, 20));

  // Start and end point are different line breaking point.
  range = gfx::Range(10, 20);
  ExpectCachedFirstRect(
      range, GetCachedFirstRectResult::kFound,
      GetExpectedRect(kOrigin, kBoundsUnit, gfx::Range(0, 10), 1),
      gfx::Range(10, 20));
}

// Check that events coming from AppKit via -[NSTextInputClient
// firstRectForCharacterRange:actualRange] are handled in a sane manner if they
// arrive after the C++ RenderWidgetHostView is destroyed.
TEST_F(RenderWidgetHostViewMacTest, CompositionEventAfterDestroy) {
  ActivateViewWithTextInputManager(rwhv_mac_, ui::TEXT_INPUT_TYPE_TEXT);
  const gfx::Rect composition_bounds(0, 0, 30, 40);
  const gfx::Range range(0, 1);
  rwhv_mac_->ImeCompositionRangeChanged(
      range, std::vector<gfx::Rect>(1, composition_bounds));

  NSRange actual_range = NSMakeRange(0, 0);

  NSRect rect = [rwhv_cocoa_ firstRectForCharacterRange:range.ToNSRange()
                                            actualRange:&actual_range];
  EXPECT_EQ(30, rect.size.width);
  EXPECT_EQ(40, rect.size.height);
  EXPECT_EQ(range, gfx::Range(actual_range));

  rwhv_mac_->DestroyOrDefer();
  actual_range = NSMakeRange(0, 0);
  rect = [rwhv_cocoa_ firstRectForCharacterRange:range.ToNSRange()
                                     actualRange:&actual_range];
  EXPECT_NSEQ(NSZeroRect, rect);
  EXPECT_EQ(gfx::Range(), gfx::Range(actual_range));
}

namespace {

// Destroys the supplied RenderWidgetHostViewMac the first time a gesture event
// is observed on the associated RenderWidgetHost.
class ViewDestroyingInputEventObserver
    : public RenderWidgetHost::InputEventObserver {
 public:
  explicit ViewDestroyingInputEventObserver(RenderWidgetHostViewMac* view)
      : view_(view) {}

  void OnInputEvent(const RenderWidgetHost& host,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override {
    if (view_ && blink::WebInputEvent::IsGestureEventType(event.GetType())) {
      gesture_event_seen_ = true;
      view_.ExtractAsDangling()->DestroyOrDefer();
    }
  }

  bool gesture_event_seen() const { return gesture_event_seen_; }

 private:
  raw_ptr<RenderWidgetHostViewMac> view_;
  bool gesture_event_seen_ = false;
};

}  // namespace

// Tests that ProcessAckedTouchEvent does not access |this| after the view has
// been synchronously destroyed during gesture dispatch from OnTouchEventAck.
TEST_F(RenderWidgetHostViewMacTest,
       ProcessAckedTouchEventAfterViewDestroyedDuringGestureDispatch) {
  blink::SyntheticWebTouchEvent touch_event;
  touch_event.PressPoint(10, 10);
  ASSERT_TRUE(rwhv_mac_->GetFilteredGestureProviderForTesting()
                  ->OnTouchEvent(MotionEventWeb(touch_event))
                  .succeeded);

  input::TouchEventWithLatencyInfo touch_start_with_latency(touch_event);
  rwhv_mac_->ProcessAckedTouchEvent(
      touch_start_with_latency,
      blink::mojom::InputEventResultState::kNotConsumed);

  touch_event.MovePoint(0, 80, 80);
  ASSERT_TRUE(rwhv_mac_->GetFilteredGestureProviderForTesting()
                  ->OnTouchEvent(MotionEventWeb(touch_event))
                  .succeeded);

  ViewDestroyingInputEventObserver observer(rwhv_mac_);
  host_->AddInputEventObserver(&observer);

  input::TouchEventWithLatencyInfo touch_move_with_latency(touch_event);
  touch_move_with_latency.event.touch_start_or_first_touch_move = true;
  rwhv_mac_->ProcessAckedTouchEvent(
      touch_move_with_latency, blink::mojom::InputEventResultState::kConsumed);

  EXPECT_TRUE(observer.gesture_event_seen());
  host_->RemoveInputEventObserver(&observer);
}

// An InputEventObserver that synchronously destroys the
// RenderWidgetHostViewMac when a gesture event is dispatched. This simulates
// an embedder hook that closes the WebContents in response to a gesture.
class ViewDestroyingGestureObserver
    : public RenderWidgetHost::InputEventObserver {
 public:
  explicit ViewDestroyingGestureObserver(RenderWidgetHostViewMac* view)
      : view_(view) {}

  void Arm() { armed_ = true; }
  bool fired() const { return fired_; }

  void OnInputEvent(const RenderWidgetHost& host,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override {
    if (!armed_ || !view_ ||
        !blink::WebInputEvent::IsGestureEventType(event.GetType())) {
      return;
    }
    fired_ = true;
    RenderWidgetHostViewMac* v = view_;
    view_ = nullptr;
    // RenderWidgetHostViewMac::DestroyOrDefer() ends in `delete this`.
    v->DestroyOrDefer();
  }

 private:
  raw_ptr<RenderWidgetHostViewMac> view_ = nullptr;
  bool armed_ = false;
  bool fired_ = false;
};

// Regression test: ProcessAckedTouchEvent must not dereference |this| after
// gesture_provider_.OnTouchEventAck() performs synchronous gesture dispatch
// that may destroy the view. This is the macOS sibling of the WeakPtr guard
// already present in RenderWidgetHostViewAura::ProcessAckedTouchEvent.
//
// Without the guard, ASAN reports heap-use-after-free when control unwinds
// back through the freed RenderWidgetHostViewMac (and its by-value
// |gesture_provider_| member) and reaches the unguarded |host()| load.
TEST_F(RenderWidgetHostViewMacTest,
       ProcessAckedTouchEventSurvivesSynchronousDestroy) {
  ViewDestroyingGestureObserver observer(rwhv_mac_);
  host_->AddInputEventObserver(&observer);

  // Step 1: Inject a TouchStart so |gesture_provider_| has a pending packet.
  blink::SyntheticWebTouchEvent touch;
  touch.PressPoint(10, 10);
  rwhv_mac_->InjectTouchEvent(touch, ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !host_->input_handler()->dispatched_messages().empty();
  }));

  // Ack the TouchStart as not-consumed. This dispatches kGestureTapDown
  // synchronously via OnGestureEvent (observer not yet armed) and clears
  // |start_touch_consumed_| so a subsequent scroll-begin is permitted.
  {
    auto events = host_->GetAndResetDispatchedMessages();
    for (auto& msg : events) {
      if (auto* ev = msg->ToEvent()) {
        ev->CallCallback(blink::mojom::InputEventResultState::kNotConsumed);
      }
    }
  }
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !host_->input_handler()->dispatched_messages().empty();
  }));
  // Drain any gesture events queued to the renderer by the TouchStart ack.
  std::ignore = host_->GetAndResetDispatchedMessages();

  // Step 2: Inject the first TouchMove past the slop region so the gesture
  // provider synthesises a kGestureScrollBegin packet.
  touch.MovePoint(0, 80, 80);
  rwhv_mac_->InjectTouchEvent(touch, ui::LatencyInfo());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !host_->input_handler()->dispatched_messages().empty();
  }));

  // Arm the observer so the next synchronous gesture dispatch destroys the
  // view from inside ProcessAckedTouchEvent.
  observer.Arm();

  // Ack the first TouchMove as kConsumed. This enters
  // RenderWidgetHostViewMac::ProcessAckedTouchEvent with
  //   touch_start_or_first_touch_move == true && event_consumed == true,
  // and gesture_provider_.OnTouchEventAck() synchronously dispatches the
  // ScrollBegin gesture, reaching the observer above, which deletes the view.
  // On return, the unguarded |host()| dereference reads freed memory.
  {
    auto events = host_->GetAndResetDispatchedMessages();
    for (auto& msg : events) {
      if (auto* ev = msg->ToEvent()) {
        ev->CallCallback(blink::mojom::InputEventResultState::kConsumed);
      }
    }
  }

  EXPECT_TRUE(observer.fired());
  host_->RemoveInputEventObserver(&observer);
  // |rwhv_mac_| was deleted inside the observer; null it so TearDown does not
  // touch it.
  rwhv_mac_ = nullptr;
}

// Verify that |SetActive()| calls |RenderWidgetHostImpl::LostFocus()| and
// |RenderWidgetHostImp::GotFocus()|.
TEST_F(RenderWidgetHostViewMacTest, LostFocusAndGotFocusOnSetActive) {
  EXPECT_CALL(*host_, Focus());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus());
  [window_ makeFirstResponder:rwhv_mac_->GetInProcessNSView()];
  testing::Mock::VerifyAndClearExpectations(host_.get());

  EXPECT_CALL(*host_, Blur());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetLostFocus());
  rwhv_mac_->SetActive(false);
  testing::Mock::VerifyAndClearExpectations(host_.get());

  EXPECT_CALL(*host_, Focus());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus());
  rwhv_mac_->SetActive(true);
  testing::Mock::VerifyAndClearExpectations(host_.get());

  // Unsetting first responder should blur.
  EXPECT_CALL(*host_, Blur());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetLostFocus());
  [window_ makeFirstResponder:nil];
  testing::Mock::VerifyAndClearExpectations(host_.get());

  // |SetActive()| should not focus if view is not first responder.
  EXPECT_CALL(*host_, Focus()).Times(0);
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus()).Times(0);
  rwhv_mac_->SetActive(true);
  testing::Mock::VerifyAndClearExpectations(host_.get());
}

TEST_F(RenderWidgetHostViewMacTest, DestroyDuringGotFocusOnSetActive) {
  EXPECT_CALL(*host_, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus());
  [window_ makeFirstResponder:rwhv_mac_->GetInProcessNSView()];
  testing::Mock::VerifyAndClearExpectations(host_.get());

  EXPECT_CALL(*host_, Focus());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus()).WillOnce([&]() {
    rwhv_mac_.ExtractAsDangling()->DestroyOrDefer();
  });
  rwhv_mac_->SetActive(true);
}

TEST_F(RenderWidgetHostViewMacTest, DestroyDuringLostFocusOnSetActive) {
  EXPECT_CALL(*host_, Blur());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetLostFocus()).WillOnce([&]() {
    rwhv_mac_.ExtractAsDangling()->DestroyOrDefer();
  });
  rwhv_mac_->SetActive(false);
}

TEST_F(RenderWidgetHostViewMacTest,
       DestroyDuringGotFocusOnFirstResponderChanged) {
  EXPECT_CALL(*host_, Focus());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus()).WillOnce([&]() {
    rwhv_mac_.ExtractAsDangling()->DestroyOrDefer();
  });
  [window_ makeFirstResponder:rwhv_mac_->GetInProcessNSView()];
}

TEST_F(RenderWidgetHostViewMacTest, RequestShutdownDuringGotFocusOnSetActive) {
  auto* self_owned_host = new MockRenderWidgetHostImpl(
      &delegate_, site_instance_group_->GetSafeRef(),
      process_host_->GetNextRoutingID(), /*for_frame_widget=*/true,
      &contents()->GetPrimaryFrameTree(), /*self_owned=*/true);
  self_owned_host->set_owner_delegate(&mock_owner_delegate_);
  auto* view = new RenderWidgetHostViewMac(self_owned_host);
  [window_.contentView addSubview:view->GetInProcessNSView()];

  class DestructionObserver : public RenderWidgetHostObserver {
   public:
    DestructionObserver(RenderWidgetHost* host,
                        base::RunLoop* run_loop,
                        bool* destroyed)
        : host_(host), run_loop_(run_loop), destroyed_(destroyed) {
      host_->AddObserver(this);
    }
    ~DestructionObserver() override {
      if (host_) {
        host_->RemoveObserver(this);
      }
    }
    void RenderWidgetHostDestroyed(RenderWidgetHost* widget_host) override {
      host_->RemoveObserver(this);
      host_ = nullptr;
      *destroyed_ = true;
      run_loop_->Quit();
    }

   private:
    raw_ptr<RenderWidgetHost> host_;
    raw_ptr<base::RunLoop> run_loop_;
    raw_ptr<bool> destroyed_;
  };

  base::RunLoop run_loop;
  bool destroyed = false;
  DestructionObserver observer(self_owned_host, &run_loop, &destroyed);

  EXPECT_CALL(*self_owned_host, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus());
  [window_ makeFirstResponder:view->GetInProcessNSView()];
  testing::Mock::VerifyAndClearExpectations(self_owned_host);

  EXPECT_CALL(*self_owned_host, Focus());
  EXPECT_CALL(mock_owner_delegate_, RenderWidgetGotFocus()).WillOnce([&]() {
    view->RequestShutdown();
  });
  view->SetActive(true);
  run_loop.Run();
  EXPECT_TRUE(destroyed);
}

// Verify that resigning key window clears an active tooltip (whether or not the
// view is first responder), that non-empty tooltips remain suppressed while
// non-key, and that the bridge cache is reset so a subsequent update with the
// same text works once the window becomes key again.
TEST_F(RenderWidgetHostViewMacTest, TooltipClearedWhenWindowResignsKey) {
  EXPECT_CALL(*host_, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(*host_, Blur()).Times(::testing::AnyNumber());

  // Case 1: View is first responder when the window resigns key.
  [window_ makeFirstResponder:rwhv_cocoa_];
  rwhv_mac_->UpdateTooltip(u"Tooltip text");
  EXPECT_NSEQ(@"Tooltip text", CurrentToolTip());

  // AppKit flips -isKeyWindow to NO before notifying windowDidResignKey:.
  window_.pretendIsKeyWindow = NO;
  rwhv_mac_->OnWindowIsKeyChanged(false);
  EXPECT_NSEQ(nil, CurrentToolTip());

  // Non-empty tooltip updates must still be suppressed while non-key.
  rwhv_mac_->UpdateTooltip(u"Background tooltip");
  EXPECT_NSEQ(nil, CurrentToolTip());

  // Becoming key again must allow a subsequent update with the same text to
  // apply, verifying the bridge's cached tooltip text was cleared as well.
  window_.pretendIsKeyWindow = YES;
  rwhv_mac_->OnWindowIsKeyChanged(true);
  rwhv_mac_->UpdateTooltip(u"Tooltip text");
  EXPECT_NSEQ(@"Tooltip text", CurrentToolTip());

  // Case 2: View is not first responder (e.g. focus is outside web contents)
  // when the window resigns key.
  [window_ makeFirstResponder:nil];
  rwhv_mac_->UpdateTooltip(u"Hover tooltip");
  EXPECT_NSEQ(@"Hover tooltip", CurrentToolTip());

  window_.pretendIsKeyWindow = NO;
  rwhv_mac_->OnWindowIsKeyChanged(false);
  EXPECT_NSEQ(nil, CurrentToolTip());
}

// Verify that mouse-leave paths arriving after the window is no longer key
// (both an ignored mouse move synthesized into kMouseLeave and a direct
// NSEventTypeMouseExited) still clear an active tooltip.
TEST_F(RenderWidgetHostViewMacTest,
       TooltipClearedOnMouseLeaveAfterWindowResignsKey) {
  // Path 1: MouseMoved on a non-key window is ignored by
  // -shouldIgnoreMouseEvent: and forwarded as kMouseLeave.
  rwhv_mac_->UpdateTooltip(u"Tooltip text");
  EXPECT_NSEQ(@"Tooltip text", CurrentToolTip());

  window_.pretendIsKeyWindow = NO;
  [rwhv_cocoa_
      mouseEvent:cocoa_test_event_utils::MouseEventAtPointInWindow(
                     NSMakePoint(10, 10), NSEventTypeMouseMoved, window_, 0)];
  EXPECT_NSEQ(nil, CurrentToolTip());

  // Path 2: Direct NSEventTypeMouseExited on a non-key window.
  window_.pretendIsKeyWindow = YES;
  [rwhv_cocoa_
      mouseEvent:cocoa_test_event_utils::MouseEventAtPointInWindow(
                     NSMakePoint(10, 10), NSEventTypeMouseMoved, window_, 0)];
  rwhv_mac_->UpdateTooltip(u"Hover tooltip");
  EXPECT_NSEQ(@"Hover tooltip", CurrentToolTip());

  window_.pretendIsKeyWindow = NO;
  [rwhv_cocoa_ mouseEvent:cocoa_test_event_utils::ExitEvent(NSMakePoint(10, 10),
                                                            window_)];
  EXPECT_NSEQ(nil, CurrentToolTip());
}

// Verify that empty tooltip clear requests succeed even when the window is not
// key (kWhenInKeyWindow) or the application is inactive (kWhenInActiveApp),
// while non-empty updates remain suppressed.
TEST_F(RenderWidgetHostViewMacTest,
       TooltipClearedWhenNonKeyOrInactiveAppReceivesEmptyUpdate) {
  // Default kWhenInKeyWindow policy.
  rwhv_mac_->UpdateTooltip(u"Tooltip text");
  EXPECT_NSEQ(@"Tooltip text", CurrentToolTip());

  window_.pretendIsKeyWindow = NO;
  rwhv_mac_->UpdateTooltip(std::u16string());
  EXPECT_NSEQ(nil, CurrentToolTip());

  // kWhenInActiveApp policy with an inactive app.
  ASSERT_FALSE(NSApp.active);
  MockRenderWidgetHostViewMacDelegate* view_delegate =
      [[MockRenderWidgetHostViewMacDelegate alloc] init];
  rwhv_mac_->SetDelegate(view_delegate);

  window_.pretendIsKeyWindow = YES;
  rwhv_mac_->UpdateTooltip(u"Active tooltip");
  EXPECT_NSEQ(@"Active tooltip", CurrentToolTip());

  view_delegate.acceptsTooltipEvents = AcceptTooltipEvents::kWhenInActiveApp;
  rwhv_mac_->UpdateTooltip(u"Inactive app tooltip");
  EXPECT_NSEQ(@"Active tooltip", CurrentToolTip());

  rwhv_mac_->UpdateTooltip(std::u16string());
  EXPECT_NSEQ(nil, CurrentToolTip());

  rwhv_mac_->UpdateTooltip(u"Still inactive");
  EXPECT_NSEQ(nil, CurrentToolTip());
}

TEST_F(RenderWidgetHostViewMacTest, LastWheelEventLatencyInfoExists) {
  // Send an initial wheel event for scrolling by 3 lines.
  // Verifies that ui::INPUT_EVENT_LATENCY_UI_COMPONENT is added
  // properly in scrollWheel function.
  NSEvent* wheelEvent1 = MockScrollWheelEventWithPhase(@selector(phaseBegan),3);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:wheelEvent1];
  ASSERT_TRUE(host_->LastWheelEventLatencyInfo().FindLatency(
      ui::INPUT_EVENT_LATENCY_UI_COMPONENT, nullptr));

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // Send a wheel event with phaseEnded.
  // Verifies that ui::INPUT_EVENT_LATENCY_UI_COMPONENT is added
  // properly in shortCircuitScrollWheelEvent function which is called
  // in scrollWheel.
  NSEvent* wheelEvent2 = MockScrollWheelEventWithPhase(@selector(phaseEnded),0);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:wheelEvent2];
  ASSERT_TRUE(host_->LastWheelEventLatencyInfo().FindLatency(
      ui::INPUT_EVENT_LATENCY_UI_COMPONENT, nullptr));

  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
}

TEST_F(RenderWidgetHostViewMacTest, ScrollWheelEndEventDelivery) {
  // Send an initial wheel event with NSEventPhaseBegan to the view.
  NSEvent* event1 = MockScrollWheelEventWithPhase(@selector(phaseBegan), 0);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:event1];

  // Flush and clear other messages (e.g. begin frames) the RWHVMac also sends.
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  // Send an ACK for the first wheel event, so that the queue will be flushed.
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Post the NSEventPhaseEnded wheel event to NSApp and check whether the
  // render view receives it.
  NSEvent* event2 = MockScrollWheelEventWithPhase(@selector(phaseEnded), 0);
  [NSApp postEvent:event2 atStart:NO];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  // The wheel event with phaseEnded won't be sent to the render view
  // immediately, instead the mouse_wheel_phase_handler will wait for 100ms
  // to see if a wheel event with momentumPhase began arrives or not.
  ASSERT_EQ(0U, events.size());
}

TEST_F(RenderWidgetHostViewMacTest, PointerEventWithEraserType) {
  // Send a NSEvent of NSEventTypeTabletProximity type which has a device type
  // of eraser.
  NSEvent* event = MockTabletEventWithParams(kCGEventTabletProximity, true,
                                             NSPointingDeviceTypeEraser);
  [rwhv_mac_->GetInProcessNSView() tabletEvent:event];
  // Flush and clear other messages (e.g. begin frames) the RWHVMac also sends.
  base::RunLoop().RunUntilIdle();

  event =
      MockMouseEventWithParams(kCGEventMouseMoved, {6, 9}, kCGMouseButtonLeft,
                               kCGEventMouseSubtypeTabletPoint);
  [rwhv_mac_->GetInProcessNSView() mouseEvent:event];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(blink::WebPointerProperties::PointerType::kEraser,
            GetPointerType(events));
}

TEST_F(RenderWidgetHostViewMacTest, PointerEventWithPenType) {
  // Send a NSEvent of NSEventTypeTabletProximity type which has a device type
  // of pen.
  NSEvent* event = MockTabletEventWithParams(kCGEventTabletProximity, true,
                                             NSPointingDeviceTypePen);
  [rwhv_mac_->GetInProcessNSView() tabletEvent:event];
  // Flush and clear other messages (e.g. begin frames) the RWHVMac also sends.
  base::RunLoop().RunUntilIdle();

  event =
      MockMouseEventWithParams(kCGEventMouseMoved, {6, 9}, kCGMouseButtonLeft,
                               kCGEventMouseSubtypeTabletPoint);
  [rwhv_mac_->GetInProcessNSView() mouseEvent:event];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(blink::WebPointerProperties::PointerType::kPen,
            GetPointerType(events));
}

TEST_F(RenderWidgetHostViewMacTest, PointerEventWithPenTypeNoTabletEvent) {
  // Send a NSEvent of a mouse type with a subtype of
  // NSEventSubtypeTabletProximity, which indicates the input device is a pen.
  NSEvent* event =
      MockMouseEventWithParams(kCGEventMouseMoved, {6, 9}, kCGMouseButtonLeft,
                               kCGEventMouseSubtypeTabletProximity, true);
  [rwhv_mac_->GetInProcessNSView() mouseEvent:event];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(blink::WebPointerProperties::PointerType::kPen,
            GetPointerType(events));
  events.clear();

  event = cocoa_test_event_utils::EnterEvent({1, 1}, window_);
  [rwhv_mac_->GetInProcessNSView() mouseEntered:event];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(blink::WebPointerProperties::PointerType::kPen,
            static_cast<const blink::WebMouseEvent&>(
                events[0]->ToEvent()->Event()->Event())
                .pointer_type);
}

TEST_F(RenderWidgetHostViewMacTest, PointerEventWithMouseType) {
  // Send a NSEvent of a mouse type.
  NSEvent* event =
      MockMouseEventWithParams(kCGEventMouseMoved, {6, 9}, kCGMouseButtonLeft,
                               kCGEventMouseSubtypeDefault);
  [rwhv_mac_->GetInProcessNSView() mouseEvent:event];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(blink::WebPointerProperties::PointerType::kMouse,
            GetPointerType(events));
}

TEST_F(RenderWidgetHostViewMacTest, SendMouseMoveOnShowingContextMenu) {
  rwhv_mac_->SetShowingContextMenu(true);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));

  events.clear();

  rwhv_mac_->SetShowingContextMenu(false);
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseMove", GetMessageNames(events));
}

TEST_F(RenderWidgetHostViewMacTest,
       IgnoreEmptyUnhandledWheelEventWithWheelGestures) {
  // Add a delegate to the view.
  MockRenderWidgetHostViewMacDelegate* view_delegate =
      [[MockRenderWidgetHostViewMacDelegate alloc] init];
  rwhv_mac_->SetDelegate(view_delegate);

  // Send an initial wheel event for scrolling by 3 lines.
  NSEvent* event1 = MockScrollWheelEventWithPhase(@selector(phaseBegan), 3);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:event1];
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();

  ASSERT_EQ("MouseWheel", GetMessageNames(events));

  // Indicate that the wheel event was unhandled.
  events.clear();

  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();

  // GestureEventQueue allows multiple in-flight events.
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  events.clear();

  // Check that the view delegate got an unhandled wheel event.
  ASSERT_EQ(YES, view_delegate.unhandledWheelEventReceived);
  view_delegate.unhandledWheelEventReceived = NO;

  // Send another wheel event, this time for scrolling by 0 lines (empty event).
  NSEvent* event2 = MockScrollWheelEventWithPhase(@selector(phaseChanged), 0);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:event2];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));

  events.clear();

  // Check that the view delegate ignored the empty unhandled wheel event.
  ASSERT_EQ(NO, view_delegate.unhandledWheelEventReceived);

  // Delete the view while |view_delegate| is still in scope.
  rwhv_cocoa_ = nil;
}

// Tests setting background transparency. See also (disabled on Mac)
// RenderWidgetHostTest.Background. This test has some additional checks for
// Mac.
TEST_F(RenderWidgetHostViewMacTest, Background) {
  // If no color has been specified then background_color is not set yet.
  ASSERT_FALSE(rwhv_mac_->GetBackgroundColor());

  {
    // Set the color to red. The background is initially assumed to be opaque,
    // so no opacity message change should be sent.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(_)).Times(0);
    rwhv_mac_->SetBackgroundColor(SK_ColorRED);
    EXPECT_EQ(unsigned{SK_ColorRED}, *rwhv_mac_->GetBackgroundColor());
  }
  {
    // Set the color to blue. This should not send an opacity message.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(_)).Times(0);
    rwhv_mac_->SetBackgroundColor(SK_ColorBLUE);
    EXPECT_EQ(unsigned{SK_ColorBLUE}, *rwhv_mac_->GetBackgroundColor());
  }
  {
    // Set the color back to transparent. The background color should now be
    // reported as the default (white), and a transparency change message should
    // be sent.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(false));
    rwhv_mac_->SetBackgroundColor(SK_ColorTRANSPARENT);
    EXPECT_EQ(unsigned{SK_ColorWHITE}, *rwhv_mac_->GetBackgroundColor());
  }
  {
    // Set the color to blue. This should send an opacity message.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(true));
    rwhv_mac_->SetBackgroundColor(SK_ColorBLUE);
    EXPECT_EQ(unsigned{SK_ColorBLUE}, *rwhv_mac_->GetBackgroundColor());
  }
}

// Scrolling with a mouse wheel device on Mac won't give phase information.
// MouseWheelPhaseHandler adds timer based phase information to wheel events
// generated from this type of devices.
TEST_F(RenderWidgetHostViewMacTest, TimerBasedPhaseInfo) {
  rwhv_mac_->set_mouse_wheel_wheel_phase_handler_timeout(
      base::Milliseconds(100));

  // Send a wheel event without phase information for scrolling by 3 lines.
  NSEvent* wheelEvent = MockScrollWheelEventWithoutPhase(3);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:wheelEvent];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));

  events.clear();
  events = host_->GetAndResetDispatchedMessages();
  // Both GSB and GSU will be sent since GestureEventQueue allows multiple
  // in-flight events.
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  ASSERT_TRUE(static_cast<const blink::WebGestureEvent&>(
                  events[0]->ToEvent()->Event()->Event())
                  .data.scroll_begin.synthetic);
  events.clear();

  // Wait for the mouse_wheel_end_dispatch_timer_ to expire, the pending wheel
  // event gets dispatched.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitWhenIdleClosure(), base::Milliseconds(100));
  run_loop.Run();

  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollEnd", GetMessageNames(events));
  ASSERT_TRUE(static_cast<const blink::WebGestureEvent&>(
                  events[1]->ToEvent()->Event()->Event())
                  .data.scroll_end.synthetic);
}

TEST_F(RenderWidgetHostViewMacTest,
       GestureScrollUpdateAckUpdatesLatchingState) {
  // Initially it should be kNotArrived.
  EXPECT_EQ(FirstScrollUpdateAckState::kNotArrived,
            rwhv_mac_->mouse_wheel_phase_handler_
                .first_scroll_update_ack_state_for_testing());

  // Send a GSU event that was not consumed.
  blink::WebGestureEvent gesture_event(
      blink::WebInputEvent::Type::kGestureScrollUpdate,
      blink::WebInputEvent::kNoModifiers, ui::EventTimeForNow(),
      blink::WebGestureDevice::kTouchpad);

  rwhv_mac_->GestureEventAck(
      gesture_event, blink::mojom::InputEventResultSource::kCompositorThread,
      blink::mojom::InputEventResultState::kNotConsumed);

  // The state should now be updated to kNotConsumed.
  EXPECT_EQ(FirstScrollUpdateAckState::kNotConsumed,
            rwhv_mac_->mouse_wheel_phase_handler_
                .first_scroll_update_ack_state_for_testing());
}

// With wheel scroll latching wheel end events are not sent immediately, instead
// we start a timer to see if momentum phase of the scroll starts or not.
TEST_F(RenderWidgetHostViewMacTest,
       WheelWithPhaseEndedIsNotForwardedImmediately) {
  // Initialize the view associated with a MockRenderWidgetHostImpl, rather than
  // the MockRenderProcessHost that is set up by the test harness which mocks
  // out |OnMessageReceived()|.
  TestBrowserContext browser_context;
  MockRenderProcessHost process_host(&browser_context);
  process_host.Init();
  scoped_refptr<SiteInstanceGroup> site_instance_group = base::WrapRefCounted(
      SiteInstanceGroup::CreateForTesting(&browser_context, &process_host));
  MockRenderWidgetHostDelegate delegate;
  int32_t routing_id = process_host.GetNextRoutingID();
  auto host = std::make_unique<MockRenderWidgetHostImpl>(
      &delegate, site_instance_group->GetSafeRef(), routing_id,
      /*for_frame_widget=*/false);
  RenderWidgetHostViewMac* view = new RenderWidgetHostViewMac(host.get());
  base::RunLoop().RunUntilIdle();

  // See the comment on `RenderWidgetHostViewMacTest::SetUp()` above.
  host->InitializePaintHolding(false);

  // Send an initial wheel event for scrolling by 3 lines.
  NSEvent* wheelEvent1 =
      MockScrollWheelEventWithPhase(@selector(phaseBegan), 3);
  [view->GetInProcessNSView() scrollWheel:wheelEvent1];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));

  events.clear();
  events = host->GetAndResetDispatchedMessages();
  // Both GSB and GSU will be sent since GestureEventQueue allows multiple
  // in-flight events.
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));

  // Send a wheel event with phaseEnded. The event will be dropped and the
  // mouse_wheel_end_dispatch_timer_ will start.
  NSEvent* wheelEvent2 =
      MockScrollWheelEventWithPhase(@selector(phaseEnded), 0);
  [view->GetInProcessNSView() scrollWheel:wheelEvent2];
  base::RunLoop().RunUntilIdle();
  events = host->GetAndResetDispatchedMessages();
  ASSERT_EQ(0U, events.size());
  DCHECK(view->HasPendingWheelEndEventForTesting());

  // Get the max time here before |view| is destroyed in the
  // ShutdownAndDestroyWidget call below.
  const base::TimeDelta max_time_between_phase_ended_and_momentum_phase_began =
      view->max_time_between_phase_ended_and_momentum_phase_began_for_test();

  host->ShutdownAndDestroyWidget(false);
  host.reset();

  // Wait for the mouse_wheel_end_dispatch_timer_ to expire after host is
  // destroyed. The pending wheel end event won't get dispatched since the
  // render_widget_host_ is null. This waiting confirms that no crash happens
  // because of an attempt to send the pending wheel end event.
  // https://crbug.com/770057
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(),
      max_time_between_phase_ended_and_momentum_phase_began);
  run_loop.Run();
  process_host.Cleanup();
}

TEST_F(RenderWidgetHostViewMacTest,
       WheelWithMomentumPhaseBeganStopsTheWheelEndDispatchTimer) {
  // Initialize the view associated with a MockRenderWidgetHostImpl, rather than
  // the MockRenderProcessHost that is set up by the test harness which mocks
  // out |OnMessageReceived()|.
  TestBrowserContext browser_context;
  MockRenderProcessHost process_host(&browser_context);
  process_host.Init();
  scoped_refptr<SiteInstanceGroup> site_instance_group = base::WrapRefCounted(
      SiteInstanceGroup::CreateForTesting(&browser_context, &process_host));
  MockRenderWidgetHostDelegate delegate;
  int32_t routing_id = process_host.GetNextRoutingID();
  auto host = std::make_unique<MockRenderWidgetHostImpl>(
      &delegate, site_instance_group->GetSafeRef(), routing_id,
      /*for_frame_widget=*/false);
  RenderWidgetHostViewMac* view = new RenderWidgetHostViewMac(host.get());
  base::RunLoop().RunUntilIdle();

  // See the comment on `RenderWidgetHostViewMacTest::SetUp()` above.
  host->InitializePaintHolding(false);

  // Send an initial wheel event for scrolling by 3 lines.
  NSEvent* wheelEvent1 =
      MockScrollWheelEventWithPhase(@selector(phaseBegan), 3);
  [view->GetInProcessNSView() scrollWheel:wheelEvent1];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));

  // Indicate that the wheel event was unhandled.
  events.clear();
  events = host->GetAndResetDispatchedMessages();
  // Both GSB and GSU will be sent since GestureEventQueue allows multiple
  // in-flight events.
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));

  // Send a wheel event with phaseEnded. The event will be dropped and the
  // mouse_wheel_end_dispatch_timer_ will start.
  NSEvent* wheelEvent2 =
      MockScrollWheelEventWithPhase(@selector(phaseEnded), 0);
  [view->GetInProcessNSView() scrollWheel:wheelEvent2];
  base::RunLoop().RunUntilIdle();
  events = host->GetAndResetDispatchedMessages();
  ASSERT_EQ(0U, events.size());
  DCHECK(view->HasPendingWheelEndEventForTesting());

  // Send a wheel event with momentum phase started, this should stop the wheel
  // end dispatch timer.
  NSEvent* wheelEvent3 =
      MockScrollWheelEventWithMomentumPhase(@selector(phaseBegan), 3);
  ASSERT_TRUE(wheelEvent3);
  [view->GetInProcessNSView() scrollWheel:wheelEvent3];
  base::RunLoop().RunUntilIdle();
  events = host->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));
  DCHECK(!view->HasPendingWheelEndEventForTesting());

  host->ShutdownAndDestroyWidget(false);
  host.reset();
  process_host.Cleanup();
}

TEST_F(RenderWidgetHostViewMacTest,
       WheelWithPhaseBeganDispatchesThePendingWheelEnd) {
  // Initialize the view associated with a MockRenderWidgetHostImpl, rather than
  // the MockRenderProcessHost that is set up by the test harness which mocks
  // out |OnMessageReceived()|.
  TestBrowserContext browser_context;
  MockRenderProcessHost process_host(&browser_context);
  process_host.Init();
  MockRenderWidgetHostDelegate delegate;
  scoped_refptr<SiteInstanceGroup> site_instance_group = base::WrapRefCounted(
      SiteInstanceGroup::CreateForTesting(&browser_context, &process_host));
  int32_t routing_id = process_host.GetNextRoutingID();
  auto host = std::make_unique<MockRenderWidgetHostImpl>(
      &delegate, site_instance_group->GetSafeRef(), routing_id,
      /*for_frame_widget=*/false);
  RenderWidgetHostViewMac* view = new RenderWidgetHostViewMac(host.get());
  base::RunLoop().RunUntilIdle();

  // See the comment on `RenderWidgetHostViewMacTest::SetUp()` above.
  host->InitializePaintHolding(false);

  // Send an initial wheel event for scrolling by 3 lines.
  NSEvent* wheelEvent1 =
      MockScrollWheelEventWithPhase(@selector(phaseBegan), 3);
  [view->GetInProcessNSView() scrollWheel:wheelEvent1];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));

  // Indicate that the wheel event was unhandled.
  events.clear();
  // Both GSB and GSU will be sent since GestureEventQueue allows multiple
  // in-flight events.
  events = host->GetAndResetDispatchedMessages();
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));

  // Send a wheel event with phaseEnded. The event will be dropped and the
  // mouse_wheel_end_dispatch_timer_ will start.
  NSEvent* wheelEvent2 =
      MockScrollWheelEventWithPhase(@selector(phaseEnded), 0);
  [view->GetInProcessNSView() scrollWheel:wheelEvent2];
  base::RunLoop().RunUntilIdle();
  events = host->GetAndResetDispatchedMessages();
  ASSERT_EQ(0U, events.size());
  DCHECK(view->HasPendingWheelEndEventForTesting());

  // Send a wheel event with phase started, this should stop the wheel end
  // dispatch timer and dispatch the pending wheel end event for the previous
  // scroll sequence.
  NSEvent* wheelEvent3 =
      MockScrollWheelEventWithPhase(@selector(phaseBegan), 3);
  ASSERT_TRUE(wheelEvent3);
  [view->GetInProcessNSView() scrollWheel:wheelEvent3];
  base::RunLoop().RunUntilIdle();
  events = host->GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  DCHECK(!view->HasPendingWheelEndEventForTesting());

  host->ShutdownAndDestroyWidget(false);
  host.reset();
  process_host.Cleanup();
}

class RenderWidgetHostViewMacPinchTest : public RenderWidgetHostViewMacTest {
 public:
  RenderWidgetHostViewMacPinchTest() = default;

  RenderWidgetHostViewMacPinchTest(const RenderWidgetHostViewMacPinchTest&) =
      delete;
  RenderWidgetHostViewMacPinchTest& operator=(
      const RenderWidgetHostViewMacPinchTest&) = delete;

  void SendBeginPinchEvent() {
    NSEvent* pinchBeginEvent = MockPinchEvent(NSEventPhaseBegan, 0);
    [rwhv_cocoa_ magnifyWithEvent:pinchBeginEvent];
  }

  void SendEndPinchEvent() {
    NSEvent* pinchEndEvent = MockPinchEvent(NSEventPhaseEnded, 0);
    [rwhv_cocoa_ magnifyWithEvent:pinchEndEvent];
  }
};

TEST_F(RenderWidgetHostViewMacPinchTest, PinchThresholding) {
  NSEvent* pinchUpdateEvents[3] = {
      MockPinchEvent(NSEventPhaseChanged, 0.25),
      MockPinchEvent(NSEventPhaseChanged, 0.25),
      MockPinchEvent(NSEventPhaseChanged, 0.25),
  };

  SendBeginPinchEvent();
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();

  EXPECT_EQ(0U, events.size());

  // No zoom is sent for the first update event.
  [rwhv_cocoa_ magnifyWithEvent:pinchUpdateEvents[0]];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // After acking the synthetic mouse wheel, no GesturePinch events are
  // produced.
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNoConsumerExists);
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  // The second update event crosses the threshold of 0.4, and so zoom is no
  // longer disabled.
  [rwhv_cocoa_ magnifyWithEvent:pinchUpdateEvents[1]];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();

  EXPECT_EQ("MouseWheel GesturePinchBegin GesturePinchUpdate",
            GetMessageNames(events));

  // The third update still has zoom enabled.
  [rwhv_cocoa_ magnifyWithEvent:pinchUpdateEvents[2]];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GesturePinchUpdate", GetMessageNames(events));

  SendEndPinchEvent();
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GesturePinchEnd", GetMessageNames(events));
}

// Tests that the NSEventTypeSmartMagnify event is first offered as a mouse
// wheel event and is then sent as a GestureDoubleTap to invoke the double-tap
// to zoom logic.
TEST_F(RenderWidgetHostViewMacTest, DoubleTapZoom) {
  NSEvent* smartMagnifyEvent = MockSmartMagnifyEvent();
  [rwhv_cocoa_ smartMagnifyWithEvent:smartMagnifyEvent];
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNoConsumerExists);

  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureDoubleTap", GetMessageNames(events));
}

// Tests that the NSEventTypeSmartMagnify event may be consumed by a wheel
// listener to prevent the scale change.
TEST_F(RenderWidgetHostViewMacTest, DoubleTapZoomConsumed) {
  NSEvent* smartMagnifyEvent = MockSmartMagnifyEvent();
  [rwhv_cocoa_ smartMagnifyWithEvent:smartMagnifyEvent];
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
}

TEST_F(RenderWidgetHostViewMacTest, EventLatencyOSMouseWheelHistogram) {
  base::HistogramTester histogram_tester;

  // Send an initial wheel event for scrolling by 3 lines.
  // Verify that Event.Latency.OS2.MOUSE_WHEEL histogram is computed properly.
  NSEvent* wheelEvent = MockScrollWheelEventWithPhase(@selector(phaseBegan),3);
  [rwhv_mac_->GetInProcessNSView() scrollWheel:wheelEvent];

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  histogram_tester.ExpectTotalCount("Event.Latency.OS2.MOUSE_WHEEL", 1);
}

// This test verifies that |selected_text_| is updated accordingly with
// different variations of RWHVMac::SelectChanged updates.
TEST_F(RenderWidgetHostViewMacTest, SelectedText) {
  std::u16string sample_text;
  std::ignore = base::UTF8ToUTF16("hello world!", &sample_text);
  gfx::Range range(6, 11);

  // Send a valid selection for the word 'World'.
  rwhv_mac_->SelectionChanged(sample_text, 0U, range, /*set_by_script=*/false);
  EXPECT_EQ("world", selected_text());

  // Make the range cover some of the text and extend more.
  range.set_end(100);
  rwhv_mac_->SelectionChanged(sample_text, 0U, range, /*set_by_script=*/false);
  EXPECT_EQ("world!", selected_text());

  // Finally, send an empty range. This should clear the selected text.
  range.set_start(100);
  rwhv_mac_->SelectionChanged(sample_text, 0U, range, /*set_by_script=*/false);
  EXPECT_EQ("", selected_text());
}

// This class is used for IME-related unit tests which verify correctness of IME
// for pages with multiple RWHVs.
class InputMethodMacTest : public RenderWidgetHostViewMacTest {
 public:
  InputMethodMacTest() = default;

  InputMethodMacTest(const InputMethodMacTest&) = delete;
  InputMethodMacTest& operator=(const InputMethodMacTest&) = delete;

  ~InputMethodMacTest() override = default;

  void SetUp() override {
    RenderWidgetHostViewMacTest::SetUp();

    // Initializing a child frame's view.
    child_browser_context_ = std::make_unique<TestBrowserContext>();
    child_process_host_ =
        std::make_unique<MockRenderProcessHost>(child_browser_context_.get());
    child_process_host_->Init();
    child_site_instance_group_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            site_instance_group_.get(), child_process_host_.get()));
    child_widget_ = std::make_unique<MockRenderWidgetHostImpl>(
        &delegate_, child_site_instance_group_->GetSafeRef(),
        child_process_host_->GetNextRoutingID(), /*for_frame_widget=*/false);
    child_view_ = new TestRenderWidgetHostView(child_widget_.get());
    base::RunLoop().RunUntilIdle();
  }

  void TearDown() override {
    child_widget_->ShutdownAndDestroyWidget(false);
    child_widget_.reset();
    child_process_host_->Cleanup();
    child_site_instance_group_.reset();
    child_process_host_.reset();
    child_browser_context_.reset();
    RenderWidgetHostViewMacTest::TearDown();
  }

  void SetTextInputType(RenderWidgetHostViewBase* view,
                        ui::TextInputType type,
                        ui::TextInputFlags flags = ui::TEXT_INPUT_FLAG_NONE) {
    if (view && view->host()) {
      delegate_.set_focused_widget(view->host());
    }
    ui::mojom::TextInputState state;
    state.type = type;
    state.flags = flags;
    view->TextInputStateChanged(state);
  }

  TextInputManager* text_input_manager() {
    return delegate_.GetTextInputManager();
  }
  RenderWidgetHostViewMac* tab_view() { return rwhv_mac_; }
  RenderWidgetHostImpl* tab_widget() { return host_.get(); }
  RenderWidgetHostViewCocoa* tab_GetInProcessNSView() { return rwhv_cocoa_; }

  NSCandidateListTouchBarItem* candidate_list_item() {
    return [tab_GetInProcessNSView().touchBar
        itemForIdentifier:NSTouchBarItemIdentifierCandidateList];
  }

 protected:
  std::unique_ptr<MockRenderProcessHost> child_process_host_;
  scoped_refptr<SiteInstanceGroup> child_site_instance_group_;
  std::unique_ptr<MockRenderWidgetHostImpl> child_widget_;
  raw_ptr<TestRenderWidgetHostView, DanglingUntriaged> child_view_;

 private:
  std::unique_ptr<TestBrowserContext> child_browser_context_;
};

// This test will verify that calling unmarkText on the cocoa view will lead to
// a finish composing text IPC for the corresponding active widget.
TEST_F(InputMethodMacTest, UnmarkText) {
  // Make the child view active and then call unmarkText on the view (Note that
  // |RenderWidgetHostViewCocoa::handlingKeyDown_| is false so calling
  // unmarkText would lead to an IPC. This assumption is made in other similar
  // tests as well). We should observe an IPC being sent to the |child_widget_|.
  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(child_widget_.get(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() unmarkText];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      child_widget_->GetAndResetDispatchedMessages();
  EXPECT_EQ("FinishComposingText", GetMessageNames(events));

  // Repeat the same steps for the tab's view .
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() unmarkText];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("FinishComposingText", GetMessageNames(events));
}

// This test makes sure that calling setMarkedText on the cocoa view will lead
// to a set composition IPC for the corresponding active widget.
TEST_F(InputMethodMacTest, SetMarkedText) {
  // Some values for the call to setMarkedText.
  NSString* text = @"sample text";
  NSRange selectedRange = NSMakeRange(0, 4);
  NSRange replacementRange = NSMakeRange(0, 1);

  // Make the child view active and then call setMarkedText with some values. We
  // should observe an IPC being sent to the |child_widget_|.
  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(child_widget_.get(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      child_widget_->GetAndResetDispatchedMessages();
  EXPECT_EQ("SetComposition", GetMessageNames(events));

  // Repeat the same steps for the tab's view.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("SetComposition", GetMessageNames(events));
}

TEST_F(InputMethodMacTest, SetMarkedTextWithInvalidRangeDuringKeyDown) {
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);

  RenderWidgetHostViewCocoa* view = tab_GetInProcessNSView();
  Class original_class = object_setClass(
      view, [InvalidReplacementRangeRenderWidgetHostViewCocoa class]);
  [view keyEvent:cocoa_test_event_utils::KeyEventWithKeyCode(
                     0, 'x', NSEventTypeKeyDown, 0)];
  object_setClass(view, original_class);

  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("RawKeyDown SetComposition", GetMessageNames(events));
}

// This test makes sure that selectedRange and markedRange are updated correctly
// in various scenarios.
TEST_F(InputMethodMacTest, MarkedRangeSelectedRange) {
  // If the replacement range is valid, the range should be replaced with the
  // new text.
  {
    NSString* text = @"sample text";
    NSRange selectedRange = NSMakeRange(2, 4);
    NSRange replacementRange = NSMakeRange(1, 1);

    SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
    EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
    [tab_GetInProcessNSView() setMarkedText:text
                              selectedRange:selectedRange
                           replacementRange:replacementRange];

    NSRange actualSelectedRange = [tab_GetInProcessNSView() selectedRange];
    NSRange actualMarkedRange = [tab_GetInProcessNSView() markedRange];

    EXPECT_EQ((signed)actualMarkedRange.location, 1);
    EXPECT_EQ((signed)actualMarkedRange.length, 11);
    EXPECT_EQ((signed)actualSelectedRange.location, 3);
    EXPECT_EQ((signed)actualSelectedRange.length, 4);
  }

  // If the text is empty, the marked range should be reset and the selection
  // should be collapsed to the begining of the old marked range.
  {
    NSString* text = @"";
    NSRange selectedRange = NSMakeRange(0, 0);
    NSRange replacementRange = NSMakeRange(NSNotFound, 0);

    EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
    [tab_GetInProcessNSView() setMarkedText:text
                              selectedRange:selectedRange
                           replacementRange:replacementRange];

    NSRange actualSelectedRange = [tab_GetInProcessNSView() selectedRange];
    NSRange actualMarkedRange = [tab_GetInProcessNSView() markedRange];

    EXPECT_EQ((signed)actualMarkedRange.location, (signed)NSNotFound);
    EXPECT_EQ((signed)actualMarkedRange.length, 0);
    EXPECT_EQ((signed)actualSelectedRange.location, 1);
    EXPECT_EQ((signed)actualSelectedRange.length, 0);
  }

  // If no marked range and no replacement range, the current selection should
  // be replaced.
  {
    NSString* text = @"sample2";
    NSRange selectedRange = NSMakeRange(3, 2);
    NSRange replacementRange = NSMakeRange(NSNotFound, 0);

    SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
    EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
    [tab_GetInProcessNSView() setMarkedText:text
                              selectedRange:selectedRange
                           replacementRange:replacementRange];

    NSRange actualSelectedRange = [tab_GetInProcessNSView() selectedRange];
    NSRange actualMarkedRange = [tab_GetInProcessNSView() markedRange];

    EXPECT_EQ((signed)actualMarkedRange.location, 1);
    EXPECT_EQ((signed)actualMarkedRange.length, 7);
    EXPECT_EQ((signed)actualSelectedRange.location, 4);
    EXPECT_EQ((signed)actualSelectedRange.length, 2);
  }

  // If the marked range is valid and there is no replacement range, the current
  // marked range should be replaced.
  {
    NSString* text = @"new";
    NSRange selectedRange = NSMakeRange(2, 1);
    NSRange replacementRange = NSMakeRange(NSNotFound, 0);

    SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
    EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
    [tab_GetInProcessNSView() setMarkedText:text
                              selectedRange:selectedRange
                           replacementRange:replacementRange];

    NSRange actualSelectedRange = [tab_GetInProcessNSView() selectedRange];
    NSRange actualMarkedRange = [tab_GetInProcessNSView() markedRange];

    EXPECT_EQ((signed)actualMarkedRange.location, 1);
    EXPECT_EQ((signed)actualMarkedRange.length, 3);
    EXPECT_EQ((signed)actualSelectedRange.location, 3);
    EXPECT_EQ((signed)actualSelectedRange.length, 1);
  }
}

// This test verifies that calling insertText on the cocoa view will lead to a
// commit text IPC sent to the active widget.
TEST_F(InputMethodMacTest, InsertText) {
  // Some values for the call to insertText.
  NSString* text = @"sample text";
  NSRange replacementRange = NSMakeRange(0, 1);

  // Make the child view active and then call insertText with some values. We
  // should observe an IPC being sent to the |child_widget_|.
  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(child_widget_.get(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() insertText:text replacementRange:replacementRange];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      child_widget_->GetAndResetDispatchedMessages();
  EXPECT_EQ("CommitText", GetMessageNames(events));

  // Repeat the same steps for the tab's view.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() insertText:text replacementRange:replacementRange];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("CommitText", GetMessageNames(events));
}

// Inserting an empty string after a composition is cancelled must not crash
// and must leave the selection collapsed where the composition started.
TEST_F(InputMethodMacTest, InsertEmptyTextAfterCancelledComposition) {
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());

  // Start a composition, then cancel it with an empty marked text.
  [tab_GetInProcessNSView() setMarkedText:@"x"
                            selectedRange:NSMakeRange(1, 0)
                         replacementRange:NSMakeRange(2, 0)];
  [tab_GetInProcessNSView() setMarkedText:@""
                            selectedRange:NSMakeRange(0, 0)
                         replacementRange:NSMakeRange(NSNotFound, 0)];
  EXPECT_EQ((signed)[tab_GetInProcessNSView() markedRange].location,
            (signed)NSNotFound);
  EXPECT_NSEQ(NSMakeRange(2, 0), [tab_GetInProcessNSView() selectedRange]);

  // With no marked range, inserted text replaces the selection, so the caret
  // is predicted to land right after the inserted text.
  [tab_GetInProcessNSView() insertText:@""
                      replacementRange:NSMakeRange(NSNotFound, 0)];
  EXPECT_NSEQ(NSMakeRange(2, 0), [tab_GetInProcessNSView() selectedRange]);

  [tab_GetInProcessNSView() insertText:@"ab"
                      replacementRange:NSMakeRange(NSNotFound, 0)];
  EXPECT_NSEQ(NSMakeRange(4, 0), [tab_GetInProcessNSView() selectedRange]);
}

// This test makes sure that calling finishComposingText on the cocoa view will
// lead to a finish composing text IPC for a the corresponding active widget.
TEST_F(InputMethodMacTest, FinishComposingText) {
  // Some values for the call to setMarkedText.
  NSString* text = @"sample text";
  NSRange selectedRange = NSMakeRange(0, 4);
  NSRange replacementRange = NSMakeRange(0, 1);

  // Make child view active and then call finishComposingText. We should observe
  // an IPC being sent to the |child_widget_|.
  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(child_widget_.get(), text_input_manager()->GetActiveWidget());
  // In order to finish composing text, we must first have some marked text. So,
  // we will first call setMarkedText on cocoa view. This would lead to a set
  // composition IPC in the sink, but it doesn't matter since we will be looking
  // for a finish composing text IPC for this test.
  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  [tab_GetInProcessNSView() finishComposingText];
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      child_widget_->GetAndResetDispatchedMessages();
  EXPECT_EQ("SetComposition FinishComposingText", GetMessageNames(events));

  // Repeat the same steps for the tab's view.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(tab_widget(), text_input_manager()->GetActiveWidget());
  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  [tab_GetInProcessNSView() finishComposingText];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  EXPECT_EQ("SetComposition FinishComposingText", GetMessageNames(events));
}

TEST_F(InputMethodMacTest, SecurePasswordInput) {
  ASSERT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());
  ASSERT_EQ(text_input_manager(), tab_view()->GetTextInputManager());

  // RenderWidgetHostViewMacTest.LostFocusAndGotFocusOnSetActive checks the
  // GotFocus()/LostFocus() rules, just silence the warnings here.
  EXPECT_CALL(*host_, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(*host_, Blur()).Times(::testing::AnyNumber());

  [window_ makeFirstResponder:tab_view()->GetInProcessNSView()];

  // Shouldn't enable secure input if it's not a password textfield.
  tab_view()->SetActive(true);
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_PASSWORD);
  ASSERT_EQ(child_widget_.get(), text_input_manager()->GetActiveWidget());
  ASSERT_EQ(text_input_manager(), tab_view()->GetTextInputManager());
  ASSERT_EQ(ui::TEXT_INPUT_TYPE_PASSWORD, tab_view()->GetTextInputType());

  // Single matched calls immediately update IsPasswordInputEnabled().
  tab_view()->SetActive(true);
  EXPECT_TRUE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  tab_view()->SetActive(false);
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());
}

TEST_F(InputMethodMacTest, SecurePasswordInputDisabledInBackForwardCache) {
  ASSERT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  EXPECT_CALL(*host_, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(*host_, Blur()).Times(::testing::AnyNumber());

  [window_ makeFirstResponder:tab_view()->GetInProcessNSView()];
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_PASSWORD);
  tab_view()->SetActive(true);
  ASSERT_TRUE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  tab_view()->DidEnterBackForwardCache();
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());
}

// Secure Event Input must be released when the window resigns key while a
// password field is focused, and enabled again when the window becomes key.
// https://crbug.com/577708579
TEST_F(InputMethodMacTest, SecurePasswordInputDisabledWhenWindowResignsKey) {
  ASSERT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  EXPECT_CALL(*host_, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(*host_, Blur()).Times(::testing::AnyNumber());

  [window_ makeFirstResponder:tab_view()->GetInProcessNSView()];
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_PASSWORD);
  tab_view()->SetActive(true);
  ASSERT_TRUE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  // RenderWidgetHostViewCocoa calls OnWindowIsKeyChanged() when the window
  // resigns or becomes key. Unlike calling SetActive() directly, this updates
  // the window key status before the view is deactivated.
  tab_view()->OnWindowIsKeyChanged(false);
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  tab_view()->OnWindowIsKeyChanged(true);
  EXPECT_TRUE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  tab_view()->OnWindowIsKeyChanged(false);
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());
}

TEST_F(InputMethodMacTest, SecureHasBeenAPasswordInput) {
  ASSERT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());
  ASSERT_EQ(text_input_manager(), tab_view()->GetTextInputManager());

  // RenderWidgetHostViewMacTest.LostFocusAndGotFocusOnSetActive checks the
  // GotFocus()/LostFocus() rules, just silence the warnings here.
  EXPECT_CALL(*host_, Focus()).Times(::testing::AnyNumber());
  EXPECT_CALL(*host_, Blur()).Times(::testing::AnyNumber());

  [window_ makeFirstResponder:tab_view()->GetInProcessNSView()];

  // Shouldn't enable secure input if it's not a "has been a password"
  // textfield.
  tab_view()->SetActive(true);
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_TEXT,
                   ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  ASSERT_EQ(child_widget_.get(), text_input_manager()->GetActiveWidget());
  ASSERT_EQ(text_input_manager(), tab_view()->GetTextInputManager());
  ASSERT_EQ(ui::TEXT_INPUT_TYPE_TEXT, tab_view()->GetTextInputType());

  // Single matched calls immediately update IsPasswordInputEnabled().
  tab_view()->SetActive(true);
  EXPECT_TRUE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());

  tab_view()->SetActive(false);
  EXPECT_FALSE(ui::ScopedPasswordInputEnabler::IsPasswordInputEnabled());
}

TEST_F(InputMethodMacTest, MaskedPasswordSelectionNotExposedToCocoa) {
  RenderWidgetHostViewCocoa* cocoa_view = tab_GetInProcessNSView();
  NSArray* types = @[ NSPasteboardTypeString ];
  auto write_to_pasteboard = [&]() {
    NSPasteboard* pboard = [NSPasteboard pasteboardWithUniqueName];
    return [cocoa_view writeSelectionToPasteboard:pboard types:types];
  };

  // Positive control: normal selection is exposed to Cocoa and Services.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  tab_view()->SelectionChanged(u"public", 0, gfx::Range(0, 6),
                               /*set_by_script=*/false);
  EXPECT_EQ(u"public", [cocoa_view selectedText]);
  EXPECT_NSEQ(cocoa_view,
              [cocoa_view validRequestorForSendType:NSPasteboardTypeString
                                         returnType:nil]);
  EXPECT_TRUE(write_to_pasteboard());

  // Focused password field: range is preserved, text and Services are blocked.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_PASSWORD);
  tab_view()->SelectionChanged(u"secret", 0, gfx::Range(0, 6),
                               /*set_by_script=*/false);
  EXPECT_TRUE([cocoa_view selectedText].empty());
  EXPECT_NSEQ(NSMakeRange(0, 6), cocoa_view.selectedRange);
  EXPECT_NSEQ(nil, [cocoa_view validRequestorForSendType:NSPasteboardTypeString
                                              returnType:nil]);
  EXPECT_FALSE(write_to_pasteboard());

  // Blurred password field (TEXT_INPUT_TYPE_NONE): remains blocked.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_NONE);
  EXPECT_TRUE([cocoa_view selectedText].empty());
  EXPECT_NSEQ(nil, [cocoa_view validRequestorForSendType:NSPasteboardTypeString
                                              returnType:nil]);
  EXPECT_FALSE(write_to_pasteboard());

  // Non-active OOPIF masked selection while tab_view() holds active_view_ with
  // TEXT_INPUT_TYPE_TEXT (so cocoa_view is not password-like).
  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_PASSWORD);
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  delegate_.set_focused_widget(child_widget_.get());
  child_view_->SelectionChanged(u"secret", 0, gfx::Range(0, 6),
                                /*set_by_script=*/false);
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_TEXT, cocoa_view.textInputType);
  EXPECT_TRUE([cocoa_view selectedText].empty());
  EXPECT_NSEQ(NSMakeRange(0, 6), cocoa_view.selectedRange);
  EXPECT_NSEQ(nil, [cocoa_view validRequestorForSendType:NSPasteboardTypeString
                                              returnType:nil]);
  EXPECT_FALSE(write_to_pasteboard());
}

// This test creates a test view to mimic a child frame's view and verifies that
// calling ImeCancelComposition on either the child view or the tab's view will
// always lead to a call to cancelComposition on the cocoa view.
TEST_F(InputMethodMacTest, ImeCancelCompositionForAllViews) {
  // Some values for the call to setMarkedText.
  NSString* text = @"sample text";
  NSRange selectedRange = NSMakeRange(0, 1);
  NSRange replacementRange = NSMakeRange(0, 1);

  // Make Cocoa view assume there is marked text.
  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  EXPECT_TRUE(tab_GetInProcessNSView().hasMarkedText);
  child_view_->ImeCancelComposition();
  EXPECT_FALSE(tab_GetInProcessNSView().hasMarkedText);

  // Repeat for the tab's view.
  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  EXPECT_TRUE(tab_GetInProcessNSView().hasMarkedText);
  tab_view()->ImeCancelComposition();
  EXPECT_FALSE(tab_GetInProcessNSView().hasMarkedText);
}

// This test verifies that calling FocusedNodeChanged() on
// RenderWidgetHostViewMac calls cancelComposition on the Cocoa view.
TEST_F(InputMethodMacTest, FocusedNodeChanged) {
  // Some values for the call to setMarkedText.
  NSString* text = @"sample text";
  NSRange selectedRange = NSMakeRange(0, 1);
  NSRange replacementRange = NSMakeRange(0, 1);

  [tab_GetInProcessNSView() setMarkedText:text
                            selectedRange:selectedRange
                         replacementRange:replacementRange];
  EXPECT_TRUE(tab_GetInProcessNSView().hasMarkedText);
  tab_view()->FocusedNodeChanged(true, gfx::Rect());
  EXPECT_FALSE(tab_GetInProcessNSView().hasMarkedText);
}

// This test verifies that when a RenderWidgetHostView changes its
// TextInputState to NONE we send the IPC to stop monitor composition info and,
// conversely, when its state is set to non-NONE, we start monitoring the
// composition info.
TEST_F(InputMethodMacTest, MonitorCompositionRangeForActiveWidget) {
  // First, we need to make the cocoa view the first responder so that the
  // method RWHVMac::HasFocus() returns true. Then we can make sure that as long
  // as there is some TextInputState of non-NONE, the corresponding widget will
  // be asked to start monitoring composition info.
  [window_ makeFirstResponder:tab_GetInProcessNSView()];
  EXPECT_TRUE(tab_view()->HasFocus());

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;

  // Make the tab's widget active.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);

  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  // The tab's widget must have received an IPC regarding composition updates.
  EXPECT_EQ("SetFocus RequestCompositionUpdates", GetMessageNames(events));

  // The message should ask for monitoring updates, but no immediate update.
  MockWidgetInputHandler::DispatchedRequestCompositionUpdatesMessage* message =
      events.at(1)->ToRequestCompositionUpdates();
  EXPECT_FALSE(message->immediate_request());
  EXPECT_TRUE(message->monitor_request());

  // Now make the child view active.
  SetTextInputType(child_view_, ui::TEXT_INPUT_TYPE_TEXT);

  // The tab should receive another IPC for composition updates.
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  // The tab's widget must have received an IPC regarding composition updates.
  EXPECT_EQ("RequestCompositionUpdates", GetMessageNames(events));
  // This time, the tab should have been asked to stop monitoring (and no
  // immediate updates).
  message = events.at(0)->ToRequestCompositionUpdates();
  EXPECT_FALSE(message->immediate_request());
  EXPECT_FALSE(message->monitor_request());

  // The child too must have received an IPC for composition updates.
  events = child_widget_->GetAndResetDispatchedMessages();
  EXPECT_EQ("RequestCompositionUpdates", GetMessageNames(events));

  // Verify that the message is asking for monitoring to start; but no immediate
  // updates.
  message = events.at(0)->ToRequestCompositionUpdates();
  EXPECT_FALSE(message->immediate_request());
  EXPECT_TRUE(message->monitor_request());

  // Make the tab view active again.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);

  base::RunLoop().RunUntilIdle();
  events = child_widget_->GetAndResetDispatchedMessages();

  // Verify that the child received another IPC for composition updates.
  EXPECT_EQ("RequestCompositionUpdates", GetMessageNames(events));

  // Verify that this IPC is asking for no monitoring or immediate updates.
  message = events.at(0)->ToRequestCompositionUpdates();
  EXPECT_FALSE(message->immediate_request());
  EXPECT_FALSE(message->monitor_request());
}

TEST_F(InputMethodMacTest, TouchBarTextSuggestionsPresence) {
  base::test::ScopedFeatureList feature_list;
  EXPECT_NSEQ(nil, candidate_list_item());
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_PASSWORD);
  EXPECT_NSNE(nil, candidate_list_item());
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_NSNE(nil, candidate_list_item());
}

TEST_F(InputMethodMacTest, TouchBarCharacterPickerExcludedForRevealedPassword) {
  auto has_character_picker = [&]() {
    return [tab_GetInProcessNSView().touchBar.defaultItemIdentifiers
        containsObject:NSTouchBarItemIdentifierCharacterPicker];
  };

  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_TRUE(has_character_picker());

  // Password field excludes the character picker.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_PASSWORD);
  EXPECT_FALSE(has_character_picker());

  // Revealed password field (TEXT + HAS_BEEN_PASSWORD) also excludes it even
  // when transitioning directly from PASSWORD.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT,
                   ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  EXPECT_FALSE(has_character_picker());

  // Returning to a normal text field restores it.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_TRUE(has_character_picker());

  // Switching from normal text to a revealed password field keeps the same
  // TextInputType; setTextInputFlags: must still invalidate the Touch Bar.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT,
                   ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  EXPECT_FALSE(has_character_picker());
}

TEST_F(InputMethodMacTest, TouchBarCharacterPickerShowPopoverGuard) {
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);

  // Retain the Touch Bar and item to mirror AppKit hosting it while an
  // in-flight tap is delivered during teardown.
  NSTouchBar* touch_bar = tab_GetInProcessNSView().touchBar;
  ASSERT_NE(touch_bar, nil);
  NSPopoverTouchBarItem* item = base::apple::ObjCCast<NSPopoverTouchBarItem>(
      [touch_bar itemForIdentifier:NSTouchBarItemIdentifierCharacterPicker]);
  ASSERT_NE(item, nil);
  NSControl* button =
      base::apple::ObjCCast<NSControl>(item.collapsedRepresentation);
  ASSERT_NE(button, nil);

  TouchBarCharacterPickerTestState state;
  base::AutoReset<TouchBarCharacterPickerTestState*> reset_state(
      &g_character_picker_test_state, &state);

  NSTextView* text_view =
      [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 100, 30)];
  NSTextInputContext* input_context =
      [[NSTextInputContext alloc] initWithClient:text_view];
  ASSERT_NE(input_context, nil);
  base::ScopedClosureRunner deactivate_on_exit(base::BindOnce(^{
    [input_context deactivate];
  }));

  base::apple::ScopedObjCClassSwizzler palette_swizzler(
      [NSApplication class], [TouchBarCharacterPickerTestDonor class],
      @selector(orderFrontCharacterPalette:));

  // 1. No active TSM document or NSTextInputContext. Leaving -showPopover:
  //    unswizzled ensures HIToolbox would crash if the guard were absent.
  [window_ makeFirstResponder:nil];
  [[NSApp keyWindow] makeFirstResponder:nil];
  [[NSTextInputContext currentInputContext] deactivate];
  [input_context activate];
  [input_context deactivate];
  ASSERT_EQ([NSTextInputContext currentInputContext], nil);
  ASSERT_EQ(TSMGetActiveDocument(), nullptr);

  [button performClick:nil];
  EXPECT_EQ(state.order_front_character_palette_count, 1);

  // 2. In-flight tap arriving after blur / invalidateTouchBar is still guarded.
  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_NONE);
  [button performClick:nil];
  EXPECT_EQ(state.order_front_character_palette_count, 2);

  // 3. No active TSM document with a non-nil NSTextInputContext still
  //    redirects without crashing HIToolbox.
  ASSERT_EQ(TSMGetActiveDocument(), nullptr);
  {
    state.fake_input_context = input_context;
    base::apple::ScopedObjCClassSwizzler input_context_swizzler(
        [NSTextInputContext class], [TouchBarCharacterPickerTestDonor class],
        @selector(currentInputContext));

    [button performClick:nil];
    state.fake_input_context = nil;
  }
  EXPECT_EQ(state.order_front_character_palette_count, 3);

  // 4. Active TSM document with a nil NSTextInputContext still redirects.
  [input_context activate];
  ASSERT_NE(TSMGetActiveDocument(), nullptr);
  {
    base::apple::ScopedObjCClassSwizzler input_context_swizzler(
        [NSTextInputContext class], [TouchBarCharacterPickerTestDonor class],
        @selector(currentInputContext));
    base::apple::ScopedObjCClassSwizzler show_popover_swizzler(
        [item class], [TouchBarCharacterPickerTestDonor class],
        @selector(showPopover:));

    [button performClick:nil];
    EXPECT_EQ(state.show_popover_count, 0);
    EXPECT_EQ(state.order_front_character_palette_count, 4);

    // 5. Both active TSM document and NSTextInputContext preserve normal
    //    inline Touch Bar emoji popover dispatch.
    state.fake_input_context = input_context;
    [button performClick:nil];
    state.fake_input_context = nil;
  }

  EXPECT_EQ(state.show_popover_count, 1);
  EXPECT_EQ(state.order_front_character_palette_count, 4);
}

TEST_F(InputMethodMacTest, TouchBarTextSuggestionsReplacement) {
  base::test::ScopedFeatureList feature_list;
  FakeSpellChecker* spellChecker = [[FakeSpellChecker alloc] init];
  tab_GetInProcessNSView().spellCheckerForTesting =
      static_cast<NSSpellChecker*>(spellChecker);

  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_NSNE(nil, candidate_list_item());
  candidate_list_item().allowsCollapsing = NO;

  FakeTextCheckingResult* fakeResult =
      [FakeTextCheckingResult resultWithRange:NSMakeRange(0, 3)
                            replacementString:@"foo"];

  const std::u16string kOriginalString = u"abcxxxghi";

  // Change the selection once; requests completions from the spell checker.
  tab_view()->SelectionChanged(kOriginalString, 3, gfx::Range(3, 3),
                               /*set_by_script=*/false);

  NSInteger firstSequenceNumber = spellChecker.lastAssignedSequenceNumber;
  SpellCheckerCompletionHandlerType firstCompletionHandler =
      spellChecker.completionHandlers[@(firstSequenceNumber)];

  EXPECT_NE(nil, firstCompletionHandler);
  EXPECT_EQ(0U, candidate_list_item().candidates.count);

  // Instead of replying right away, change the selection again!
  tab_view()->SelectionChanged(kOriginalString, 3, gfx::Range(5, 5),
                               /*set_by_script=*/false);

  NSInteger secondSequenceNumber = spellChecker.lastAssignedSequenceNumber;
  SpellCheckerCompletionHandlerType secondCompletionHandler =
      spellChecker.completionHandlers[@(secondSequenceNumber)];

  EXPECT_NE(firstSequenceNumber, secondSequenceNumber);

  // Make sure that calling the stale completion handler is a no-op.
  firstCompletionHandler(firstSequenceNumber,
                         @[ static_cast<NSTextCheckingResult*>(fakeResult) ]);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0U, candidate_list_item().candidates.count);

  // But calling the current handler should work.
  secondCompletionHandler(secondSequenceNumber,
                          @[ static_cast<NSTextCheckingResult*>(fakeResult) ]);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1U, candidate_list_item().candidates.count);

  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("", GetMessageNames(events));

  // Now, select that result.
  [tab_GetInProcessNSView() candidateListTouchBarItem:candidate_list_item()
                         endSelectingCandidateAtIndex:0];
  base::RunLoop().RunUntilIdle();
  events = host_->GetAndResetDispatchedMessages();
  ASSERT_EQ("CommitText", GetMessageNames(events));
}

TEST_F(InputMethodMacTest, TouchBarTextSuggestionsNotRequestedForPasswords) {
  base::test::ScopedFeatureList feature_list;
  FakeSpellChecker* spellChecker = [[FakeSpellChecker alloc] init];
  tab_GetInProcessNSView().spellCheckerForTesting =
      static_cast<NSSpellChecker*>(spellChecker);

  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_PASSWORD);
  EXPECT_NSNE(nil, candidate_list_item());
  candidate_list_item().allowsCollapsing = NO;

  const std::u16string kOriginalString = u"abcxxxghi";

  // Change the selection once; completions should *not* be requested.
  tab_view()->SelectionChanged(kOriginalString, 3, gfx::Range(3, 3),
                               /*set_by_script=*/false);

  EXPECT_EQ(0U, spellChecker.lastAssignedSequenceNumber);
}

// https://crbug.com/893038: There exist code paths which set the selection
// range to gfx::Range::InvalidRange(). I'm not sure how to exercise them in
// practice, but this has caused crashes in the field.
TEST_F(InputMethodMacTest, TouchBarTextSuggestionsInvalidSelection) {
  base::test::ScopedFeatureList feature_list;
  FakeSpellChecker* spellChecker = [[FakeSpellChecker alloc] init];
  tab_GetInProcessNSView().spellCheckerForTesting =
      static_cast<NSSpellChecker*>(spellChecker);

  SetTextInputType(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);

  NSInteger firstSequenceNumber = spellChecker.lastAssignedSequenceNumber;
  SpellCheckerCompletionHandlerType firstCompletionHandler =
      spellChecker.completionHandlers[@(firstSequenceNumber)];

  if (firstSequenceNumber) {
    firstCompletionHandler(firstSequenceNumber, @[]);
    base::RunLoop().RunUntilIdle();
  }

  const std::u16string kOriginalString = u"abcxxxghi";

  tab_view()->SelectionChanged(kOriginalString, 3, gfx::Range::InvalidRange(),
                               /*set_by_script=*/false);

  NSInteger secondSequenceNumber = spellChecker.lastAssignedSequenceNumber;
  // If the selection changed to a bogus value, expect the machinery to have
  // bailed out early and not ended up requesting suggestions.
  EXPECT_EQ(firstSequenceNumber, secondSequenceNumber);
}

// This test verifies that in AutoResize mode a child-allocated
// viz::LocalSurfaceId will be properly routed and stored in the parent.
TEST_F(RenderWidgetHostViewMacTest, ChildAllocationAcceptedInParent) {
  viz::LocalSurfaceId local_surface_id1(rwhv_mac_->GetLocalSurfaceId());
  EXPECT_TRUE(local_surface_id1.is_valid());

  host_->SetAutoResize(true, gfx::Size(50, 50), gfx::Size(100, 100));

  viz::ChildLocalSurfaceIdAllocator child_allocator;
  child_allocator.UpdateFromParent(rwhv_mac_->GetLocalSurfaceId());
  child_allocator.GenerateId();
  viz::LocalSurfaceId local_surface_id2 =
      child_allocator.GetCurrentLocalSurfaceId();
  cc::RenderFrameMetadata metadata;
  metadata.viewport_size_in_pixels = gfx::Size(75, 75);
  metadata.local_surface_id = child_allocator.GetCurrentLocalSurfaceId();
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);

  viz::LocalSurfaceId local_surface_id3(rwhv_mac_->GetLocalSurfaceId());
  EXPECT_NE(local_surface_id1, local_surface_id3);
  EXPECT_EQ(local_surface_id2, local_surface_id3);
}

// This test verifies that when the child and parent both allocate their own
// viz::LocalSurfaceId the resulting conflict is resolved.
TEST_F(RenderWidgetHostViewMacTest, ConflictingAllocationsResolve) {
  viz::LocalSurfaceId local_surface_id1(rwhv_mac_->GetLocalSurfaceId());
  EXPECT_TRUE(local_surface_id1.is_valid());

  host_->SetAutoResize(true, gfx::Size(50, 50), gfx::Size(100, 100));
  viz::ChildLocalSurfaceIdAllocator child_allocator;
  child_allocator.UpdateFromParent(rwhv_mac_->GetLocalSurfaceId());
  child_allocator.GenerateId();
  viz::LocalSurfaceId local_surface_id2 =
      child_allocator.GetCurrentLocalSurfaceId();
  cc::RenderFrameMetadata metadata;
  metadata.viewport_size_in_pixels = gfx::Size(75, 75);
  metadata.local_surface_id = child_allocator.GetCurrentLocalSurfaceId();
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);

  // Cause a conflicting viz::LocalSurfaceId allocation
  BrowserCompositorMac* browser_compositor = rwhv_mac_->BrowserCompositor();
  browser_compositor->ForceNewSurfaceForTesting();
  viz::LocalSurfaceId local_surface_id3(rwhv_mac_->GetLocalSurfaceId());
  EXPECT_NE(local_surface_id1, local_surface_id3);

  // RenderWidgetHostImpl has delayed auto-resize processing. Yield here to
  // let it complete.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  viz::LocalSurfaceId local_surface_id4(rwhv_mac_->GetLocalSurfaceId());
  EXPECT_NE(local_surface_id1, local_surface_id4);
  EXPECT_NE(local_surface_id2, local_surface_id4);
  viz::LocalSurfaceId merged_local_surface_id(
      local_surface_id2.parent_sequence_number() + 1,
      local_surface_id2.child_sequence_number(),
      local_surface_id2.embed_token());
  EXPECT_EQ(local_surface_id4, merged_local_surface_id);
}

TEST_F(RenderWidgetHostViewMacTest, TransformToRootNoParentLayer) {
  gfx::PointF point(10, 20);
  rwhv_mac_->TransformPointToRootSurface(&point);
  EXPECT_EQ(point, gfx::PointF(10, 20));
}

TEST_F(RenderWidgetHostViewMacTest, TransformToRootWithParentLayer) {
  std::unique_ptr<ui::RecyclableCompositorMac> compositor =
      std::make_unique<ui::RecyclableCompositorMac>(
          ImageTransportFactory::GetInstance()->GetContextFactory());
  auto root_surface_layer = std::make_unique<ui::LayerSolidColor>();
  auto parent_layer = std::make_unique<ui::LayerSolidColor>();

  compositor->compositor()->SetRootLayer(root_surface_layer.get());
  root_surface_layer->SetBounds(gfx::Rect(-5, -10, 1000, 2000));
  parent_layer->SetBounds(gfx::Rect(100, 300, 500, 400));
  root_surface_layer->Add(parent_layer.get());
  gfx::PointF point(10, 20);
  rwhv_mac_->SetParentUiLayer(parent_layer.get());
  rwhv_mac_->TransformPointToRootSurface(&point);
  EXPECT_EQ(point, gfx::PointF(105, 310));
}

TEST_F(RenderWidgetHostViewMacTest, AccessibilityParentTest) {
  NSView* view = rwhv_mac_->GetInProcessNSView();

  // NSBox so it participates in the a11y hierarchy.
  NSView* parent_view = [[NSBox alloc] init];
  NSView* accessibility_parent = [[NSView alloc] init];
  NSWindow* window = [[NSWindow alloc]
      initWithContentRect:NSMakeRect(0, 0, 512, 512)
                styleMask:NSWindowStyleMaskResizable | NSWindowStyleMaskTitled
                  backing:NSBackingStoreBuffered
                    defer:NO];
  window.releasedWhenClosed = NO;
  [window.contentView addSubview:accessibility_parent];

  [parent_view addSubview:view];
  EXPECT_NSEQ([view accessibilityParent], parent_view);

  rwhv_mac_->SetParentAccessibilityElement(accessibility_parent);
  EXPECT_NSEQ([view accessibilityParent],
              NSAccessibilityUnignoredAncestor(accessibility_parent));
  EXPECT_NSNE(nil, [view accessibilityParent]);

  rwhv_mac_->SetParentAccessibilityElement(nil);
  EXPECT_NSEQ([view accessibilityParent], parent_view);
}

class FakeTextInputClientMacDelegate
    : public TextInputClientMac::AsyncRequestDelegate {
 public:
  FakeTextInputClientMacDelegate() = default;
  ~FakeTextInputClientMacDelegate() override = default;

  void SetResponseRect(const gfx::Rect& rect) { response_rect_ = rect; }

  void GetCharacterIndexAtPoint(
      RenderFrameHost* rfh,
      const TextInputClientMac::RequestToken& request_token,
      const gfx::Point& point) override {
    FAIL() << "Unexpected call to GetCharacterIndexAtPoint";
  }

  void GetFirstRectForRange(
      RenderFrameHost* rfh,
      const TextInputClientMac::RequestToken& request_token,
      const gfx::Range& range) override {
    TextInputClientMac::GetInstance()->SetFirstRectWhileLockedForTesting(
        request_token, response_rect_);
  }

 private:
  gfx::Rect response_rect_;
};

TEST_F(RenderWidgetHostViewMacTest, SyncGetFirstRectForRange_Clamped) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kCachedFirstRectAllowRangeOutsideSelection);

  // Focus the root frame tree node so GetFocusedRenderFrameHostImpl succeeds.
  contents()->GetPrimaryFrameTree().SetFocusedFrame(
      contents()->GetPrimaryFrameTree().root(), nullptr);

  // Set the view bounds to a known size.
  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 800, 600));

  // Create a fake delegate that returns an out-of-bounds rect.
  // Forged rect: x=-100, y=-200, w=10, h=20 (in physical pixels).
  float dsf = rwhv_mac_->GetDeviceScaleFactor();
  gfx::Rect forged_rect_in_pixels(-100, -200, 10, 20);

  auto fake_delegate = std::make_unique<FakeTextInputClientMacDelegate>();
  fake_delegate->SetResponseRect(forged_rect_in_pixels);

  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(
      std::move(fake_delegate));

  gfx::Rect rect;
  gfx::Range actual_range;
  bool success = false;

  // Call the method under test.
  rwhv_mac_->SyncGetFirstRectForRange(gfx::Range(1, 2), &rect, &actual_range,
                                      &success);

  EXPECT_TRUE(success);

  // Expected clamped rect (in DIPs).
  // Clamped to viewport (0, 0, 800, 600):
  // X should be clamped to 0.
  // Y should be clamped to 0.
  gfx::Rect expected_rect(0, 0, 10 / dsf, 20 / dsf);
  EXPECT_EQ(rect, expected_rect);

  // Restore default delegate.
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(nullptr);
}

// Answers GetFirstRectForRange() requests with a fixed rect. Replies from a
// separate task, as the renderer does, because TextInputClientMac holds its
// lock while sending an async request.
class AsyncFakeTextInputClientMacDelegate
    : public TextInputClientMac::AsyncRequestDelegate {
 public:
  explicit AsyncFakeTextInputClientMacDelegate(const gfx::Rect& response_rect)
      : response_rect_(response_rect) {}

  void GetCharacterIndexAtPoint(
      RenderFrameHost* rfh,
      const TextInputClientMac::RequestToken& request_token,
      const gfx::Point& point) override {
    FAIL() << "Unexpected call to GetCharacterIndexAtPoint";
  }

  void GetFirstRectForRange(
      RenderFrameHost* rfh,
      const TextInputClientMac::RequestToken& request_token,
      const gfx::Range& range) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&TextInputClientMac::SetFirstRectAndSignal,
                       base::Unretained(TextInputClientMac::GetInstance()),
                       request_token, response_rect_));
  }

 private:
  const gfx::Rect response_rect_;
};

// Verifies that GetFirstRectForRange() returns the renderer's bounds for the
// requested range, converted to DIPs, when the cache only has the caret's
// bounds for it.
TEST_F(RenderWidgetHostViewMacTest, GetFirstRectForRangeAsksRenderer) {
  base::test::ScopedFeatureList feature_list(
      features::kCachedFirstRectAllowRangeOutsideSelection);

  // Focus the root frame tree node so GetFocusedRenderFrameHostImpl succeeds.
  contents()->GetPrimaryFrameTree().SetFocusedFrame(
      contents()->GetPrimaryFrameTree().root(), nullptr);
  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 800, 600));

  // With the caret after "omw", the cached bounds for "omw" are the caret's.
  const gfx::Rect caret_rect(40, 10, 1, 20);
  rwhv_mac_->SelectionChanged(u"omw", 0, gfx::Range(3, 3),
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);
  gfx::Rect cached_rect;
  ASSERT_EQ(rwhv_mac_->GetCachedFirstRectForCharacterRange(
                gfx::Range(0, 3), &cached_rect, nullptr),
            RenderWidgetHostViewMac::GetCachedFirstRectResult::kFound);
  ASSERT_EQ(cached_rect, caret_rect);

  // The renderer reports the bounds of "omw" in physical pixels.
  const gfx::Rect text_rect(10, 10, 30, 20);
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(
      std::make_unique<AsyncFakeTextInputClientMacDelegate>(
          gfx::ScaleToEnclosingRect(text_rect,
                                    rwhv_mac_->GetDeviceScaleFactor())));

  base::test::TestFuture<const std::optional<gfx::Rect>&> future;
  rwhv_mac_->GetFirstRectForRange(gfx::Range(0, 3), future.GetCallback());
  EXPECT_EQ(future.Get(), text_rect);

  // Restore default delegate.
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(nullptr);
}

// Verifies that GetFirstRectForRange() returns the cached bounds for the
// requested range when the renderer has none.
TEST_F(RenderWidgetHostViewMacTest, GetFirstRectForRangeFallsBackToCachedRect) {
  base::test::ScopedFeatureList feature_list(
      features::kCachedFirstRectAllowRangeOutsideSelection);

  // Focus the root frame tree node so GetFocusedRenderFrameHostImpl succeeds.
  contents()->GetPrimaryFrameTree().SetFocusedFrame(
      contents()->GetPrimaryFrameTree().root(), nullptr);
  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 800, 600));

  const gfx::Rect caret_rect(40, 10, 1, 20);
  rwhv_mac_->SelectionChanged(u"omw", 0, gfx::Range(3, 3),
                              /*set_by_script=*/false);
  rwhv_mac_->SelectionBoundsChanged(caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    caret_rect, base::i18n::LEFT_TO_RIGHT,
                                    gfx::Rect(), false);

  // The renderer has no bounds for "omw", e.g. because it's in an EditContext
  // whose page didn't provide any.
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(
      std::make_unique<AsyncFakeTextInputClientMacDelegate>(gfx::Rect()));

  base::test::TestFuture<const std::optional<gfx::Rect>&> future;
  rwhv_mac_->GetFirstRectForRange(gfx::Range(0, 3), future.GetCallback());
  EXPECT_EQ(future.Get(), caret_rect);

  // Restore default delegate.
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(nullptr);
}

// Verifies that GetFirstRectForRange() clamps the renderer's bounds to the
// visible viewport.
TEST_F(RenderWidgetHostViewMacTest, GetFirstRectForRangeClamped) {
  // Focus the root frame tree node so GetFocusedRenderFrameHostImpl succeeds.
  contents()->GetPrimaryFrameTree().SetFocusedFrame(
      contents()->GetPrimaryFrameTree().root(), nullptr);
  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 800, 600));

  // Forged rect outside of the viewport, in physical pixels.
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(
      std::make_unique<AsyncFakeTextInputClientMacDelegate>(
          gfx::Rect(-100, -200, 10, 20)));

  base::test::TestFuture<const std::optional<gfx::Rect>&> future;
  rwhv_mac_->GetFirstRectForRange(gfx::Range(1, 2), future.GetCallback());

  // X and Y are clamped to the viewport's origin.
  const float dsf = rwhv_mac_->GetDeviceScaleFactor();
  const gfx::Rect expected_rect(0, 0, 10 / dsf, 20 / dsf);
  EXPECT_EQ(future.Get(), expected_rect);

  // Restore default delegate.
  TextInputClientMac::GetInstance()->SetAsyncRequestDelegateForTesting(nullptr);
}

TEST_F(RenderWidgetHostViewMacTest, DisplayPopupMenuCancelsPendingMenuOnHide) {
  int menu_run_count = 0;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner1;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner2;
  base::test::TestFuture<std::optional<uint32_t>> menu1_future;
  base::test::TestFuture<std::optional<uint32_t>> menu2_future;

  base::ScopedClosureRunner unregister_callback(base::BindOnce(
      [](NSView* view) {
        [WebMenuRunner unregisterForTestingMenuRunCallbackForView:view];
      },
      rwhv_cocoa_));
  [WebMenuRunner
      registerForTestingMenuRunCallback:
          base::BindLambdaForTesting([&](NSView* view, NSRect bounds,
                                         int index) {
            ++menu_run_count;
            if (menu_run_count == 1) {
              // Queue a second popup menu while the first is running, then hide
              // it before the first menu finishes.
              rwhv_mac_->GetNSView()->DisplayPopupMenu(
                  remote_cocoa::mojom::PopupMenu::New(
                      std::vector<blink::mojom::MenuItemPtr>(),
                      gfx::Rect(0, 0, 10, 10), 12.0, /*right_aligned=*/false,
                      /*selected_item=*/0,
                      runner2.BindNewPipeAndPassReceiver()),
                  menu2_future.GetCallback());
              runner2->Hide();
            }
          })
                                forView:rwhv_cocoa_];

  rwhv_mac_->GetNSView()->DisplayPopupMenu(
      remote_cocoa::mojom::PopupMenu::New(
          std::vector<blink::mojom::MenuItemPtr>(), gfx::Rect(0, 0, 10, 10),
          12.0, /*right_aligned=*/false, /*selected_item=*/0,
          runner1.BindNewPipeAndPassReceiver()),
      menu1_future.GetCallback());

  EXPECT_EQ(menu1_future.Get(), std::nullopt);
  EXPECT_EQ(menu2_future.Get(), std::nullopt);

  // Flush the posted DisplayPendingPopupMenu task to ensure menu 2 never runs.
  base::RunLoop barrier;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, barrier.QuitClosure());
  barrier.Run();

  EXPECT_EQ(menu_run_count, 1);
}

TEST_F(RenderWidgetHostViewMacTest,
       DisplayPopupMenuCancelsPendingMenuOnDisconnect) {
  int menu_run_count = 0;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner1;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner2;
  base::test::TestFuture<std::optional<uint32_t>> menu1_future;
  base::test::TestFuture<std::optional<uint32_t>> menu2_future;

  base::ScopedClosureRunner unregister_callback(base::BindOnce(
      [](NSView* view) {
        [WebMenuRunner unregisterForTestingMenuRunCallbackForView:view];
      },
      rwhv_cocoa_));
  [WebMenuRunner
      registerForTestingMenuRunCallback:
          base::BindLambdaForTesting([&](NSView* view, NSRect bounds,
                                         int index) {
            ++menu_run_count;
            if (menu_run_count == 1) {
              // Queue a second popup menu while the first is running, then
              // disconnect its PopupMenuRunner remote before the first ends.
              rwhv_mac_->GetNSView()->DisplayPopupMenu(
                  remote_cocoa::mojom::PopupMenu::New(
                      std::vector<blink::mojom::MenuItemPtr>(),
                      gfx::Rect(0, 0, 10, 10), 12.0, /*right_aligned=*/false,
                      /*selected_item=*/0,
                      runner2.BindNewPipeAndPassReceiver()),
                  menu2_future.GetCallback());
              runner2.reset();
            }
          })
                                forView:rwhv_cocoa_];

  rwhv_mac_->GetNSView()->DisplayPopupMenu(
      remote_cocoa::mojom::PopupMenu::New(
          std::vector<blink::mojom::MenuItemPtr>(), gfx::Rect(0, 0, 10, 10),
          12.0, /*right_aligned=*/false, /*selected_item=*/0,
          runner1.BindNewPipeAndPassReceiver()),
      menu1_future.GetCallback());

  EXPECT_EQ(menu1_future.Get(), std::nullopt);
  EXPECT_EQ(menu2_future.Get(), std::nullopt);

  base::RunLoop barrier;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, barrier.QuitClosure());
  barrier.Run();

  EXPECT_EQ(menu_run_count, 1);
}

TEST_F(RenderWidgetHostViewMacTest,
       DisplayPopupMenuDisplaysUncancelledPendingMenu) {
  int menu_run_count = 0;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner1;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner2;
  base::test::TestFuture<std::optional<uint32_t>> menu1_future;
  base::test::TestFuture<std::optional<uint32_t>> menu2_future;

  base::ScopedClosureRunner unregister_callback(base::BindOnce(
      [](NSView* view) {
        [WebMenuRunner unregisterForTestingMenuRunCallbackForView:view];
      },
      rwhv_cocoa_));
  [WebMenuRunner
      registerForTestingMenuRunCallback:
          base::BindLambdaForTesting([&](NSView* view, NSRect bounds,
                                         int index) {
            ++menu_run_count;
            if (menu_run_count == 1) {
              rwhv_mac_->GetNSView()->DisplayPopupMenu(
                  remote_cocoa::mojom::PopupMenu::New(
                      std::vector<blink::mojom::MenuItemPtr>(),
                      gfx::Rect(0, 0, 10, 10), 12.0, /*right_aligned=*/false,
                      /*selected_item=*/0,
                      runner2.BindNewPipeAndPassReceiver()),
                  menu2_future.GetCallback());
            }
          })
                                forView:rwhv_cocoa_];

  rwhv_mac_->GetNSView()->DisplayPopupMenu(
      remote_cocoa::mojom::PopupMenu::New(
          std::vector<blink::mojom::MenuItemPtr>(), gfx::Rect(0, 0, 10, 10),
          12.0, /*right_aligned=*/false, /*selected_item=*/0,
          runner1.BindNewPipeAndPassReceiver()),
      menu1_future.GetCallback());

  EXPECT_EQ(menu1_future.Get(), std::nullopt);
  EXPECT_EQ(menu2_future.Get(), std::nullopt);
  EXPECT_EQ(menu_run_count, 2);
}

TEST_F(RenderWidgetHostViewMacTest,
       DisplayPopupMenuStalePendingTaskDoesNotDisplayHiddenLaterMenu) {
  int menu_run_count = 0;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner1;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner2;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner3;
  mojo::Remote<remote_cocoa::mojom::PopupMenuRunner> runner4;
  base::test::TestFuture<std::optional<uint32_t>> menu1_future;
  base::test::TestFuture<std::optional<uint32_t>> menu2_future;
  base::test::TestFuture<std::optional<uint32_t>> menu3_future;
  base::test::TestFuture<std::optional<uint32_t>> menu4_future;

  base::ScopedClosureRunner unregister_callback(base::BindOnce(
      [](NSView* view) {
        [WebMenuRunner unregisterForTestingMenuRunCallbackForView:view];
      },
      rwhv_cocoa_));
  [WebMenuRunner
      registerForTestingMenuRunCallback:
          base::BindLambdaForTesting([&](NSView* view, NSRect bounds,
                                         int index) {
            ++menu_run_count;
            if (menu_run_count == 1) {
              // Queue menu 2 so exiting menu 1 posts DisplayPendingPopupMenu
              // for menu 2 (task A).
              rwhv_mac_->GetNSView()->DisplayPopupMenu(
                  remote_cocoa::mojom::PopupMenu::New(
                      std::vector<blink::mojom::MenuItemPtr>(),
                      gfx::Rect(0, 0, 10, 10), 12.0, /*right_aligned=*/false,
                      /*selected_item=*/0,
                      runner2.BindNewPipeAndPassReceiver()),
                  menu2_future.GetCallback());
            } else if (menu_run_count == 2) {
              // While menu 3 is running (ahead of task A), queue menu 4 and
              // hide it so its Hide() sits behind task A in the task queue.
              rwhv_mac_->GetNSView()->DisplayPopupMenu(
                  remote_cocoa::mojom::PopupMenu::New(
                      std::vector<blink::mojom::MenuItemPtr>(),
                      gfx::Rect(0, 0, 10, 10), 12.0, /*right_aligned=*/false,
                      /*selected_item=*/0,
                      runner4.BindNewPipeAndPassReceiver()),
                  menu4_future.GetCallback());
              runner4->Hide();
            }
          })
                                forView:rwhv_cocoa_];

  // Step 1: Run menu 1, which queues menu 2 and posts task A on exit.
  rwhv_mac_->GetNSView()->DisplayPopupMenu(
      remote_cocoa::mojom::PopupMenu::New(
          std::vector<blink::mojom::MenuItemPtr>(), gfx::Rect(0, 0, 10, 10),
          12.0, /*right_aligned=*/false, /*selected_item=*/0,
          runner1.BindNewPipeAndPassReceiver()),
      menu1_future.GetCallback());

  // Step 2: Before task A runs, synchronously start menu 3 (superseding menu 2)
  // which queues menu 4 and hides it.
  rwhv_mac_->GetNSView()->DisplayPopupMenu(
      remote_cocoa::mojom::PopupMenu::New(
          std::vector<blink::mojom::MenuItemPtr>(), gfx::Rect(0, 0, 10, 10),
          12.0, /*right_aligned=*/false, /*selected_item=*/0,
          runner3.BindNewPipeAndPassReceiver()),
      menu3_future.GetCallback());

  EXPECT_EQ(menu1_future.Get(), std::nullopt);
  EXPECT_EQ(menu2_future.Get(), std::nullopt);
  EXPECT_EQ(menu3_future.Get(), std::nullopt);
  EXPECT_EQ(menu4_future.Get(), std::nullopt);

  // Flush task A, menu 4's Hide(), and menu 4's posted DisplayPendingPopupMenu.
  base::RunLoop barrier;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, barrier.QuitClosure());
  barrier.Run();

  // Only menu 1 and menu 3 should have run; stale task A must not run menu 4.
  EXPECT_EQ(menu_run_count, 2);
}

class RenderWidgetHostViewMacFrameEvictionTest
    : public RenderWidgetHostViewMacTest {
 public:
  RenderWidgetHostViewMacFrameEvictionTest()
      : RenderWidgetHostViewMacFrameEvictionTest(
            {::features::kHideDelegatedFrameHostMac,
             kBrowserCompositorMacRespectHiddenState},
            {}) {}

  RenderWidgetHostViewMacFrameEvictionTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUp() override {
    RenderWidgetHostViewMacTest::SetUp();

    compositor_ = std::make_unique<ui::RecyclableCompositorMac>(
        ImageTransportFactory::GetInstance()->GetContextFactory());
    root_layer_ = std::make_unique<ui::LayerSolidColor>();
    parent_layer_ = std::make_unique<ui::LayerSolidColor>();
    compositor_->compositor()->SetRootLayer(root_layer_.get());
    root_layer_->Add(parent_layer_.get());

    rwhv_mac_->SetParentUiLayer(parent_layer_.get());
    rwhv_mac_->SetBounds(gfx::Rect(0, 0, 400, 300));
    ASSERT_TRUE(rwhv_mac_->HasSavedCompositorFrame());
  }

  void TearDown() override {
    if (rwhv_mac_) {
      rwhv_mac_->SetParentUiLayer(nullptr);
    }
    parent_layer_.reset();
    root_layer_.reset();
    compositor_.reset();
    RenderWidgetHostViewMacTest::TearDown();
  }

 protected:
  base::flat_set<viz::SurfaceRange> GetPendingSurfaceRanges() const {
    return compositor_->compositor()
        ->host_for_testing()
        ->pending_commit_state()
        ->SurfaceRanges();
  }

  void PurgeUnlockedFrames() {
    // `mock_owner_delegate_` is a StubRenderWidgetHostOwnerDelegate, not a
    // RenderViewHostImpl, so clear it while FrameEvictionManager queries
    // RenderWidgetHostImpl::CollectSurfaceIdsForEviction().
    host_->set_owner_delegate(nullptr);
    viz::FrameEvictionManager::GetInstance()->PurgeAllUnlockedFrames();
    host_->set_owner_delegate(&mock_owner_delegate_);
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ui::RecyclableCompositorMac> compositor_;
  std::unique_ptr<ui::LayerSolidColor> root_layer_;
  std::unique_ptr<ui::LayerSolidColor> parent_layer_;
};

TEST_F(RenderWidgetHostViewMacFrameEvictionTest,
       HiddenViewStaysUnlockedOnParentLayerReattach) {
  auto* eviction_manager = viz::FrameEvictionManager::GetInstance();
  const size_t locked_before =
      eviction_manager->GetLockedFramesCountForTesting();
  const size_t unlocked_before =
      eviction_manager->GetUnlockedFramesCountForTesting();
  ASSERT_GE(locked_before, 1u);

  rwhv_mac_->Hide();
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_before - 1);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before + 1);

  // Detaching and reattaching the parent layer (as happens to hidden BFCache
  // views on tab switch away and back) must not re-lock the frame.
  rwhv_mac_->SetParentUiLayer(nullptr);
  rwhv_mac_->SetParentUiLayer(parent_layer_.get());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_before - 1);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before + 1);

  rwhv_mac_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(), locked_before);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before);
}

TEST_F(RenderWidgetHostViewMacFrameEvictionTest,
       EvictedHiddenViewNotResurrectedOnParentLayerReattach) {
  auto* dfh = rwhv_mac_->BrowserCompositor()->GetDelegatedFrameHost();
  auto* eviction_manager = viz::FrameEvictionManager::GetInstance();

  rwhv_mac_->Hide();
  rwhv_mac_->SetParentUiLayer(nullptr);
  PurgeUnlockedFrames();
  ASSERT_FALSE(rwhv_mac_->HasSavedCompositorFrame());
  ASSERT_FALSE(dfh->HasPrimarySurface());

  const size_t locked_after_evict =
      eviction_manager->GetLockedFramesCountForTesting();
  const size_t unlocked_after_evict =
      eviction_manager->GetUnlockedFramesCountForTesting();

  rwhv_mac_->SetParentUiLayer(parent_layer_.get());
  EXPECT_FALSE(rwhv_mac_->HasSavedCompositorFrame());
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_after_evict);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_after_evict);

  // Showing the view re-embeds and locks a new frame.
  rwhv_mac_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_TRUE(rwhv_mac_->HasSavedCompositorFrame());
  EXPECT_TRUE(dfh->HasPrimarySurface());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_after_evict + 1);
}

TEST_F(RenderWidgetHostViewMacFrameEvictionTest,
       ResizeWhileHiddenDoesNotResurrectEvictedFrame) {
  auto* dfh = rwhv_mac_->BrowserCompositor()->GetDelegatedFrameHost();
  auto* eviction_manager = viz::FrameEvictionManager::GetInstance();

  rwhv_mac_->Hide();
  PurgeUnlockedFrames();
  ASSERT_FALSE(rwhv_mac_->HasSavedCompositorFrame());
  ASSERT_FALSE(dfh->HasPrimarySurface());

  const size_t locked_after_evict =
      eviction_manager->GetLockedFramesCountForTesting();
  const size_t unlocked_after_evict =
      eviction_manager->GetUnlockedFramesCountForTesting();

  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 500, 400));
  ASSERT_EQ(rwhv_mac_->BrowserCompositor()->GetRendererSize(),
            gfx::Size(500, 400));
  EXPECT_FALSE(rwhv_mac_->HasSavedCompositorFrame());
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_after_evict);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_after_evict);

  // Showing the view after a hidden resize re-embeds at the new size.
  rwhv_mac_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_TRUE(rwhv_mac_->HasSavedCompositorFrame());
  EXPECT_TRUE(dfh->HasPrimarySurface());
  EXPECT_EQ(rwhv_mac_->BrowserCompositor()->GetRendererSize(),
            gfx::Size(500, 400));
}

TEST_F(RenderWidgetHostViewMacFrameEvictionTest,
       ResizeWhileHiddenAdvancesFallbackAndStaysUnlocked) {
  auto* eviction_manager = viz::FrameEvictionManager::GetInstance();
  auto* layer = rwhv_mac_->BrowserCompositor()->GetDelegatedFrameHostLayer();
  const size_t locked_before =
      eviction_manager->GetLockedFramesCountForTesting();
  const size_t unlocked_before =
      eviction_manager->GetUnlockedFramesCountForTesting();
  ASSERT_GE(locked_before, 1u);

  rwhv_mac_->Hide();
  const viz::LocalSurfaceId lsi_before =
      rwhv_mac_->BrowserCompositor()->GetRendererLocalSurfaceId();

  // Resizing an un-evicted hidden view takes EmbedSurface()'s hidden-resize
  // branch: advancing oldest_acceptable_fallback while keeping it unlocked.
  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 500, 400));
  ASSERT_EQ(rwhv_mac_->BrowserCompositor()->GetRendererSize(),
            gfx::Size(500, 400));
  const viz::SurfaceId* fallback = layer->GetOldestAcceptableFallback();
  ASSERT_TRUE(fallback);
  EXPECT_TRUE(fallback->local_surface_id().IsNewerThan(lsi_before));
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_before - 1);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before + 1);
}

TEST_F(RenderWidgetHostViewMacFrameEvictionTest,
       OccludedThenHiddenStaysUnlockedOnReattach) {
  auto* eviction_manager = viz::FrameEvictionManager::GetInstance();
  const size_t locked_before =
      eviction_manager->GetLockedFramesCountForTesting();
  const size_t unlocked_before =
      eviction_manager->GetUnlockedFramesCountForTesting();
  ASSERT_GE(locked_before, 1u);

  // Occlusion keeps the frame locked.
  rwhv_mac_->WasOccluded();
  EXPECT_TRUE(rwhv_mac_->HasSavedCompositorFrame());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(), locked_before);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before);

  // Hiding an already-occluded view unlocks it, and reattaching keeps it
  // unlocked.
  rwhv_mac_->Hide();
  rwhv_mac_->SetParentUiLayer(nullptr);
  rwhv_mac_->SetParentUiLayer(parent_layer_.get());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_before - 1);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before + 1);
}

class RenderWidgetHostViewMacBFCacheTest
    : public RenderWidgetHostViewMacFrameEvictionTest {
 public:
  RenderWidgetHostViewMacBFCacheTest()
      : RenderWidgetHostViewMacFrameEvictionTest(
            {::features::kHideDelegatedFrameHostMac,
             kBrowserCompositorMacRespectHiddenState,
             ::features::kClearSurfaceOnEnterBackForwardCache},
            {}) {}
};

TEST_F(RenderWidgetHostViewMacBFCacheTest,
       BFCacheViewRemainsClearedAcrossTabSwitchAndResize) {
  auto* dfh = rwhv_mac_->BrowserCompositor()->GetDelegatedFrameHost();
  auto* eviction_manager = viz::FrameEvictionManager::GetInstance();
  const viz::SurfaceId id_before_cached = dfh->GetCurrentSurfaceId();
  const size_t locked_before =
      eviction_manager->GetLockedFramesCountForTesting();
  const size_t unlocked_before =
      eviction_manager->GetUnlockedFramesCountForTesting();
  ASSERT_TRUE(id_before_cached.is_valid());
  ASSERT_GE(locked_before, 1u);
  ASSERT_FALSE(GetPendingSurfaceRanges().empty());

  rwhv_mac_->OnOldViewDidNavigatePreCommit();
  rwhv_mac_->Hide();
  rwhv_mac_->DidEnterBackForwardCache();
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_TRUE(GetPendingSurfaceRanges().empty());
  EXPECT_TRUE(rwhv_mac_->HasSavedCompositorFrame());
  EXPECT_EQ(dfh->GetCurrentSurfaceId(), id_before_cached);
  EXPECT_EQ(dfh->GetBFCacheFallbackSurfaceIdForTesting(), id_before_cached);

  // Tab switch away and back (detaching/reattaching parent_ui_layer_) and
  // resizing while in BFCache must keep the primary surface cleared and the
  // frame unlocked.
  rwhv_mac_->SetParentUiLayer(nullptr);
  rwhv_mac_->SetParentUiLayer(parent_layer_.get());
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_TRUE(GetPendingSurfaceRanges().empty());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_before - 1);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before + 1);

  rwhv_mac_->SetBounds(gfx::Rect(0, 0, 500, 400));
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_TRUE(GetPendingSurfaceRanges().empty());
  EXPECT_FALSE(dfh->GetBFCacheFallbackSurfaceIdForTesting().is_valid());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(),
            locked_before - 1);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before + 1);

  // Showing the view re-embeds and re-locks the frame.
  rwhv_mac_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_TRUE(dfh->HasPrimarySurface());
  EXPECT_FALSE(GetPendingSurfaceRanges().empty());
  EXPECT_EQ(eviction_manager->GetLockedFramesCountForTesting(), locked_before);
  EXPECT_EQ(eviction_manager->GetUnlockedFramesCountForTesting(),
            unlocked_before);
}

class RenderWidgetHostViewMacBFCacheWithoutRespectHiddenStateTest
    : public RenderWidgetHostViewMacFrameEvictionTest {
 public:
  RenderWidgetHostViewMacBFCacheWithoutRespectHiddenStateTest()
      : RenderWidgetHostViewMacFrameEvictionTest(
            {::features::kHideDelegatedFrameHostMac,
             ::features::kClearSurfaceOnEnterBackForwardCache},
            {kBrowserCompositorMacRespectHiddenState}) {}
};

TEST_F(RenderWidgetHostViewMacBFCacheWithoutRespectHiddenStateTest,
       BFCacheEntryNoOpsWithoutRespectHiddenState) {
  auto* dfh = rwhv_mac_->BrowserCompositor()->GetDelegatedFrameHost();
  ASSERT_TRUE(dfh->HasPrimarySurface());

  // Without kBrowserCompositorMacRespectHiddenState, an attached view still
  // reports DelegatedFrameHostIsVisible() == true, so DidEnterBackForwardCache
  // must leave the primary surface intact rather than entering a mixed state.
  rwhv_mac_->OnOldViewDidNavigatePreCommit();
  rwhv_mac_->Hide();
  rwhv_mac_->DidEnterBackForwardCache();

  EXPECT_TRUE(dfh->HasPrimarySurface());
  EXPECT_FALSE(GetPendingSurfaceRanges().empty());
}

class RenderWidgetHostViewMacDragPressTest
    : public RenderWidgetHostViewMacTest {
 public:
  void SetUp() override {
    RenderWidgetHostViewMacTest::SetUp();
    [window_ orderBack:nil];
    other_view_ = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)];
    [window_.contentView addSubview:other_view_];
    ui::SetPressedMouseButtonsForTesting(/*buttons=*/1u << 0);
    ui::SetMouseEventCountersForTesting(std::pair{1u, 1u});
    ui::ClearLeftMousePressForDrag();
  }

  void TearDown() override {
    ui::SetMouseEventCountersForTesting(/*counters=*/std::nullopt);
    ui::SetPressedMouseButtonsForTesting(/*buttons=*/std::nullopt);
    ui::ClearLeftMousePressForDrag();
    [other_view_ removeFromSuperview];
    [window_ close];
    RenderWidgetHostViewMacTest::TearDown();
  }

 protected:
  NSPoint CenterPoint() const {
    const NSRect bounds = window_.contentView.bounds;
    return NSMakePoint(NSMidX(bounds), NSMidY(bounds));
  }

  void PressLeftMouseAt(NSPoint point) {
    [rwhv_cocoa_ mouseDown:cocoa_test_event_utils::LeftMouseDownAtPointInWindow(
                               point, window_)];
  }

  NSView* __strong other_view_;
};

TEST_F(RenderWidgetHostViewMacDragPressTest, ArmsOnDownAndClearsOnUp) {
  PressLeftMouseAt(CenterPoint());
  EXPECT_TRUE(ui::ConsumeLeftMousePressForDrag(window_.contentView));

  PressLeftMouseAt(CenterPoint());
  [rwhv_cocoa_ mouseEvent:cocoa_test_event_utils::MouseEventAtPointInWindow(
                              CenterPoint(), NSEventTypeLeftMouseUp, window_,
                              /*clickCount=*/1)];
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));
}

TEST_F(RenderWidgetHostViewMacDragPressTest, ClearsOnMouseMoved) {
  PressLeftMouseAt(CenterPoint());
  [rwhv_cocoa_ mouseMoved:cocoa_test_event_utils::MouseEventAtPointInWindow(
                              CenterPoint(), NSEventTypeMouseMoved, window_,
                              /*clickCount=*/0)];
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));
}

TEST_F(RenderWidgetHostViewMacDragPressTest, ClearedOnHostDisconnected) {
  PressLeftMouseAt(CenterPoint());
  rwhv_mac_.ExtractAsDangling()->DestroyOrDefer();
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));

  PressLeftMouseAt(CenterPoint());
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));
}

TEST_F(RenderWidgetHostViewMacDragPressTest,
       IgnoredClickUnderOverlappingViewClearsPriorPress) {
  const NSRect bounds = window_.contentView.bounds;
  NSView* overlapping = [[NSView alloc]
      initWithFrame:NSMakeRect(NSMidX(bounds), NSMinY(bounds),
                               NSWidth(bounds) / 2, NSHeight(bounds))];
  [window_.contentView addSubview:overlapping];
  ui::RecordLeftMousePressForDrag(other_view_);
  PressLeftMouseAt(
      NSMakePoint(NSMaxX(bounds) - NSWidth(bounds) / 4, NSMidY(bounds)));
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));
}

TEST_F(RenderWidgetHostViewMacDragPressTest,
       DelegateHandledClickClearsPriorPress) {
  id mock_delegate = [OCMockObject
      niceMockForProtocol:@protocol(RenderWidgetHostViewMacDelegate)];
  [[[mock_delegate stub] andReturnValue:@YES] handleEvent:[OCMArg any]];
  [rwhv_cocoa_ setResponderDelegate:mock_delegate];
  ui::RecordLeftMousePressForDrag(other_view_);
  PressLeftMouseAt(CenterPoint());
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));
}

TEST_F(RenderWidgetHostViewMacDragPressTest, ClearedWhenRemovedFromWindow) {
  PressLeftMouseAt(CenterPoint());
  [rwhv_cocoa_ removeFromSuperview];
  [window_.contentView addSubview:rwhv_cocoa_];
  EXPECT_FALSE(ui::ConsumeLeftMousePressForDrag(window_.contentView));

  ui::RecordLeftMousePressForDrag(other_view_);
  [rwhv_cocoa_ removeFromSuperview];
  [window_.contentView addSubview:rwhv_cocoa_];
  EXPECT_TRUE(ui::ConsumeLeftMousePressForDrag(window_.contentView));
}

namespace {

id MockDirectTouchEventForView(NSSet<NSTouch*>* touches, NSView* view) {
  id mock_event = [OCMockObject niceMockForClass:[NSEvent class]];
  NSEventType event_type = NSEventTypeDirectTouch;
  NSEventModifierFlags flags = 0;
  NSTimeInterval timestamp = 1.0;
  [(NSEvent*)[[mock_event stub] andReturnValue:OCMOCK_VALUE(event_type)] type];
  [(NSEvent*)[[mock_event stub] andReturnValue:OCMOCK_VALUE(flags)]
      modifierFlags];
  [(NSEvent*)[[mock_event stub] andReturnValue:OCMOCK_VALUE(timestamp)]
      timestamp];
  [[[mock_event stub] andReturn:touches] touchesMatchingPhase:NSTouchPhaseAny
                                                       inView:view];
  return mock_event;
}

NSGestureRecognizer* FindDirectTouchRecognizer(NSView* view) {
  Class recognizer_class =
      NSClassFromString(@"RenderWidgetHostDirectTouchGestureRecognizer");
  for (NSGestureRecognizer* recognizer in view.gestureRecognizers) {
    if ([recognizer isKindOfClass:recognizer_class]) {
      return recognizer;
    }
  }
  return nil;
}

FakeRWHVMDirectTouch* MakeDirectTouch(id<NSObject, NSCopying> identity,
                                      NSTouchPhase phase,
                                      NSPoint location = NSMakePoint(20, 20)) {
  return [[FakeRWHVMDirectTouch alloc] initWithIdentity:identity
                                                  phase:phase
                                                   type:NSTouchTypeDirect
                                               location:location];
}

// Returns the touch events dispatched to the renderer since the last call.
std::vector<blink::WebTouchEvent> TakeDispatchedTouchEvents(
    MockRenderWidgetHostImpl* host) {
  std::vector<blink::WebTouchEvent> result;
  for (auto& message : host->GetAndResetDispatchedMessages()) {
    MockWidgetInputHandler::DispatchedEventMessage* event_message =
        message->ToEvent();
    if (!event_message) {
      continue;
    }

    const blink::WebInputEvent& event = event_message->Event()->Event();
    if (blink::WebInputEvent::IsTouchEventType(event.GetType())) {
      result.push_back(static_cast<const blink::WebTouchEvent&>(event));
    }
  }

  return result;
}

ui::GestureEventData MakeTouchscreenGesture(ui::EventType type) {
  ui::GestureEventDetails details(type);
  details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  return ui::GestureEventData(details, /*motion_event_id=*/0,
                              ui::MotionEvent::ToolType::FINGER,
                              ui::EventTimeForNow(), 20, 20, 20, 20,
                              /*touch_point_count=*/2, gfx::RectF(20, 20, 1, 1),
                              /*flags=*/0, /*unique_touch_event_id=*/0);
}

}  // namespace

// Touch events are sent with the gesture detector's slop state, whatever the
// incoming event says.
TEST_F(RenderWidgetHostViewMacTest, TouchMoveBeyondSlopIsMarked) {
  blink::SyntheticWebTouchEvent touch;
  touch.PressPoint(20, 20);
  rwhv_mac_->RouteOrProcessTouchEvent(touch);

  // A move within the slop region, on an event that claims to be beyond it.
  touch.ResetPoints();
  touch.MovePoint(0, 25, 20);
  touch.moved_beyond_slop_region = true;
  rwhv_mac_->RouteOrProcessTouchEvent(touch);

  // A move beyond the slop region, on an event that claims to be within it.
  touch.ResetPoints();
  touch.MovePoint(0, 120, 20);
  touch.moved_beyond_slop_region = false;
  rwhv_mac_->RouteOrProcessTouchEvent(touch);

  std::vector<blink::WebTouchEvent> events =
      TakeDispatchedTouchEvents(host_.get());
  ASSERT_EQ(3u, events.size());
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchStart, events[0].GetType());
  EXPECT_FALSE(events[0].moved_beyond_slop_region);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove, events[1].GetType());
  EXPECT_FALSE(events[1].moved_beyond_slop_region);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove, events[2].GetType());
  EXPECT_TRUE(events[2].moved_beyond_slop_region);
}

class RenderWidgetHostViewMacDirectTouchDisabledTest
    : public RenderWidgetHostViewMacTest {
 public:
  RenderWidgetHostViewMacDirectTouchDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kMacDirectTouchEvents);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// With the feature off, no recognizer is attached and the gesture
// configuration has no touchscreen settings.
TEST_F(RenderWidgetHostViewMacDirectTouchDisabledTest,
       NoRecognizerOrTouchscreenGestureSettings) {
  EXPECT_EQ(nil, FindDirectTouchRecognizer(rwhv_cocoa_));
  EXPECT_FALSE(
      ui::GestureConfiguration::GetInstance()->two_finger_tap_enabled());
}

class RenderWidgetHostViewMacDirectTouchTest
    : public RenderWidgetHostViewMacTest {
 public:
  RenderWidgetHostViewMacDirectTouchTest() {
    feature_list_.InitAndEnableFeature(features::kMacDirectTouchEvents);
  }

  void SetUp() override {
    RenderWidgetHostViewMacTest::SetUp();
    recognizer_ = FindDirectTouchRecognizer(rwhv_cocoa_);
    ASSERT_NE(nil, recognizer_);
    responder_delegate_ = [[TestDirectTouchResponderDelegate alloc] init];
    [rwhv_cocoa_ setResponderDelegate:responder_delegate_];

    // AppKit ignores writes to a recognizer's `state` made outside its own
    // event dispatch. So `state` is mocked to return the last value the
    // recognizer set, and the values set for `state` and `enabled` are
    // recorded.
    recognizer_mock_ = [OCMockObject partialMockForObject:recognizer_];
    [[[recognizer_mock_ stub] andDo:^(NSInvocation* invocation) {
      [invocation setReturnValue:&recognizer_state_];
    }] state];
    [[[[recognizer_mock_ stub] ignoringNonObjectArgs]
        andDo:^(NSInvocation* invocation) {
          [invocation getArgument:&recognizer_state_ atIndex:2];
          recognizer_states_.push_back(recognizer_state_);
        }] setState:NSGestureRecognizerStatePossible];
    [[[[recognizer_mock_ stub] ignoringNonObjectArgs]
        andDo:^(NSInvocation* invocation) {
          BOOL enabled;
          [invocation getArgument:&enabled atIndex:2];
          recognizer_enabled_values_.push_back(enabled);
        }] setEnabled:NO];
  }

  void TearDown() override {
    [recognizer_mock_ stopMocking];
    recognizer_mock_ = nil;
    recognizer_ = nil;
    responder_delegate_ = nil;
    RenderWidgetHostViewMacTest::TearDown();
  }

 protected:
  // Simulates AppKit asking the recognizer's delegate whether the recognizer
  // should receive `touch`.
  BOOL Accept(NSTouch* touch) {
    return [recognizer_.delegate gestureRecognizer:recognizer_
                                shouldReceiveTouch:touch];
  }

  // Mimics AppKit's behavior of asking the recognizer's delegate whether the
  // recognizer should receive each touch in NSTouchPhaseBegan before delivering
  // it.
  void OfferNewTouches(NSSet<NSTouch*>* touches) {
    for (NSTouch* touch in touches) {
      if (touch.phase == NSTouchPhaseBegan) {
        Accept(touch);
      }
    }
  }

  void Begin(NSSet<NSTouch*>* touches) {
    OfferNewTouches(touches);
    [recognizer_ touchesBeganWithEvent:MockDirectTouchEventForView(
                                           touches, rwhv_cocoa_)];
  }

  void Move(NSSet<NSTouch*>* touches) {
    OfferNewTouches(touches);
    [recognizer_ touchesMovedWithEvent:MockDirectTouchEventForView(
                                           touches, rwhv_cocoa_)];
  }

  void End(NSSet<NSTouch*>* touches) {
    OfferNewTouches(touches);
    [recognizer_ touchesEndedWithEvent:MockDirectTouchEventForView(
                                           touches, rwhv_cocoa_)];
  }

  void Cancel(NSSet<NSTouch*>* touches) {
    OfferNewTouches(touches);
    [recognizer_ touchesCancelledWithEvent:MockDirectTouchEventForView(
                                               touches, rwhv_cocoa_)];
  }

  // Starts a one-finger touch and discards the events it dispatched.
  void BeginTouch() {
    Begin([NSSet setWithObject:MakeDirectTouch(@1, NSTouchPhaseBegan)]);
    ASSERT_TRUE([rwhv_cocoa_ hasActiveDirectTouches]);
    TakeDispatchedTouchEvents(host_.get());
  }

  // Resets the recognizer, as AppKit does once a gesture is over.
  void ResetRecognizer() {
    [recognizer_ reset];
    recognizer_state_ = NSGestureRecognizerStatePossible;
    recognizer_states_.clear();
    recognizer_enabled_values_.clear();
  }

  size_t TakeDispatchedTouchCancelCount() {
    return std::ranges::count_if(
        TakeDispatchedTouchEvents(host_.get()),
        [](const blink::WebTouchEvent& e) {
          return e.GetType() == blink::WebInputEvent::Type::kTouchCancel;
        });
  }

  base::AutoReset<bool> ignore_macos_version_ =
      features::IgnoreMacOSVersionForMacDirectTouchEventsForTesting();
  base::test::ScopedFeatureList feature_list_;
  NSGestureRecognizer* __strong recognizer_;
  id __strong recognizer_mock_;
  NSGestureRecognizerState recognizer_state_ = NSGestureRecognizerStatePossible;
  std::vector<NSGestureRecognizerState> recognizer_states_;
  std::vector<bool> recognizer_enabled_values_;
  TestDirectTouchResponderDelegate* __strong responder_delegate_;
};

TEST_F(RenderWidgetHostViewMacDirectTouchTest, UsesTouchscreenGestureSettings) {
  const ui::GestureConfiguration* config =
      ui::GestureConfiguration::GetInstance();
  EXPECT_TRUE(config->two_finger_tap_enabled());
  EXPECT_TRUE(config->fling_touchscreen_tap_suppression_enabled());
  EXPECT_EQ(config->default_radius(), config->min_gesture_bounds_length());
}

TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       PinchRespectsPinchToZoomSetting) {
  auto send_pinch = [&] {
    blink::SyntheticWebTouchEvent touch;
    touch.PressPoint(20, 20);
    rwhv_mac_->RouteOrProcessTouchEvent(touch);
    rwhv_mac_->OnGestureEvent(
        MakeTouchscreenGesture(ui::EventType::kGestureScrollBegin));
    rwhv_mac_->OnGestureEvent(
        MakeTouchscreenGesture(ui::EventType::kGesturePinchBegin));
    rwhv_mac_->OnGestureEvent(
        MakeTouchscreenGesture(ui::EventType::kGesturePinchEnd));
    rwhv_mac_->OnGestureEvent(
        MakeTouchscreenGesture(ui::EventType::kGestureScrollEnd));
    return GetMessageNames(host_->GetAndResetDispatchedMessages());
  };

  EXPECT_THAT(send_pinch(), ::testing::HasSubstr("GesturePinchBegin"));

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      input::switches::kDisablePinch);
  EXPECT_THAT(send_pinch(),
              ::testing::Not(::testing::HasSubstr("GesturePinchBegin")));
}

// Like a click, a touch makes the view first responder, even when the delegate
// keeps the view out of the key view loop.
TEST_F(RenderWidgetHostViewMacDirectTouchTest, TouchMakesViewFirstResponder) {
  responder_delegate_.refusesBecomingKeyView = YES;
  [window_ makeFirstResponder:nil];
  ASSERT_NE(rwhv_cocoa_, window_.firstResponder);

  BeginTouch();
  EXPECT_EQ(rwhv_cocoa_, window_.firstResponder);
}

// The recognizer's state follows the touches the view is tracking.
TEST_F(RenderWidgetHostViewMacDirectTouchTest, RecognizerStateFollowsTouches) {
  Begin([NSSet setWithObject:MakeDirectTouch(@1, NSTouchPhaseBegan)]);
  Begin([NSSet setWithObjects:MakeDirectTouch(@1, NSTouchPhaseStationary),
                              MakeDirectTouch(@2, NSTouchPhaseBegan,
                                              NSMakePoint(60, 60)),
                              nil]);
  Move([NSSet setWithObjects:MakeDirectTouch(@1, NSTouchPhaseMoved,
                                             NSMakePoint(30, 30)),
                             MakeDirectTouch(@2, NSTouchPhaseStationary,
                                             NSMakePoint(60, 60)),
                             nil]);
  End([NSSet setWithObjects:MakeDirectTouch(@1, NSTouchPhaseEnded,
                                            NSMakePoint(30, 30)),
                            MakeDirectTouch(@2, NSTouchPhaseStationary,
                                            NSMakePoint(60, 60)),
                            nil]);
  End([NSSet setWithObject:MakeDirectTouch(@2, NSTouchPhaseEnded,
                                           NSMakePoint(60, 60))]);
  EXPECT_THAT(recognizer_states_,
              ::testing::ElementsAre(NSGestureRecognizerStateBegan,
                                     NSGestureRecognizerStateChanged,
                                     NSGestureRecognizerStateChanged,
                                     NSGestureRecognizerStateChanged,
                                     NSGestureRecognizerStateEnded));
}

// A touch that the view doesn't take fails the recognizer once it lifts.
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       RecognizerFailsForUntrackedTouch) {
  rwhv_cocoa_.hidden = YES;
  Begin([NSSet setWithObject:MakeDirectTouch(@1, NSTouchPhaseBegan)]);
  EXPECT_FALSE([rwhv_cocoa_ hasActiveDirectTouches]);
  End([NSSet setWithObject:MakeDirectTouch(@1, NSTouchPhaseEnded)]);
  EXPECT_THAT(recognizer_states_,
              ::testing::ElementsAre(NSGestureRecognizerStateFailed));
}

// One event where the last finger lifts and a new one lands must not end the
// gesture, even if AppKit reports the end first.
TEST_F(RenderWidgetHostViewMacDirectTouchTest, EndAndBeginInSameEvent) {
  BeginTouch();
  NSSet<NSTouch*>* touches =
      [NSSet setWithObjects:MakeDirectTouch(@1, NSTouchPhaseEnded),
                            MakeDirectTouch(@2, NSTouchPhaseBegan,
                                            NSMakePoint(60, 60)),
                            nil];

  End(touches);
  Begin(touches);
  EXPECT_TRUE([rwhv_cocoa_ hasActiveDirectTouches]);
  EXPECT_THAT(recognizer_states_,
              ::testing::ElementsAre(NSGestureRecognizerStateBegan,
                                     NSGestureRecognizerStateChanged));

  std::vector<blink::WebTouchEvent> events =
      TakeDispatchedTouchEvents(host_.get());
  ASSERT_EQ(2u, events.size());
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchEnd, events[0].GetType());
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchStart, events[1].GetType());
}

// When AppKit cancels the touches, the view sends one touchcancel and doesn't
// cancel the recognizer a second time.
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       RecognizerCancelDispatchesExactlyOneTouchCancel) {
  BeginTouch();
  Cancel([NSSet setWithObject:MakeDirectTouch(@1, NSTouchPhaseCancelled)]);
  EXPECT_FALSE([rwhv_cocoa_ hasActiveDirectTouches]);
  EXPECT_EQ(1u, TakeDispatchedTouchCancelCount());
  EXPECT_EQ(NSGestureRecognizerStateCancelled, recognizer_state_);
  EXPECT_TRUE(recognizer_enabled_values_.empty());
}

// AppKit sends no more updates for touches that began before a reset, so a
// reset cancels any that are still tracked.
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       RecognizerResetCancelsActiveTouches) {
  BeginTouch();
  [recognizer_ reset];
  EXPECT_FALSE([rwhv_cocoa_ hasActiveDirectTouches]);
  EXPECT_EQ(1u, TakeDispatchedTouchCancelCount());
  EXPECT_TRUE(recognizer_enabled_values_.empty());
}

TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       ExternalInterruptionsCancelActiveTouches) {
  // Checks that the touch from BeginTouch() was cancelled, for the renderer
  // and for the recognizer, then gets the recognizer ready for the next touch.
  auto expect_cancelled = [&](const char* interruption) {
    SCOPED_TRACE(interruption);
    EXPECT_FALSE([rwhv_cocoa_ hasActiveDirectTouches]);
    EXPECT_EQ(1u, TakeDispatchedTouchCancelCount());
    EXPECT_THAT(recognizer_enabled_values_,
                ::testing::ElementsAre(false, true));
    ResetRecognizer();
  };

  BeginTouch();
  [rwhv_cocoa_ setShowingContextMenu:YES];
  expect_cancelled("showing a native context menu");
  [rwhv_cocoa_ setShowingContextMenu:NO];

  BeginTouch();
  rwhv_cocoa_.hidden = YES;
  expect_cancelled("hiding the view");
  rwhv_cocoa_.hidden = NO;

  BeginTouch();
  [rwhv_cocoa_
      windowDidResignKey:
          [NSNotification notificationWithName:NSWindowDidResignKeyNotification
                                        object:window_]];
  expect_cancelled("the window resigning key");

  BeginTouch();
  [rwhv_cocoa_ removeFromSuperview];
  expect_cancelled("removing the view from its window");
  [window_.contentView addSubview:rwhv_cocoa_];

  BeginTouch();
  rwhv_mac_->OnNewViewDidNavigatePostCommit();
  expect_cancelled("a navigation");
}

// Touchscreen scroll ACKs and overscroll reach the responder delegate, which
// uses them for history swiping.
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       TouchscreenScrollAcksForwardedToResponderDelegate) {
  blink::WebGestureEvent touchscreen_update(
      blink::WebInputEvent::Type::kGestureScrollUpdate,
      blink::WebInputEvent::kNoModifiers, ui::EventTimeForNow(),
      blink::WebGestureDevice::kTouchscreen);
  rwhv_mac_->GestureEventAck(
      touchscreen_update,
      blink::mojom::InputEventResultSource::kCompositorThread,
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(1, responder_delegate_.handledGestureScrollCount);

  ui::DidOverscrollParams overscroll;
  overscroll.source_device = blink::WebGestureDevice::kTouchscreen;
  rwhv_mac_->DidOverscroll(overscroll);
  EXPECT_EQ(1, responder_delegate_.handledOverscrollCount);
}

// While the responder delegate handles a touchscreen scroll itself, the
// scroll's updates are kept from the renderer but still reported to the
// delegate.
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       ScrollHandledByResponderDelegateIsKeptFromRenderer) {
  blink::WebGestureEvent update(
      blink::WebInputEvent::Type::kGestureScrollUpdate,
      blink::WebInputEvent::kNoModifiers, ui::EventTimeForNow(),
      blink::WebGestureDevice::kTouchscreen);
  update.data.scroll_update.delta_x = 30;
  // Sends `update` and returns the names of the events that were dispatched to
  // the renderer.
  auto send_scroll_update = [&] {
    host_->ForwardGestureEvent(update);
    return GetMessageNames(host_->GetAndResetDispatchedMessages());
  };

  blink::SyntheticWebTouchEvent touch;
  touch.PressPoint(20, 20);
  rwhv_mac_->RouteOrProcessTouchEvent(touch);
  rwhv_mac_->OnGestureEvent(
      MakeTouchscreenGesture(ui::EventType::kGestureScrollBegin));
  host_->GetAndResetDispatchedMessages();

  responder_delegate_.handlingTouchscreenScroll = YES;
  const int handled_count = responder_delegate_.handledGestureScrollCount;
  EXPECT_THAT(send_scroll_update(),
              ::testing::Not(::testing::HasSubstr("GestureScrollUpdate")));
  EXPECT_EQ(handled_count + 1, responder_delegate_.handledGestureScrollCount);
  // The update has no consumer, rather than being consumed, so that a fling's
  // updates stop the fling.
  EXPECT_EQ(blink::mojom::InputEventResultState::kNoConsumerExists,
            rwhv_mac_->FilterInputEvent(update));

  responder_delegate_.handlingTouchscreenScroll = NO;
  EXPECT_THAT(send_scroll_update(),
              ::testing::HasSubstr("GestureScrollUpdate"));
}

// ResetGestureDetection() sends a touchcancel for a touch the NSView isn't
// tracking, as with an out-of-process NSView.
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       ResetGestureDetectionCancelsActiveTouchSynchronously) {
  blink::SyntheticWebTouchEvent touch;
  touch.PressPoint(20, 20);
  rwhv_mac_->RouteOrProcessTouchEvent(touch);
  ASSERT_EQ(1u, TakeDispatchedTouchEvents(host_.get()).size());
  ASSERT_FALSE([rwhv_cocoa_ hasActiveDirectTouches]);

  rwhv_mac_->ResetGestureDetection();
  EXPECT_EQ(1u, TakeDispatchedTouchCancelCount());
}

// Verifies that RenderWidgetHostViewCocoa does not forward a touch to the
// renderer if its gesture recognizer declined the touch in
// -gestureRecognizer:shouldReceiveTouch:, even though
// -[NSEvent touchesMatchingPhase:inView:] still returns it.
TEST_F(RenderWidgetHostViewMacDirectTouchTest, DeclinedTouchIsNotForwarded) {
  FakeRWHVMDirectTouch* accepted = MakeDirectTouch(@1, NSTouchPhaseBegan);
  ASSERT_TRUE(Accept(accepted));
  // Skip Accept() for this touch to simulate the recognizer declining it.
  FakeRWHVMDirectTouch* declined =
      MakeDirectTouch(@2, NSTouchPhaseBegan, NSMakePoint(60, 60));
  [recognizer_
      touchesBeganWithEvent:MockDirectTouchEventForView(
                                [NSSet setWithObjects:accepted, declined, nil],
                                rwhv_cocoa_)];

  std::vector<blink::WebTouchEvent> events =
      TakeDispatchedTouchEvents(host_.get());
  ASSERT_EQ(1u, events.size());
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchStart, events[0].GetType());
  EXPECT_EQ(1u, events[0].touches_length);
}

// Verifies that RenderWidgetHostViewCocoa does not send a touch to the renderer
// while its window wants to treat the touch as a mouse click (e.g., if the
// window has an open menu or a child modal window blocking the web content).
TEST_F(RenderWidgetHostViewMacDirectTouchTest,
       DeclinesTouchWhenWindowWantsMouseEmulation) {
  TestMouseEmulationWindow* window = [[TestMouseEmulationWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];
  window.releasedWhenClosed = NO;
  [window.contentView addSubview:rwhv_cocoa_];

  window.wantsMouseEmulation = YES;
  Begin([NSSet setWithObject:MakeDirectTouch(@1, NSTouchPhaseBegan)]);
  EXPECT_FALSE([rwhv_cocoa_ hasActiveDirectTouches]);
  EXPECT_TRUE(TakeDispatchedTouchEvents(host_.get()).empty());

  window.wantsMouseEmulation = NO;
  Begin([NSSet setWithObject:MakeDirectTouch(@2, NSTouchPhaseBegan)]);
  EXPECT_TRUE([rwhv_cocoa_ hasActiveDirectTouches]);
  EXPECT_EQ(1u, TakeDispatchedTouchEvents(host_.get()).size());

  [window_.contentView addSubview:rwhv_cocoa_];
  [window close];
}

}  // namespace content
