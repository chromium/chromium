// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "content/app_shim_remote_cocoa/web_contents_view_cocoa.h"

#include <AppKit/AppKit.h>

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#import "base/mac/mac_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/threading/thread_restrictions.h"
#include "components/remote_cocoa/app_shim/application_bridge.h"
#include "components/remote_cocoa/app_shim/mouse_capture.h"
#include "components/remote_cocoa/app_shim/window_move_loop.h"
#import "components/remote_cocoa/app_shim/window_occlusion_checker_mac.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.h"
#import "content/app_shim_remote_cocoa/web_drag_source_mac.h"
#import "content/browser/web_contents/web_contents_view_mac.h"
#import "content/browser/web_contents/web_drag_dest_mac.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_util_mac.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/cocoa/drag_coordinator.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/events/event_utils.h"
#include "ui/events/platform_event.h"
#include "ui/gfx/geometry/clamp_float_geometry.h"
#include "ui/gfx/image/image.h"
#include "ui/resources/grit/ui_resources.h"

using content::DropData;
using remote_cocoa::mojom::DraggingInfo;
using remote_cocoa::mojom::SelectionDirection;

namespace remote_cocoa {

// DroppedScreenShotCopierMac is a utility to copy screenshots to a usable
// directory for PWAs. When screenshots are taken and dragged directly on to an
// application, the resulting file can only be opened by the application that it
// is passed to. For PWAs, this means that the file dragged to the PWA is not
// accessible by the browser, resulting in a failure to open the file. This
// class works around that problem by copying such screenshot files.
// https://crbug.com/1148078
class DroppedScreenShotCopierMac {
 public:
  DroppedScreenShotCopierMac() = default;
  ~DroppedScreenShotCopierMac() {
    if (temp_dir_) {
      base::ScopedAllowBlocking allow_io;
      temp_dir_.reset();
    }
  }

  // Examine all entries in `drop_data.filenames`. If any of them look like a
  // screenshot file, copy the file to a temporary directory. This temporary
  // directory (and its contents) will be kept alive until `this` is destroyed.
  void CopyScreenShotsInDropData(content::DropData& drop_data) {
    for (auto& file_info : drop_data.filenames) {
      if (IsPathScreenShot(file_info.path)) {
        base::ScopedAllowBlocking allow_io;
        if (!temp_dir_) {
          auto new_temp_dir = std::make_unique<base::ScopedTempDir>();
          if (!new_temp_dir->CreateUniqueTempDir())
            return;
          temp_dir_ = std::move(new_temp_dir);
        }
        base::FilePath copy_path =
            temp_dir_->GetPath().Append(file_info.path.BaseName());
        if (base::CopyFile(file_info.path, copy_path))
          file_info.path = copy_path;
      }
    }
  }

  static bool IsPathScreenShot(const base::FilePath& path) {
    const std::string& value = path.value();
    if (!value.contains("/var")) {
      return false;
    }
    if (!value.contains("screencaptureui")) {
      return false;
    }
    return true;
  }

 private:
  std::unique_ptr<base::ScopedTempDir> temp_dir_;
};

}  // namespace remote_cocoa

