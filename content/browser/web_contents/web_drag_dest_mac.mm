// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "content/browser/web_contents/web_drag_dest_mac.h"

#include <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#include <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <optional>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/sys_string_conversions.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_contents/web_contents_view_drag_security_info.h"
#include "content/common/web_contents_ns_view_bridge.mojom.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/browser/web_drag_dest_delegate.h"
#include "content/public/common/drop_data.h"
#include "net/base/filename_util.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_util_mac.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/gfx/geometry/point.h"

using blink::DragOperationsMask;
using content::DropData;
using content::OpenURLParams;
using content::Referrer;
using content::WebContentsImpl;
using remote_cocoa::mojom::DraggingInfo;

namespace content {

DropContext::DropContext(const DropData drop_data,
                         const gfx::PointF client_pt,
                         const gfx::PointF screen_pt,
                         int modifier_flags,
                         base::WeakPtr<RenderWidgetHostImpl> target_rwh)
    : drop_data(drop_data),
      client_pt(client_pt),
      screen_pt(screen_pt),
      modifier_flags(modifier_flags),
      target_rwh(target_rwh) {}

DropContext::DropContext(const DropContext& other) = default;
DropContext::DropContext(DropContext&& other) = default;

DropContext::~DropContext() = default;

}  // namespace content

namespace {

int GetModifierFlags() {
  int modifier_state = 0;
  UInt32 current_modifiers = GetCurrentKeyModifiers();
  if (current_modifiers & ::shiftKey) {
    modifier_state |= blink::WebInputEvent::kShiftKey;
  }
  if (current_modifiers & ::controlKey) {
    modifier_state |= blink::WebInputEvent::kControlKey;
  }
  if (current_modifiers & ::optionKey) {
    modifier_state |= blink::WebInputEvent::kAltKey;
  }
  if (current_modifiers & ::cmdKey) {
    modifier_state |= blink::WebInputEvent::kMetaKey;
  }

  // The return value of 1 << 0 corresponds to the left mouse button,
  // 1 << 1 corresponds to the right mouse button,
  // 1 << n, n >= 2 correspond to other mouse buttons.
  NSUInteger pressed_buttons = NSEvent.pressedMouseButtons;

  if (pressed_buttons & (1 << 0)) {
    modifier_state |= blink::WebInputEvent::kLeftButtonDown;
  }
  if (pressed_buttons & (1 << 1)) {
    modifier_state |= blink::WebInputEvent::kRightButtonDown;
  }
  if (pressed_buttons & (1 << 2)) {
    modifier_state |= blink::WebInputEvent::kMiddleButtonDown;
  }

  return modifier_state;
}

void OnWebContentsViewDelegatePerformingDropComplete(
    WebDragDest* drag_dest,
    const content::DropContext context,
    std::optional<content::DropData> drop_data) {
  // This is an async callback. Make sure RWH is still valid.
  if (!context.target_rwh) {
    [drag_dest cleanupDragState];
    return;
  }

  [drag_dest finishDropWithData:drop_data context:context];
}

}  // namespace

@implementation WebDragDest {
  // Our associated WebContentsImpl. Weak reference.
  raw_ptr<content::WebContentsImpl, DanglingUntriaged> _webContents;

  // Delegate; weak.
  raw_ptr<content::WebDragDestDelegate, DanglingUntriaged> _delegate;

  // Tracks the current RenderWidgetHost we're dragging over.
  base::WeakPtr<content::RenderWidgetHostImpl> _currentRWHForDrag;

  // Keep track of the render view host we're dragging over.  If it changes
  // during a drag, we need to re-send the DragEnter message.
  RenderViewHostIdentifier _currentRVH;

  // Holds the security info for the current drag.
  content::WebContentsViewDragSecurityInfo _dragSecurityInfo;

  // The unfiltered data for the current drag, or nullptr if none is in
  // progress.
  std::unique_ptr<content::DropData> _dropDataUnfiltered;

  // The data for the current drag, filtered by |currentRWHForDrag_|.
  std::unique_ptr<content::DropData> _dropDataFiltered;

  // True if the drag has been canceled.
  bool _canceled;

  // True for as long as `OnPerformingDrop` is pending, false otherwise.
  // This is used to properly order "dragend" after "drop" if the drop operation
  // is delayed by that callback being delayed.
  bool _dropInProgress;

  // Used to store closures passed in `endDrag`. This is called by
  // `completeDropAsync` after the "drop" event has fired.
  base::ScopedClosureRunner _endDragRunner;

  // Store DraggingInfo for async callbacks.
  std::unique_ptr<remote_cocoa::mojom::DraggingInfo> _pendingDragEnteredInfo;
  std::unique_ptr<remote_cocoa::mojom::DraggingInfo> _pendingDragUpdatedInfo;
  std::unique_ptr<remote_cocoa::mojom::DraggingInfo> _pendingDropInfo;

  // Sequence numbers to track validity of async callbacks.
  // Using uint64_t to avoid overflow in realistic usage.
  uint64_t _dragEnteredSequenceNumber;
  uint64_t _dragUpdatedSequenceNumber;
  uint64_t _dropSequenceNumber;

  // Store webContentsViewDelegate for async drop
  raw_ptr<content::WebContentsViewDelegate> _pendingDropDelegate;
}