// Ensure that the ui::DragDropTypes::DragOperation enum values stay in sync
// with NSDragOperation constants, since the code below uses
// NSDragOperationToDragOperation to filter invalid values.
#define STATIC_ASSERT_ENUM(a, b)                            \
  static_assert(static_cast<int>(a) == static_cast<int>(b), \
                "enum mismatch: " #a)
STATIC_ASSERT_ENUM(NSDragOperationNone, ui::DragDropTypes::DRAG_NONE);
STATIC_ASSERT_ENUM(NSDragOperationCopy, ui::DragDropTypes::DRAG_COPY);
STATIC_ASSERT_ENUM(NSDragOperationLink, ui::DragDropTypes::DRAG_LINK);
STATIC_ASSERT_ENUM(NSDragOperationMove, ui::DragDropTypes::DRAG_MOVE);

namespace {

gfx::PointF GetSanitizedFlippedPoint(NSPoint point, CGFloat height) {
  return gfx::PointF(gfx::ClampFloatGeometry(point.x),
                     gfx::ClampFloatGeometry(height - point.y));
}

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// WebContentsViewCocoa

@implementation WebContentsViewCocoa {
  // Instances of this class are owned by both `_host` and AppKit. The `_host`
  // must call `-setHost:nil` in its destructor.
  raw_ptr<remote_cocoa::mojom::WebContentsNSViewHost> _host;

  // The interface exported to views::Views that embed this as a sub-view.
  raw_ptr<ui::ViewsHostableView> _viewsHostableView;

  BOOL _mouseDownCanMoveWindow;

  // Utility to copy screenshots to a usable directory for PWAs. This utility
  // will maintain a temporary directory for such screenshot files until this
  // WebContents is destroyed.
  // https://crbug.com/1148078
  std::unique_ptr<remote_cocoa::DroppedScreenShotCopierMac>
      _droppedScreenShotCopier;

  // Drag variables.
  WebDragSource* __strong _dragSource;
  NSDragOperation _dragOperation;
  BOOL _allowExternalDrag;
  // Pending reply for an active `-startDragWithDropData:...` call, invoked
  // either in `-draggingSession:willBeginAtPoint:` (if called synchronously)
  // or immediately after `-beginDraggingSessionWithItems:event:source:`
  // returns.
  base::OnceCallback<void(bool)> _startDragCallback;

  NSWindow* __weak _trackedWindow;
  BOOL _willSetWebContentsOccludedAfterDelay;
}

+ (void)initialize {
  if (self != [WebContentsViewCocoa class]) {
    return;
  }

  // Create the WindowOcclusionCheckerMac shared instance.
  // TODO(crbug.com/505314004): Remove once
  // `remote_cocoa::features::kTrackAllTopLevelWindowsForOcclusion` is enabled
  // by default and cleaned up.
  [WindowOcclusionCheckerMac sharedInstance];
}

- (instancetype)initWithViewsHostableView:(ui::ViewsHostableView*)v {
  self = [super initWithFrame:NSZeroRect tracking:YES];
  if (self != nil) {
    _viewsHostableView = v;
    [self registerDragTypes];

    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(viewDidBecomeFirstResponder:)
               name:kViewDidBecomeFirstResponder
             object:nil];
  }
  return self;
}

- (void)dealloc {
  // This probably isn't strictly necessary, but can't hurt.
  [self unregisterDraggedTypes];

  if (_trackedWindow) {
    [[WindowOcclusionCheckerMac sharedInstanceIfCreated]
        removeTrackedWindow:_trackedWindow];
  }
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [self cancelDelayedSetWebContentsOccluded];
}

- (void)enableDroppedScreenShotCopier {
  DCHECK(!_droppedScreenShotCopier);
  _droppedScreenShotCopier =
      std::make_unique<remote_cocoa::DroppedScreenShotCopierMac>();
}

- (void)populateDraggingInfo:(DraggingInfo*)info
          fromNSDraggingInfo:(id<NSDraggingInfo>)nsInfo {
  NSPoint windowPoint = [nsInfo draggingLocation];

  NSPoint viewPoint = [self convertPoint:windowPoint fromView:nil];
  NSRect viewFrame = [self frame];
  info->location_in_view =
      GetSanitizedFlippedPoint(viewPoint, viewFrame.size.height);

  NSPoint screenPoint = [self.window convertPointToScreen:windowPoint];
  NSRect screenFrame = self.window.screen.frame;
  info->location_in_screen =
      GetSanitizedFlippedPoint(screenPoint, screenFrame.size.height);

  NSPasteboard* pboard = [nsInfo draggingPasteboard];
  NSArray<URLAndTitle*>* urls_and_titles =
      ui::clipboard_util::URLsAndTitlesFromPasteboard(pboard,
                                                      /*include_files=*/true);

  if (urls_and_titles.count) {
    info->url = GURL(base::SysNSStringToUTF8(urls_and_titles.firstObject.URL));
  }
  info->operation_mask = ui::DragDropTypes::NSDragOperationToDragOperation(
      [nsInfo draggingSourceOperationMask]);
}

- (BOOL)allowsVibrancy {
  // Returning YES will allow rendering this view with vibrancy effect if it is
  // incorporated into a view hierarchy that uses vibrancy, it will have no
  // effect otherwise.
  // For details see Apple documentation on NSView and NSVisualEffectView.
  return YES;
}

// Registers for the view for the appropriate drag types.
- (void)registerDragTypes {
  [self registerForDraggedTypes:@[
    NSPasteboardTypeFileURL, NSPasteboardTypeHTML, NSPasteboardTypeRTF,
    NSPasteboardTypeString, NSPasteboardTypeURL,
    ui::kUTTypeChromiumInitiatedDrag, ui::kUTTypeChromiumDataTransferCustomData,
    ui::kUTTypeWebKitWebUrlsWithTitles
  ]];
}

- (void)mouseEvent:(NSEvent*)theEvent {
  if (!_host)
    return;
  _host->OnMouseEvent(ui::EventFromNative(ui::OwnedNSEvent(theEvent)));
}

- (void)setMouseDownCanMoveWindow:(BOOL)canMove {
  _mouseDownCanMoveWindow = canMove;
}

- (BOOL)mouseDownCanMoveWindow {
  // This is needed to prevent mouseDowns from moving the window
  // around. The default implementation returns YES only for opaque
  // views. WebContentsViewCocoa does not draw itself in any way, but
  // its subviews do paint their entire frames. Returning NO here
  // saves us the effort of overriding this method in every possible
  // subview.
  return _mouseDownCanMoveWindow;
}

- (void)startDragWithDropData:(const DropData&)dropData
              renderProcessId:(content::ChildProcessId)renderProcessId
                documentToken:(const blink::DocumentToken&)documentToken
                 sourceOrigin:(const url::Origin&)sourceOrigin
            dragOperationMask:(NSDragOperation)operationMask
                        image:(NSImage*)image
                       offset:(NSPoint)offset
                 isPrivileged:(BOOL)isPrivileged
                     callback:(base::OnceCallback<void(bool)>)callback {
  // Keep `self` alive across `callback` and
  // `-beginDraggingSessionWithItems:event:source:` in case the owning bridge is
  // destroyed reentrantly.
  [[maybe_unused]] NS_VALID_UNTIL_END_OF_SCOPE WebContentsViewCocoa* keepAlive =
      self;

  if (!_host) {
    ui::ClearLeftMousePressForDragForView(self);
    std::move(callback).Run(/*started=*/false);
    return;
  }

  // Refuse renderer drags if initiation is disallowed, or if an in-shim window
  // move loop or mouse capture already owns the held mouse button
  // (out-of-process PWAs only check browser-process globals in
  // `WebContentsViewMac`). Also refuse unless `ConsumeLeftMousePressForDrag`
  // finds an unconsumed left press on a visible descendant in a visible,
  // non-miniaturized window. Applied to every drag source because
  // `DragEventSource` is renderer-supplied and macOS always synthesizes an
  // `NSEventTypeLeftMouseDragged` event.
  if (!ui::IsDragSessionInitiationAllowed() ||
      remote_cocoa::CocoaWindowMoveLoop::IsActive() ||
      remote_cocoa::CocoaMouseCapture::GetGlobalCaptureWindow() != nil ||
      !ui::ConsumeLeftMousePressForDrag(self)) {
    // Clear any press on this subtree so a press left unconsumed by an early
    // refusal (an active drag or tracking session, window move loop, or mouse
    // capture) cannot start a later drag.
    ui::ClearLeftMousePressForDragForView(self);
    std::move(callback).Run(/*started=*/false);
    return;
  }

  NSPoint mouseLocation = [self.window mouseLocationOutsideOfEventStream];
  NSEvent* dragEvent = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                          location:mouseLocation
                                     modifierFlags:0
                                         timestamp:NSApp.currentEvent.timestamp
                                      windowNumber:self.window.windowNumber
                                           context:nil
                                       eventNumber:0
                                        clickCount:1
                                          pressure:1.0];

  // Disconnect any prior drag source before replacing it so its raw `_host`
  // pointer cannot dangle if an autoreleased dragging item outlives it.
  [_dragSource webContentsIsGone];
  _dragSource = [[WebDragSource alloc] initWithHost:_host
                                    renderProcessId:renderProcessId
                                      documentToken:documentToken
                                       sourceOrigin:sourceOrigin
                                           dropData:dropData
                                       isPrivileged:isPrivileged];
  NSDraggingItem* draggingItem =
      [[NSDraggingItem alloc] initWithPasteboardWriter:_dragSource];

  if (!image) {
    image = content::GetContentClient()
                ->GetNativeImageNamed(IDR_DEFAULT_FAVICON)
                .ToNSImage();
  }

  // The frame given to -[NSDraggingItem setDraggingFrame:contents:] will be
  // interpreted as being in the coordinate system of this view, so convert it
  // from the coordinate system of the window.
  mouseLocation = [self convertPoint:mouseLocation fromView:nil];
  NSRect imageRect = NSMakeRect(mouseLocation.x, mouseLocation.y,
                                image.size.width, image.size.height);
  imageRect.origin.x -= offset.x;
  // Deal with Cocoa's flipped coordinate system.
  imageRect.origin.y -= image.size.height - offset.y;
  [draggingItem setDraggingFrame:imageRect contents:image];

  // Expose each URL as its own dragging item so native apps can read every URL
  // from a multi-URL drag. The primary dragging item (a WebDragSource) exposes
  // the first URL and any other drag data present in DropData, including the
  // full WebKit-compatible URL/title list. The remaining URLs are represented
  // by URL-only NSPasteboardItems that expose only the standard URL and title
  // types.
  NSMutableArray<NSDraggingItem*>* draggingItems =
      [NSMutableArray arrayWithObject:draggingItem];
  for (size_t i = 1; i < dropData.url_infos.size(); ++i) {
    const auto& url_info = dropData.url_infos[i];
    NSPasteboardItem* pasteboardItem = [[NSPasteboardItem alloc] init];
    [pasteboardItem setString:base::SysUTF8ToNSString(url_info.url.spec())
                      forType:NSPasteboardTypeURL];
    if (!url_info.title.empty()) {
      [pasteboardItem setString:base::SysUTF16ToNSString(url_info.title)
                        forType:ui::kUTTypeUrlName];
    }
    NSDraggingItem* urlItem =
        [[NSDraggingItem alloc] initWithPasteboardWriter:pasteboardItem];
    [urlItem setDraggingFrame:imageRect contents:image];
    [draggingItems addObject:urlItem];
  }

  _dragOperation = operationMask;
  // An empty `dropData` is valid and used in situations where internal UI
  // elements (e.g. WebUI tiles or cards being reordered) are dragged within the
  // page without exporting any payload to external drop targets.
  _allowExternalDrag = !dropData.url_infos.empty() ||
                       !dropData.file_contents.empty() ||
                       dropData.download_metadata.has_value() ||
                       (dropData.html && !dropData.html->empty()) ||
                       (dropData.text && !dropData.text->empty()) ||
                       !dropData.custom_data.empty();

  // Start the drag session. This hands control to AppKit, which queries each
  // item's pasteboard writer (the primary WebDragSource and the URL-only
  // NSPasteboardItems) via the NSPasteboardWriting protocol. AppKit calls
  // -writableTypesForPasteboard: to learn the declared types, then calls
  // -pasteboardPropertyListForType: to pull the actual data, lazily when
  // needed. See web_drag_source_mac.mm for WebDragSource's implementation of
  // those methods.
  CHECK(!_startDragCallback);
  _startDragCallback = std::move(callback);
  NSDraggingSession* session = [self beginDraggingSessionWithItems:draggingItems
                                                             event:dragEvent
                                                            source:self];
  if (!session) {
    [_dragSource webContentsIsGone];
    _dragSource = nil;
    if (_startDragCallback) {
      std::move(_startDragCallback).Run(/*started=*/false);
    }
  } else if (_startDragCallback) {
    std::move(_startDragCallback).Run(/*started=*/true);
  }
}

// NSDraggingSource methods

- (NSDragOperation)draggingSession:(NSDraggingSession*)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  if (context == NSDraggingContextOutsideApplication && !_allowExternalDrag) {
    return NSDragOperationNone;
  }
  return _dragOperation;
}

- (void)draggingSession:(NSDraggingSession*)session
       willBeginAtPoint:(NSPoint)screenPoint {
  ui::SetDragSessionInProgress(self);
  if (_startDragCallback) {
    std::move(_startDragCallback).Run(/*started=*/true);
  }
}

// Called when a drag initiated in our view ends.
- (void)draggingSession:(NSDraggingSession*)session
           endedAtPoint:(NSPoint)screenPoint
              operation:(NSDragOperation)operation {
  ui::SetDragSessionInProgress(nil);
  if (!_host) {
    return;
  }

  NSPoint localPoint = NSZeroPoint;
  if (self.window) {
    NSPoint basePoint = [self.window convertPointFromScreen:screenPoint];
    localPoint = [self convertPoint:basePoint fromView:nil];
  }

  // Flip the two points as per Cocoa's coordinate system.
  NSRect viewFrame = self.frame;
  NSRect screenFrame = self.window.screen.frame;

  gfx::PointF local_point_f =
      GetSanitizedFlippedPoint(localPoint, viewFrame.size.height);

  gfx::PointF screen_point_f =
      GetSanitizedFlippedPoint(screenPoint, screenFrame.size.height);

  _host->EndDrag(ui::DragDropTypes::NSDragOperationToDragOperation(operation),
                 local_point_f, screen_point_f);

  // The drag is complete. Disconnect the drag source.
  [_dragSource webContentsIsGone];
  _dragSource = nil;
}