// |contents| is the WebContentsImpl representing this tab, used to communicate
// drag&drop messages to WebCore and handle navigation on a successful drop
// (if necessary).
- (id)initWithWebContentsImpl:(WebContentsImpl*)contents {
  if ((self = [super init])) {
    _webContents = contents;
    _canceled = false;
    _dragEnteredSequenceNumber = 0;
    _dragUpdatedSequenceNumber = 0;
    _dropSequenceNumber = 0;
  }
  return self;
}

- (DropData*)currentDropData {
  return _dropDataFiltered.get();
}

- (void)setDragDelegate:(content::WebDragDestDelegate*)delegate {
  _delegate = delegate;
}

// Helper method to cleanup drag state consistently across error paths.
// This ensures all state is properly reset when a drag operation fails or
// needs to abort, preventing state leaks and inconsistencies.
- (void)cleanupDragState {
  _currentRWHForDrag.reset();

  _dropDataUnfiltered.reset();
  _dropDataFiltered.reset();
  _pendingDragEnteredInfo.reset();
  _pendingDragUpdatedInfo.reset();
  _pendingDropInfo.reset();
  _pendingDropDelegate = nullptr;
  _dropInProgress = false;
  _canceled = false;

  // Invalidate pending async callbacks by incrementing sequence numbers.
  ++_dragEnteredSequenceNumber;
  ++_dragUpdatedSequenceNumber;
  ++_dropSequenceNumber;

  // Release any pending endDrag closure without running it.
  // This is an abort/error path - we don't want to fire dragend events.
  std::ignore = _endDragRunner.Release();
}

// Call to set whether or not we should allow the drop. Takes effect the
// next time |-draggingUpdated:| is called.
- (void)setCurrentOperation:(ui::mojom::DragOperation)operation
     documentIsHandlingDrag:(bool)documentIsHandlingDrag {
  if (_dropDataUnfiltered) {
    _dropDataUnfiltered->operation = operation;
    _dropDataUnfiltered->document_is_handling_drag = documentIsHandlingDrag;
  }
  if (_dropDataFiltered) {
    _dropDataFiltered->operation = operation;
    _dropDataFiltered->document_is_handling_drag = documentIsHandlingDrag;
  }
}

// Messages to send during the tracking of a drag, usually upon receiving
// calls from the view system. Communicates the drag messages to WebCore.

- (void)setDropData:(const DropData&)dropData {
  _dropDataUnfiltered = std::make_unique<DropData>(dropData);
}