// NSDraggingDestination methods

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
  if (!_host)
    return NSDragOperationNone;

  // Fill out a DropData from pasteboard.
  DropData dropData =
      content::PopulateDropDataFromPasteboard(sender.draggingPasteboard);

  // Work around screen shot drag-drop permission bugs.
  // https://crbug.com/1148078
  if (_droppedScreenShotCopier)
    _droppedScreenShotCopier->CopyScreenShotsInDropData(dropData);

  _host->SetDropData(dropData);

  auto draggingInfo = DraggingInfo::New();
  [self populateDraggingInfo:draggingInfo.get() fromNSDraggingInfo:sender];
  uint32_t result = 0;
  _host->DraggingEntered(std::move(draggingInfo), &result);
  return result;
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
  if (!_host)
    return;
  _host->DraggingExited();
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
  if (!_host)
    return NSDragOperationNone;
  auto draggingInfo = DraggingInfo::New();
  [self populateDraggingInfo:draggingInfo.get() fromNSDraggingInfo:sender];
  uint32_t result = 0;
  _host->DraggingUpdated(std::move(draggingInfo), &result);
  return result;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
  if (!_host)
    return NO;
  auto draggingInfo = DraggingInfo::New();
  [self populateDraggingInfo:draggingInfo.get() fromNSDraggingInfo:sender];
  std::vector<remote_cocoa::FilePathWithAccessGrant> file_access_grants;
  if (remote_cocoa::ApplicationBridge::IsOutOfProcessAppShim()) {
    // Access grants are created on drop (rather than `draggingEntered:`) so
    // macOS has already granted `com.apple.macl` for the drop and files merely
    // dragged across the window without dropping are not stamped.
    std::vector<ui::FileInfo> files =
        ui::clipboard_util::FilesFromPasteboard(sender.draggingPasteboard);
    file_access_grants.reserve(files.size());
    for (const auto& file_info : files) {
      // Skip screencaptureui files already copied to a temp dir by
      // `_droppedScreenShotCopier` in `draggingEntered:`.
      if (_droppedScreenShotCopier &&
          remote_cocoa::DroppedScreenShotCopierMac::IsPathScreenShot(
              file_info.path)) {
        continue;
      }
      auto grant = remote_cocoa::FilePathWithAccessGrant::CreateWithAccessGrant(
          file_info.path);
      if (grant.has_access_grant()) {
        file_access_grants.push_back(std::move(grant));
      }
    }
  }
  bool result = false;
  _host->PerformDragOperation(std::move(draggingInfo),
                              std::move(file_access_grants), &result);
  return result;
}

- (void)clearViewsHostableView {
  _viewsHostableView = nullptr;
}

- (void)setHost:(remote_cocoa::mojom::WebContentsNSViewHost*)host {
  if (!host) {
    [_dragSource webContentsIsGone];
  }
  _host = host;
}

- (void)viewDidBecomeFirstResponder:(NSNotification*)notification {
  if (!_host)
    return;

  NSView* view = [notification object];
  if (![[self subviews] containsObject:view])
    return;

  NSSelectionDirection ns_direction = static_cast<NSSelectionDirection>(
      [[notification userInfo][kSelectionDirection] unsignedIntegerValue]);

  SelectionDirection direction;
  switch (ns_direction) {
    case NSDirectSelection:
      direction = SelectionDirection::kDirect;
      break;
    case NSSelectingNext:
      direction = SelectionDirection::kForward;
      break;
    case NSSelectingPrevious:
      direction = SelectionDirection::kReverse;
      break;
    default:
      return;
  }
  _host->OnBecameFirstResponder(direction);
}

- (void)setWebContentsVisibility:(remote_cocoa::mojom::Visibility)visibility {
  if (!_host) {
    return;
  }
  auto* content_client = content::GetContentClient();
  if (!content_client) {
    return;
  }
  auto* browser = content_client->browser();
  if (browser && browser->IsShuttingDown()) {
    return;
  }
  _host->OnWindowVisibilityChanged(visibility);
}