- (NSDragOperation)draggingEntered:(const DraggingInfo*)info {
  if (_webContents->ShouldIgnoreInputEvents()) {
    return NSDragOperationNone;
  }

  _canceled = false;

  // Save off the RVH so we can tell if it changes during a drag. If it does,
  // we need to send a new enter message in draggingUpdated:.
  _currentRVH = _webContents->GetRenderViewHost();

  if (!_webContents->GetRenderWidgetHostView()) {
    // TODO(ekaramad, paulmeyer): Find a better way than toggling |canceled_|.
    // This could happen when the renderer process for the top-level RWH crashes
    // (see https://crbug.com/41289250).
    _canceled = true;
    return NSDragOperationNone;
  }

  // Initiate async hit test (callback will handle actual drag enter).
  // Store DraggingInfo copy for the async callback.
  _pendingDragEnteredInfo =
      std::make_unique<remote_cocoa::mojom::DraggingInfo>(*info);
  // Increment sequence number to track this specific operation.
  uint64_t currentSequenceNumber = ++_dragEnteredSequenceNumber;

  __weak WebDragDest* weakSelf = self;
  auto callback = base::BindOnce(
      [](WebDragDest* __weak weakDragDest, uint64_t sequenceNumber,
         base::WeakPtr<content::RenderWidgetHostViewBase> target,
         std::optional<gfx::PointF> transformedPoint) {
        WebDragDest* drag_dest = weakDragDest;
        if (drag_dest && transformedPoint.has_value()) {
          [drag_dest dragEnterHitTestDidCompleteForView:target
                                       transformedPoint:transformedPoint.value()
                                         sequenceNumber:sequenceNumber];
        }
      },
      weakSelf, currentSequenceNumber);

  _webContents->GetRenderWidgetHostAtPointAsynchronously(
      static_cast<content::RenderWidgetHostViewBase*>(
          _webContents->GetRenderWidgetHostView()),
      info->location_in_view, std::move(callback));

  // AppKit needs a synchronous answer. Guessing copy can flash a plus badge
  // as a drag starts over its own page. Wait for the renderer in that case,
  // keeping the optimistic response for incoming and copy-only drags.
  const auto operation =
      [self didInitiateDrag] && info->operation_mask != NSDragOperationCopy
          ? ui::mojom::DragOperation::kNone
          : ui::mojom::DragOperation::kCopy;
  if (_dropDataUnfiltered) {
    _dropDataUnfiltered->operation = operation;
    _dropDataUnfiltered->document_is_handling_drag = true;
  }

  return static_cast<NSDragOperation>(operation);
}

- (void)dragEnterHitTestDidCompleteForView:
            (base::WeakPtr<content::RenderWidgetHostViewBase>)targetView
                          transformedPoint:(const gfx::PointF&)transformedPoint
                            sequenceNumber:(uint64_t)sequenceNumber {
  // Check if this callback is still valid - drag may have exited already.
  // Compare sequence number instead of pointer to avoid dangling pointer
  // issues.
  if (!_pendingDragEnteredInfo ||
      sequenceNumber != _dragEnteredSequenceNumber) {
    return;
  }

  // Safe to access _pendingDragEnteredInfo now that sequence is validated.
  const remote_cocoa::mojom::DraggingInfo* info = _pendingDragEnteredInfo.get();

  if (!targetView) {
    // Clean up state on invalid target.
    [self cleanupDragState];
    return;
  }

  auto* viewBase = targetView.get();
  auto* rwh = viewBase->GetRenderWidgetHost();
  if (!rwh) {
    [self cleanupDragState];
    return;
  }
  content::RenderWidgetHostImpl* targetRWH =
      content::RenderWidgetHostImpl::From(rwh);

  if (!_dragSecurityInfo.IsValidDragTarget(targetRWH)) {
    // Clean up state on invalid security.
    [self cleanupDragState];
    return;
  }

  // Filter |dropDataUnfiltered_| by targetRWH to populate |dropDataFiltered_|.
  CHECK(_dropDataUnfiltered, base::NotFatalUntil::M158);
  std::unique_ptr<DropData> dropData =
      std::make_unique<DropData>(*_dropDataUnfiltered);
  _currentRWHForDrag = targetRWH->GetWeakPtr();
  _currentRWHForDrag->FilterDropData(dropData.get());
  if (!_dragSecurityInfo.IsImageAccessibleFromFrame()) {
    dropData->file_contents.resize(0);
  }

  NSDragOperation mask = info->operation_mask;

  // Give the delegate an opportunity to cancel the drag.
  if (auto* delegate = _webContents->GetDelegate()) {
    _canceled = !delegate->CanDragEnter(_webContents, *dropData,
                                        static_cast<DragOperationsMask>(mask));
  }

  if (_canceled) {
    return;
  }

  if (_delegate) {
    _delegate->DragInitialize(_webContents);
    _delegate->OnDragEnter();
  }

  _dropDataFiltered.swap(dropData);

  _currentRWHForDrag->DragTargetDragEnter(
      *_dropDataFiltered, transformedPoint, info->location_in_screen,
      static_cast<DragOperationsMask>(mask), GetModifierFlags(),
      base::DoNothing());
}