- (void)performDelayedSetWebContentsOccluded {
  _willSetWebContentsOccludedAfterDelay = NO;
  [self setWebContentsVisibility:remote_cocoa::mojom::Visibility::kOccluded];
}

- (void)cancelDelayedSetWebContentsOccluded {
  if (!_willSetWebContentsOccludedAfterDelay)
    return;

  [NSObject
      cancelPreviousPerformRequestsWithTarget:self
                                     selector:@selector
                                     (performDelayedSetWebContentsOccluded)
                                       object:nil];
  _willSetWebContentsOccludedAfterDelay = NO;
}

- (BOOL)willSetWebContentsOccludedAfterDelayForTesting {
  return _willSetWebContentsOccludedAfterDelay;
}

- (void)updateWebContentsVisibility:
    (remote_cocoa::mojom::Visibility)visibility {
  using remote_cocoa::mojom::Visibility;

  if (!_host)
    return;

  // When a web contents is marked something other than occluded, we want
  // to act on that right away. For the occluded state, the urgency is
  // lower and the cost of prematurely switching to the occluded state is
  // potentially significant. For example, if during browser startup our
  // window is initially obscured but will become main, our visibility
  // might be set to occluded and then quickly change to visible. Toggling
  // between these states would cause our web contents to throw away
  // resources it needs to display its content and then scramble to reacquire
  // those resources. There's no need to mark a web contents occluded right
  // away. Instead, we wait a bit and abort setting the web contents to
  // occluded if our window switches back to visible or hidden in the meantime.
  if (visibility != Visibility::kOccluded) {
    [self cancelDelayedSetWebContentsOccluded];
    [self setWebContentsVisibility:visibility];
    return;
  }

  if (_willSetWebContentsOccludedAfterDelay)
    return;

  // Coalesce one second's worth of occlusion updates.  Note: the occlusion hide
  // delay in `views::NativeWidgetMacNSWindowHost::OnWindowOcclusionChanged`
  // should stay longer than this delay. Update it if this changes. (This is not
  // a correctness issue, which is why it's not enforced by something stronger
  // than a comment).
  const NSTimeInterval kOcclusionUpdateDelayInSeconds = 1.0;
  [self performSelector:@selector(performDelayedSetWebContentsOccluded)
             withObject:nil
             afterDelay:kOcclusionUpdateDelayInSeconds];
  _willSetWebContentsOccludedAfterDelay = YES;
}