- (void)draggingExited {
  if (_webContents->ShouldIgnoreInputEvents()) {
    return;
  }

  _webContents->PreHandleDragExit();

  // Invalidate all pending async callbacks by incrementing sequence numbers.
  // This prevents stale callbacks from executing after the drag has exited.
  // We increment instead of resetting to 0 to avoid collisions if a new drag
  // starts immediately (e.g., rapid enter/exit/enter would otherwise have
  // matching sequence numbers).
  ++_dragEnteredSequenceNumber;
  ++_dragUpdatedSequenceNumber;
  ++_dropSequenceNumber;

  // Clear pending drag info to prevent callbacks from accessing stale data.
  _pendingDragEnteredInfo.reset();
  _pendingDragUpdatedInfo.reset();

  if (!_dropDataFiltered || !_dropDataUnfiltered) {
    return;
  }

  CHECK(_currentRVH, base::NotFatalUntil::M158);
  if (_currentRVH != _webContents->GetRenderViewHost()) {
    return;
  }

  if (_canceled) {
    return;
  }

  if (_delegate) {
    _delegate->OnDragLeave();
  }

  if (_currentRWHForDrag) {
    _currentRWHForDrag->DragTargetDragLeave(gfx::PointF(), gfx::PointF());
    _currentRWHForDrag.reset();
  }
  _dropDataUnfiltered.reset();
  _dropDataFiltered.reset();
}

- (NSDragOperation)draggingUpdated:(const DraggingInfo*)info {
  if (_webContents->ShouldIgnoreInputEvents()) {
    return NSDragOperationNone;
  }

  if (_canceled) {
    // TODO(ekaramad,paulmeyer): We probably shouldn't be checking for
    // |canceled_| twice in this method.
    return NSDragOperationNone;
  }

  if (_dropDataUnfiltered) {
    _webContents->PreHandleDragUpdate(*_dropDataUnfiltered,
                                      info->location_in_view);
  }

  if (!_dropDataFiltered || !_dropDataUnfiltered) {
    return NSDragOperationNone;
  }

  // Initiate async hit test (callback will handle target updates).
  // Store DraggingInfo copy for the async callback.
  _pendingDragUpdatedInfo =
      std::make_unique<remote_cocoa::mojom::DraggingInfo>(*info);
  // Increment sequence number to track this specific operation.
  uint64_t currentSequenceNumber = ++_dragUpdatedSequenceNumber;

  __weak WebDragDest* weakSelf = self;
  auto callback = base::BindOnce(
      [](WebDragDest* __weak weakDragDest, uint64_t sequenceNumber,
         base::WeakPtr<content::RenderWidgetHostViewBase> target,
         std::optional<gfx::PointF> transformedPoint) {
        WebDragDest* drag_dest = weakDragDest;
        if (drag_dest && transformedPoint.has_value()) {
          [drag_dest
              dragUpdateHitTestDidCompleteForView:target
                                 transformedPoint:transformedPoint.value()
                                   sequenceNumber:sequenceNumber];
        }
      },
      weakSelf, currentSequenceNumber);

  _webContents->GetRenderWidgetHostAtPointAsynchronously(
      static_cast<content::RenderWidgetHostViewBase*>(
          _webContents->GetRenderWidgetHostView()),
      info->location_in_view, std::move(callback));

  // Return optimistic operation immediately for Mac's synchronous protocol.
  // The async callback will send the actual DragTargetDragOver to renderer.
  return static_cast<NSDragOperation>(_dropDataUnfiltered->operation);
}

- (void)dragUpdateHitTestDidCompleteForView:
            (base::WeakPtr<content::RenderWidgetHostViewBase>)targetView
                           transformedPoint:(const gfx::PointF&)transformedPoint
                             sequenceNumber:(uint64_t)sequenceNumber {
  // Check if this callback is still valid - drag may have exited already.
  // Compare sequence number instead of pointer to avoid dangling pointer
  // issues.
  if (!_pendingDragUpdatedInfo ||
      sequenceNumber != _dragUpdatedSequenceNumber) {
    return;
  }

  // Safe to access _pendingDragUpdatedInfo now that sequence is validated.
  const remote_cocoa::mojom::DraggingInfo* info = _pendingDragUpdatedInfo.get();

  if (!targetView) {
    // Clean up state on invalid target.
    [self cleanupDragState];
    return;
  }

  auto* viewBase = targetView.get();
  auto* rwh = viewBase->GetRenderWidgetHost();
  if (!rwh) {
    [self cleanupDragState];
    return;
  }
  content::RenderWidgetHostImpl* targetRWH =
      content::RenderWidgetHostImpl::From(rwh);

  if (!_dragSecurityInfo.IsValidDragTarget(targetRWH)) {
    return;
  }

  // TODO(paulmeyer): The dragging delegates may now by invoked multiple times
  // per drag, even without the drag ever leaving the window.
  if (targetRWH != _currentRWHForDrag.get()) {
    if (_currentRWHForDrag) {
      gfx::PointF transformedLeavePoint = info->location_in_view;
      gfx::PointF transformedScreenPoint = info->location_in_screen;
      content::RenderWidgetHostViewBase* rootView =
          static_cast<content::RenderWidgetHostViewBase*>(
              _webContents->GetRenderWidgetHostView());
      content::RenderWidgetHostViewBase* currentDragView =
          static_cast<content::RenderWidgetHostViewBase*>(
              _currentRWHForDrag->GetView());
      if (rootView && currentDragView) {
        rootView->TransformPointToCoordSpaceForView(
            transformedLeavePoint, currentDragView, &transformedLeavePoint);
        rootView->TransformPointToCoordSpaceForView(
            transformedScreenPoint, currentDragView, &transformedScreenPoint);
      }
      _currentRWHForDrag->DragTargetDragLeave(transformedLeavePoint,
                                              transformedScreenPoint);
    }

    // Re-enter with new target only if drag state is still valid.
    // If draggingExited was called, _dropDataUnfiltered will be null and
    // dragEnterHitTestDidComplete expects it to exist.
    if (!_dropDataUnfiltered) {
      return;
    }

    // Re-enter with new target. Set up _pendingDragEnteredInfo so that
    // dragEnterHitTestDidCompleteForView can validate and access it.
    _pendingDragEnteredInfo =
        std::make_unique<remote_cocoa::mojom::DraggingInfo>(
            *_pendingDragUpdatedInfo);
    [self dragEnterHitTestDidCompleteForView:targetView
                            transformedPoint:transformedPoint
                              sequenceNumber:++_dragEnteredSequenceNumber];
    // Continue to send DragOver to the new target after re-entry.
  }

  if (!_dropDataFiltered) {
    return;
  }

  if (_canceled) {
    return;
  }

  // Send drag over to renderer.
  NSDragOperation mask = info->operation_mask;
  targetRWH->DragTargetDragOver(transformedPoint, info->location_in_screen,
                                static_cast<DragOperationsMask>(mask),
                                GetModifierFlags(), base::DoNothing());

  if (_delegate) {
    _delegate->OnDragOver();
  }
}

- (BOOL)performDragOperation:(const DraggingInfo*)info
    withWebContentsViewDelegate:
        (content::WebContentsViewDelegate*)webContentsViewDelegate {
  if (_webContents->ShouldIgnoreInputEvents()) {
    return NO;
  }

  // Store drop info and delegate for async callback.
  _pendingDropInfo = std::make_unique<DraggingInfo>(*info);
  _pendingDropDelegate = webContentsViewDelegate;
  // Increment sequence number to track this specific operation.
  uint64_t currentSequenceNumber = ++_dropSequenceNumber;

  // Set drop in progress to prevent endDrag from clearing state.
  _dropInProgress = true;

  // Create callback for async hit test.
  __weak WebDragDest* weakSelf = self;
  auto callback = base::BindOnce(
      [](WebDragDest* __weak weakDragDest, uint64_t sequenceNumber,
         base::WeakPtr<content::RenderWidgetHostViewBase> target,
         std::optional<gfx::PointF> transformedPoint) {
        WebDragDest* drag_dest = weakDragDest;
        if (drag_dest && transformedPoint.has_value()) {
          [drag_dest dropHitTestDidCompleteForView:target
                                  transformedPoint:transformedPoint.value()
                                    sequenceNumber:sequenceNumber];
        }
      },
      weakSelf, currentSequenceNumber);

  // Trigger async hit test.
  _webContents->GetRenderWidgetHostAtPointAsynchronously(
      static_cast<content::RenderWidgetHostViewBase*>(
          _webContents->GetRenderWidgetHostView()),
      info->location_in_view, std::move(callback));

  // Return YES to indicate we're handling the drop (async).
  return YES;
}