- (void)updateWebContentsVisibility {
  using remote_cocoa::mojom::Visibility;
  if (!_host)
    return;

  Visibility visibility = Visibility::kVisible;
  if ([self isHiddenOrHasHiddenAncestor] || ![self window])
    visibility = Visibility::kHidden;
  else if ([[self window] isOccluded])
    visibility = Visibility::kOccluded;

  [self updateWebContentsVisibility:visibility];
}

- (void)resizeSubviewsWithOldSize:(NSSize)oldBoundsSize {
  // Subviews do not participate in auto layout unless the the size this view
  // changes. This allows RenderWidgetHostViewMac::SetBounds(..) to select a
  // size of the subview that differs from its superview in preparation for an
  // upcoming WebContentsView resize.
  // See http://crbug.com/264207 and http://crbug.com/655112.
}

- (void)setFrameSize:(NSSize)newSize {
  [super setFrameSize:newSize];

  // Perform manual layout of subviews, e.g., when the window size changes.
  for (NSView* subview in [self subviews])
    [subview setFrame:[self bounds]];
}

- (void)viewWillMoveToWindow:(NSWindow*)newWindow {
  [super viewWillMoveToWindow:newWindow];
  if (_trackedWindow == newWindow) {
    return;
  }

  NSNotificationCenter* notificationCenter =
      [NSNotificationCenter defaultCenter];

  if (_trackedWindow) {
    [notificationCenter
        removeObserver:self
                  name:NSWindowDidChangeOcclusionStateNotification
                object:_trackedWindow];
    [[WindowOcclusionCheckerMac sharedInstanceIfCreated]
        removeTrackedWindow:_trackedWindow];
  }

  _trackedWindow = newWindow;

  if (_trackedWindow) {
    [[WindowOcclusionCheckerMac sharedInstance]
        addTrackedWindow:_trackedWindow];
    [notificationCenter addObserver:self
                           selector:@selector(windowChangedOcclusionState:)
                               name:NSWindowDidChangeOcclusionStateNotification
                             object:_trackedWindow];
  }
}

- (void)windowChangedOcclusionState:(NSNotification*)aNotification {
  // Only respond to occlusion notifications sent by the occlusion checker.
  NSDictionary* userInfo = [aNotification userInfo];
  if (userInfo[remote_cocoa::kWindowOcclusionCheckerNotificationUserInfoKey] !=
      nil) {
    [self updateWebContentsVisibility];
  }
}

- (void)viewDidMoveToWindow {
  [super viewDidMoveToWindow];
  [self updateWebContentsVisibility];
}

- (void)viewDidHide {
  [super viewDidHide];
  [self updateWebContentsVisibility];
}

- (void)viewDidUnhide {
  [super viewDidUnhide];
  [self updateWebContentsVisibility];
}

// ViewsHostable protocol implementation.
- (ui::ViewsHostableView*)viewsHostableView {
  return _viewsHostableView;
}

@end

@implementation NSWindow (WebContentsViewCocoa)

// Collects the WebContentsViewCocoas contained in the view hierarchy
// rooted at `view` in the array `webContents`.
- (void)_addWebContentsViewCocoasFromView:(NSView*)view
                                  toArray:
                                      (NSMutableArray<WebContentsViewCocoa*>*)
                                          webContents {
  for (NSView* subview in [view subviews]) {
    if ([subview isKindOfClass:[WebContentsViewCocoa class]]) {
      [webContents addObject:(WebContentsViewCocoa*)subview];
    } else {
      [self _addWebContentsViewCocoasFromView:subview toArray:webContents];
    }
  }
}

- (NSArray<WebContentsViewCocoa*>*)webContentsViewCocoa {
  NSMutableArray<WebContentsViewCocoa*>* webContents = [NSMutableArray array];

  [self _addWebContentsViewCocoasFromView:[self contentView]
                                  toArray:webContents];

  return webContents;
}

@end