- (void)dropHitTestDidCompleteForView:
            (base::WeakPtr<content::RenderWidgetHostViewBase>)targetView
                     transformedPoint:(const gfx::PointF&)transformedPoint
                       sequenceNumber:(uint64_t)sequenceNumber {
  // Check if this callback is still valid - drag may have been canceled.
  // Compare sequence number instead of pointer to avoid dangling pointer
  // issues.
  if (!_pendingDropInfo || sequenceNumber != _dropSequenceNumber) {
    // Reset flag if stale - the real drop may have already happened or been
    // canceled.
    _dropInProgress = false;
    base::ScopedClosureRunner endDragRunner(std::move(_endDragRunner));
    return;
  }

  // Safe to access _pendingDropInfo now that sequence is validated.
  const remote_cocoa::mojom::DraggingInfo* info = _pendingDropInfo.get();

  if (!targetView) {
    [self cleanupDragState];
    return;
  }

  auto* viewBase = targetView.get();
  auto* rwh = viewBase->GetRenderWidgetHost();
  if (!rwh) {
    [self cleanupDragState];
    return;
  }
  content::RenderWidgetHostImpl* targetRWH =
      content::RenderWidgetHostImpl::From(rwh);

  if (!_dragSecurityInfo.IsValidDragTarget(targetRWH)) {
    // Clean up and reset drop state using consistent helper method.
    [self cleanupDragState];
    return;
  }

  // If target changed since last update, send leave to old and enter to new.
  if (targetRWH != _currentRWHForDrag.get()) {
    if (_currentRWHForDrag) {
      _currentRWHForDrag->DragTargetDragLeave(transformedPoint,
                                              info->location_in_screen);
    }

    // Re-enter with new target. Set up state for
    // dragEnterHitTestDidCompleteForView. Copy drop info to drag entered info
    // so the method can validate it.
    if (_dropDataUnfiltered) {
      _pendingDragEnteredInfo =
          std::make_unique<remote_cocoa::mojom::DraggingInfo>(
              *_pendingDropInfo);
      [self dragEnterHitTestDidCompleteForView:targetView
                              transformedPoint:transformedPoint
                                sequenceNumber:++_dragEnteredSequenceNumber];
    } else {
      // External drag without drop data - just update current target.
      _currentRWHForDrag = targetRWH->GetWeakPtr();
    }
  }

  _currentRVH = nullptr;
  _webContents->Focus();

  content::WebContentsViewDelegate* webContentsViewDelegate =
      _pendingDropDelegate;
  _pendingDropDelegate = nullptr;

  // If we don't have filtered data yet but have unfiltered data,
  // filter it now synchronously. This can happen if the async callbacks
  // from draggingEntered/draggingUpdated haven't completed yet.
  if (!_dropDataFiltered && _dropDataUnfiltered && targetRWH) {
    std::unique_ptr<DropData> dropData =
        std::make_unique<DropData>(*_dropDataUnfiltered);
    targetRWH->FilterDropData(dropData.get());
    if (!_dragSecurityInfo.IsImageAccessibleFromFrame()) {
      dropData->file_contents.resize(0);
    }
    _dropDataFiltered.swap(dropData);
  }

  if (webContentsViewDelegate) {
    // Need drop data for delegate callback.
    if (!_dropDataFiltered) {
      _dropInProgress = false;
      base::ScopedClosureRunner end_drag_runner(std::move(_endDragRunner));
      return;
    }
    content::DropContext context(/*drop_data=*/*_dropDataFiltered,
                                 /*client_pt=*/transformedPoint,
                                 /*screen_pt=*/info->location_in_screen,
                                 /*modifier_flags=*/GetModifierFlags(),
                                 /*target_rwh=*/targetRWH->GetWeakPtr());
    content::DropData dropData = context.drop_data;
    // _dropInProgress already set in performDragOperation.
    webContentsViewDelegate->OnPerformingDrop(
        std::move(dropData),
        base::BindOnce(&OnWebContentsViewDelegatePerformingDropComplete, self,
                       std::move(context)));
  } else {
    // No delegate - drop completes synchronously.
    _dropInProgress = false;
    base::ScopedClosureRunner endDragRunner(std::move(_endDragRunner));

    if (_delegate) {
      _delegate->OnDrop();
    }
    // For drops with data, send to renderer.
    if (_dropDataFiltered) {
      targetRWH->DragTargetDrop(*_dropDataFiltered, transformedPoint,
                                info->location_in_screen, GetModifierFlags(),
                                base::DoNothing());
    }
  }

  _dropDataUnfiltered.reset();
  _dropDataFiltered.reset();
  _pendingDropInfo.reset();
}

- (void)finishDropWithData:(std::optional<content::DropData>)dropData
                   context:(const content::DropContext)context {
  _dropInProgress = false;
  base::ScopedClosureRunner endDragRunner(std::move(_endDragRunner));

  if (dropData.has_value()) {
    if (_delegate) {
      _delegate->OnDrop();
    }
    context.target_rwh->DragTargetDrop(
        dropData.value(), context.client_pt, context.screen_pt,
        context.modifier_flags, base::DoNothing());
  } else {
    if (_delegate) {
      _delegate->OnDragLeave();
    }
    context.target_rwh->DragTargetDragLeave(gfx::PointF(), gfx::PointF());
  }
}

- (bool)didInitiateDrag {
  return _dragSecurityInfo.did_initiate();
}

- (void)initiateDragWithSecurityInfo:
    (const content::WebContentsViewDragSecurityInfo&)securityInfo {
  _dragSecurityInfo = securityInfo;
}

- (void)endDrag:(base::OnceClosure)closure {
  _dragSecurityInfo.OnDragEnded();

  // Invalidate pending enter/update async callbacks by incrementing sequences.
  // This prevents stale callbacks from executing after drag ends.
  ++_dragEnteredSequenceNumber;
  ++_dragUpdatedSequenceNumber;

  // Clear pending drag info (entered/updated callbacks).
  // These are no longer needed after drag ends.
  _pendingDragEnteredInfo.reset();
  _pendingDragUpdatedInfo.reset();

  // Only clear drop state if no drop is in progress.
  // If drop is in progress, dropHitTestDidComplete needs these and will clear
  // them.
  if (!_dropInProgress) {
    _dropDataUnfiltered.reset();
    _dropDataFiltered.reset();
    _pendingDropInfo.reset();
    _pendingDropDelegate = nullptr;
  }

  if (_dropInProgress) {
    _endDragRunner.ReplaceClosure(std::move(closure));
  } else {
    std::move(closure).Run();
  }
}

- (bool)dropInProgressForTesting {
  return _dropInProgress;
}

- (void)setDropInProgressForTesting {
  _dropInProgress = true;
}

- (bool)isDragCanceledForTesting {
  return _canceled || !_pendingDragEnteredInfo;
}

@end

namespace content {

DropData PopulateDropDataFromPasteboard(NSPasteboard* pboard) {
  CHECK(pboard, base::NotFatalUntil::M158);
  DropData drop_data;

  // https://crbug.com/40050499#comment22
  NSArray* types = pboard.types;

  drop_data.did_originate_from_renderer =
      [types containsObject:ui::kUTTypeChromiumRendererInitiatedDrag];
  drop_data.is_from_privileged =
      [types containsObject:ui::kUTTypeChromiumPrivilegedInitiatedDrag];
  if ([types containsObject:ui::kUTTypeChromiumDragId]) {
    NSString* drag_id_str = [pboard stringForType:ui::kUTTypeChromiumDragId];
    if (drag_id_str) {
      drop_data.drag_id = base::UnguessableToken::DeserializeFromString(
          base::SysNSStringToUTF8(drag_id_str));
    }
  }

  // Get URL if possible. To avoid exposing file system paths to web content,
  // filenames in the drag are not converted to file URLs.
  NSArray<URLAndTitle*>* urls_and_titles =
      ui::clipboard_util::URLsAndTitlesFromPasteboard(pboard,
                                                      /*include_files=*/false);
  for (URLAndTitle* url_and_title in urls_and_titles) {
    drop_data.url_infos.push_back(
        ui::ClipboardUrlInfo{GURL(base::SysNSStringToUTF8(url_and_title.URL)),
                             base::SysNSStringToUTF16(url_and_title.title)});
  }

  // Get plain text.
  if ([types containsObject:NSPasteboardTypeString]) {
    drop_data.text =
        base::SysNSStringToUTF16([pboard stringForType:NSPasteboardTypeString]);
  }

  // Get HTML. If there's no HTML, try RTF.
  if ([types containsObject:NSPasteboardTypeHTML]) {
    NSString* html = [pboard stringForType:NSPasteboardTypeHTML];
    drop_data.html = base::SysNSStringToUTF16(html);
  } else if ([types containsObject:ui::kUTTypeChromiumImageAndHtml]) {
    NSString* html = [pboard stringForType:ui::kUTTypeChromiumImageAndHtml];
    drop_data.html = base::SysNSStringToUTF16(html);
  } else if ([types containsObject:NSPasteboardTypeRTF]) {
    NSString* html = ui::clipboard_util::GetHTMLFromRTFOnPasteboard(pboard);
    drop_data.html = base::SysNSStringToUTF16(html);
  }

  // Get real files already on disk (e.g. files dragged from Finder). These are
  // backed by actual file paths.
  drop_data.filenames = ui::clipboard_util::FilesFromPasteboard(pboard);

  // Get promised file contents from pasteboard (e.g. JS File objects or images
  // dragged from web content).
  NSString* promise_content_type =
      base::apple::CFToNSPtrCast(kPasteboardTypeFilePromiseContent);
  NSData* file_data;
  NSString* content_type_id;
  // A pasteboard item can advertise both a real file URL and file-promise
  // content as two representations of the same file (e.g. an unsaved macOS
  // screenshot). In this case, skip the promise content to avoid surfacing the
  // file twice in `DataTransfer.files`.
  //
  // Note that a drag pairing a real file with a separate, distinct promise
  // would lose that promise with this guard.
  if (drop_data.filenames.empty() &&
      [types containsObject:promise_content_type]) {
    content_type_id = [pboard stringForType:promise_content_type];
    if (content_type_id && [types containsObject:content_type_id]) {
      file_data = [pboard dataForType:content_type_id];
    }
  }
  // If no file promises or regular files were found on the pasteboard, try to
  // scavenge any generic images that might be present.
  if (file_data.length == 0 && drop_data.filenames.empty()) {
    for (NSString* type in types) {
      UTType* utType = [UTType typeWithIdentifier:type];
      if (utType && [utType conformsToType:UTTypeImage]) {
        NSData* data = [pboard dataForType:type];
        if (data) {
          file_data = data;
          content_type_id = type;
          break;
        }
      }
    }
  }
  constexpr base::ByteSize kMaxDragBinarySize = base::MiB(256);
  if (file_data.length > 0 &&
      file_data.length <= kMaxDragBinarySize.InBytes()) {
    drop_data.file_contents =
        base::ToVector(base::apple::NSDataToSpan(file_data));

    if (content_type_id) {
      UTType* utType = [UTType typeWithIdentifier:content_type_id];
      if (utType && utType.preferredFilenameExtension) {
        drop_data.file_contents_filename_extension =
            base::SysNSStringToUTF8(utType.preferredFilenameExtension);
      }
    }

    // Mark as image-accessible for renderer-initiated drags so the
    // renderer can expose the data to the drop target page.
    drop_data.file_contents_image_accessible = true;

    // Read content_disposition from pasteboard to recover the original
    // filename for web-to-web drops.
    NSString* disposition;
    if ([types containsObject:ui::kUTTypeChromiumContentDisposition]) {
      disposition =
          [pboard stringForType:ui::kUTTypeChromiumContentDisposition];
    }
    constexpr base::ByteSize kMaxContentDispositionLength = base::KiB(4);
    if (disposition.length > 0 &&
        disposition.length <= kMaxContentDispositionLength.InBytes()) {
      drop_data.file_contents_content_disposition =
          base::SysNSStringToUTF8(disposition);
      // Synthesize a file:// source URL from the content_disposition
      // filename so the renderer can derive File.name from it.
      // This matches what Windows does natively via
      // CFSTR_FILEDESCRIPTORW.cFileName.
      base::FilePath filename = net::GenerateFileName(
          GURL(), drop_data.file_contents_content_disposition,
          /*referrer_charset=*/std::string(),
          /*suggested_name=*/std::string(),
          /*mime_type=*/std::string(),
          /*default_name=*/std::string());
      if (!filename.empty()) {
        drop_data.file_contents_source_url =
            net::FilePathToFileURL(filename.BaseName());
      }
    }
  }

  // Get custom MIME data.
  if ([types containsObject:ui::kUTTypeChromiumDataTransferCustomData]) {
    NSData* custom_data =
        [pboard dataForType:ui::kUTTypeChromiumDataTransferCustomData];
    if (std::optional<std::unordered_map<std::u16string, std::u16string>>
            maybe_custom_data = ui::ReadCustomDataIntoMap(
                base::apple::NSDataToSpan(custom_data));
        maybe_custom_data) {
      drop_data.custom_data = std::move(*maybe_custom_data);
    }
  }

  return drop_data;
}

}  // namespace content
