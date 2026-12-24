// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEB_CONTENTS_WEB_CONTENTS_VIEW_AURA_H_
#define CONTENT_BROWSER_WEB_CONTENTS_WEB_CONTENTS_VIEW_AURA_H_

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/render_view_host_delegate_view.h"
#include "content/browser/web_contents/web_contents_view.h"
#include "content/browser/web_contents/web_contents_view_drag_security_info.h"
#include "content/common/content_export.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/drop_data.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "third_party/blink/public/mojom/choosers/popup_menu.mojom.h"
#include "ui/aura/client/drag_drop_delegate.h"
#include "ui/aura/window.h"
#include "ui/aura/window_delegate.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-forward.h"
#include "ui/compositor/layer_tree_owner.h"

namespace ui {
class DropTargetEvent;
class TouchSelectionController;
}

namespace content {
class GestureNavSimple;
class RenderWidgetHostImpl;
class RenderWidgetHostViewAura;
class TouchSelectionControllerClientAura;
class WebContentsImpl;
class WebDragDestDelegate;

class CONTENT_EXPORT WebContentsViewAura
    : public WebContentsView,
      public RenderViewHostDelegateView,
      public aura::WindowDelegate,
      public aura::client::DragDropDelegate {
 public:
  WebContentsViewAura(WebContentsImpl* web_contents,
                      std::unique_ptr<WebContentsViewDelegate> delegate);
  ~WebContentsViewAura() override;

  WebContentsViewAura(const WebContentsViewAura&) = delete;
  WebContentsViewAura& operator=(const WebContentsViewAura&) = delete;

  // Allow the WebContentsViewDelegate to be set explicitly.
  void SetDelegateForTesting(std::unique_ptr<WebContentsViewDelegate> delegate);

  // Whether the view currently observes the window that hosts its native view
  // and its native view's WindowTreeHost for bounds changes. See
  // WindowObserver.
  bool IsObservingHostWindowForTesting() const;
  bool IsObservingWindowTreeHostForTesting() const;

  // Set a flag to pass nullptr as the parent_view argument to
  // RenderWidgetHostViewAura::InitAsChild().
  void set_init_rwhv_with_null_parent_for_testing(bool set) {
    init_rwhv_with_null_parent_for_testing_ = set;
  }

  using RenderWidgetHostViewCreateFunction =
      RenderWidgetHostViewAura* (*)(RenderWidgetHost*);

  // Used to override the creation of RenderWidgetHostViews in tests.
  static void InstallCreateHookForTests(
      RenderWidgetHostViewCreateFunction create_render_widget_host_view);

 private:
  // Just the metadata from DropTargetEvent that's safe and cheap to copy to
  // help locate drop events in the callback.
  struct CONTENT_EXPORT DropMetadata {
    explicit DropMetadata(const ui::DropTargetEvent& event);

    // Location local to WebContentsViewAura.
    gfx::PointF localized_location;

    // Root location of the drop target event.
    gfx::PointF root_location;

    // The supported DnD operation of the source. A bitmask of
    // ui::mojom::DragOperations.
    int source_operations;
    // Flags from ui::Event. Usually represents modifier keys used at drop time.
    int flags;
  };

#if BUILDFLAG(IS_WIN)
  class AsyncDropNavigationObserver;
#endif

  // A structure used to keep drop context for asynchronously finishing a
  // drop operation.  This is required because some drop event data gets
  // cleared out once PerformDropCallback() returns.
  struct CONTENT_EXPORT OnPerformingDropContext {
    OnPerformingDropContext(RenderWidgetHostImpl* target_rwh,
                            std::unique_ptr<DropData> drop_data,
                            DropMetadata drop_metadata,
                            uint64_t drag_session_id,
                            std::unique_ptr<ui::OSExchangeData> data,
                            base::ScopedClosureRunner drop_exit_cleanup,
                            std::optional<gfx::PointF> transformed_pt,
                            gfx::PointF screen_pt);
    OnPerformingDropContext(const OnPerformingDropContext& other) = delete;
    OnPerformingDropContext(OnPerformingDropContext&& other);
    OnPerformingDropContext& operator=(const OnPerformingDropContext& other) =
        delete;
    ~OnPerformingDropContext();

    base::WeakPtr<RenderWidgetHostImpl> target_rwh;
    std::unique_ptr<DropData> drop_data;
    DropMetadata drop_metadata;
    uint64_t drag_session_id;
    std::unique_ptr<ui::OSExchangeData> data;
    base::ScopedClosureRunner drop_exit_cleanup;
    std::optional<gfx::PointF> transformed_pt;
    gfx::PointF screen_pt;
#if BUILDFLAG(IS_WIN)
    // Watches for navigations that complete while virtual file retrieval is in
    // progress so that this drop can be disallowed if the page changes.
    std::unique_ptr<AsyncDropNavigationObserver> navigation_observer;
#endif
  };

  friend class WebContentsViewAuraTest;
  friend class EndDragWithoutSourceWebContentsViewAura;
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraDragExitTest,
                           HandlesDeferredSourceDrag);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropCleanupTest,
                           PendingDropRetainsDeferredSourceDragOnExit);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, StartDraggingBlockedByPolicy);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           StartDraggingUsesUserBrowserContext);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragUpdatedUsesUserBrowserContext);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, EnableDisableOverscroll);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, RenderViewHostChanged);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, DragDropFiles);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragDropFilesOriginateFromRenderer);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, DragDropImageFromRenderer);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragDropImageFromRenderer_InaccessibleImageOmitted);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, DragDropVirtualFiles);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragDropVirtualFilesOriginateFromRenderer);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraSessionIdTest,
      DragDropVirtualFilesNavigationObservedAcrossOverlappingDrops);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragDropVirtualFiles_DestroyDuringExtraction);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragDropVirtualFiles_UnrelatedNavigation);

  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, DragDropUrlData);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, DragDropOnOopif);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           Drop_NoDropZone_DelegateAllows);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           Drop_NoDropZone_DelegateBlocks);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           Drop_DropZone_DelegateAllow);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           Drop_DropZone_DelegateBlocks);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, StartDragging);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragEnterFilesAppCustomTypesFromWebSource);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragEnterFilesAppCustomTypesFromWebUISource);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, GetDropCallback_Run);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragInProgressFinishesAfterDrop);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           DragInProgressFinishesAfterNoDrop);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, GetDropCallback_Cancelled);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      RejectDragFromPrivilegedWebContentsToNonPrivilegedWebContents);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      AcceptDragFromPrivilegedWebContentsToPrivilegedWebContents);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      RejectDragFromNonPrivilegedWebContentsToPrivilegedWebContents);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           StartDragFromPrivilegedWebContents);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           EmptyTextInDropDataIsNonNullInOSExchangeData);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      EmptyTextWithUrlInDropDataIsEmptyInOSExchangeDataGetString);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           RejectDragFromHiddenWebContents);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           ClampMouseLocationToBrowserObservedPoint);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           ClampTouchLocationToBrowserObservedPoint);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           TouchDragRequiresTouchOnWebContents);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           MouseDragRequiresPressOnWebContents);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           StartDraggingMouseRequiresLeftButton);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           RefusedDragDoesNotBlockSubsequentDrags);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           UrlInDropDataReturnsUrlInOSExchangeDataGetString);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           IgnoreInputs_OngoingDropGetsCleared);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           EndDragIsCalledAfterAsyncDrop);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           StartDraggingMouseReleasedEndsDrag);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      StartDraggingTouchNotPressedEndsDragWithoutCoordinates);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest,
                           StartDraggingHiddenViewEndsDragWithoutCoordinates);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      StartDraggingOutsideBoundsEndsDragWithoutCoordinates);
  FRIEND_TEST_ALL_PREFIXES(
      WebContentsViewAuraTest,
      CancelDragDoesNotCancelSubsequentDragAfterNativeLoop);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraDelayedTargetingTest,
                           CrossSiteDropRefusedWhenTargetingIsDelayed);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraTest, RefusedDropClearsDragData);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraSessionIdTest,
                           DragEnterCallbackAfterExitEndsSourceDrag);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraSessionIdTest,
                           DragTargetingCallbacksFromPreviousDragAreIgnored);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraSessionIdTest,
                           RendererDragReplyFromPreviousSessionIsIgnored);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraSessionIdTest,
                           OldDropCompletionDoesNotEndNewDrag);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraSessionIdTest,
                           OldDropTargetingReplyDoesNotEndNewDrag);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraSessionIdTest,
                           DiscardedDropTargetingCallbackClearsPendingDrop);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraMissingViewTest,
                           EndDragOmitsCoordinates);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropIsolationTest,
                           TargetEntryDuringLeavePreservesNewSession);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropIsolationTest,
                           ExternalDropTargetingDuringSourceLoop);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropIsolationTest,
                           RejectedExternalDropPreservesNewSource);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropIsolationTest,
                           StaleDropDoesNotReportReplacementOperation);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropIsolationTest,
                           NewerDropDoesNotEndOlderSource);
  FRIEND_TEST_ALL_PREFIXES(WebContentsViewAuraPendingDropIsolationTest,
                           StaleDropTargetingBeforeNativeLoopReturns);

  class WindowObserver;

  // Utility to fill a DropData object from ui::OSExchangeData.
  void PrepareDropData(DropData* drop_data,
                       const ui::OSExchangeData& data) const;

  // Virtual for testing.
  virtual bool IsDragAllowedByDataControlPolicy(const ClipboardEndpoint& source,
                                                const DropData& drop_data);

  virtual void EndDrag(base::WeakPtr<RenderWidgetHostImpl> source_rwh_weak_ptr,
                       ui::mojom::DragOperation op,
                       bool drag_started);

  void EndDragAfterNativeLoop(
      base::WeakPtr<RenderWidgetHostImpl> source_rwh_weak_ptr,
      ui::mojom::DragOperation op);

  // Releases the session's reservation even if the native loop has not yet
  // installed a runner. A pending drop keeps ownership until it finishes.
  [[nodiscard]] base::ScopedClosureRunner
  ReleaseSourceSessionWithoutPendingDrop();

  void InstallOverscrollControllerDelegate(RenderWidgetHostViewAura* view);

  ui::TouchSelectionController* GetSelectionController() const;
  TouchSelectionControllerClientAura* GetSelectionControllerClient() const;

  void OnContextMenuHandled(const GlobalRenderFrameHostId& rfh_id,
                            const ContextMenuParams& params,
                            bool handled);

  // Returns GetNativeView unless overridden for testing.
  gfx::NativeView GetRenderWidgetHostViewParent() const;

  // Called from CreateView() to create |window_|.
  void CreateAuraWindow(aura::Window* context);

  // Computes the view's visibility updates the WebContents accordingly.
  void UpdateWebContentsVisibility();

  // Computes the view's visibility.
  Visibility GetVisibility() const;

  // Overridden from WebContentsView:
  gfx::NativeView GetNativeView() const override;
  gfx::NativeView GetContentNativeView() const override;
  gfx::NativeWindow GetTopLevelNativeWindow() const override;
  gfx::Rect GetContainerBounds() const override;
  void Focus() override;
  void SetInitialFocus() override;
  void StoreFocus() override;
  void RestoreFocus() override;
  void FocusThroughTabTraversal(bool reverse) override;
  DropData* GetDropData() const override;
  gfx::Rect GetViewBounds() const override;
  void Resize(const gfx::Rect& new_bounds) override;
  gfx::Size GetSize() const override;
  void CreateView(gfx::NativeView context) override;
  RenderWidgetHostViewBase* CreateViewForWidget(
      RenderWidgetHost* render_widget_host) override;
  RenderWidgetHostViewBase* CreateViewForChildWidget(
      RenderWidgetHost* render_widget_host) override;
  void SetPageTitle(const std::u16string& title) override;
  void RenderViewReady() override;
  void RenderViewHostChanged(RenderViewHost* old_host,
                             RenderViewHost* new_host) override;
  void SetOverscrollControllerEnabled(bool enabled) override;
  void OnCapturerCountChanged() override;
  void FullscreenStateChanged(bool is_fullscreen) override;
  BackForwardTransitionAnimationManager*
  GetBackForwardTransitionAnimationManager() override;
  void DestroyBackForwardTransitionAnimationManager() override;
  void CancelDrag() override;

  // Overridden from RenderViewHostDelegateView:
  void ShowContextMenu(RenderFrameHost& render_frame_host,
                       const ContextMenuParams& params) override;
  void StartDragging(
      RenderFrameHost& source_rfh,
      const DropData& drop_data,
      blink::DragOperationsMask operations,
      const gfx::ImageSkia& image,
      const gfx::Vector2d& cursor_offset,
      const gfx::Rect& drag_obj_rect,
      const blink::mojom::DragEventSourceInfo& event_info) override;
  void UpdateDragOperation(ui::mojom::DragOperation operation,
                           bool document_is_handling_drag,
                           RenderWidgetHostImpl* source_rwh) override;
  void GotFocus(RenderWidgetHostImpl* render_widget_host) override;
  void LostFocus(RenderWidgetHostImpl* render_widget_host) override;
  void TakeFocus(bool reverse) override;
  int GetTopControlsHeight() const override;
  int GetBottomControlsHeight() const override;
  bool DoBrowserControlsShrinkRendererSize() const override;
#if BUILDFLAG(USE_EXTERNAL_POPUP_MENU)
  void ShowPopupMenu(
      RenderFrameHost* render_frame_host,
      mojo::PendingRemote<blink::mojom::PopupMenuClient> popup_client,
      const gfx::Rect& bounds,
      double item_font_size,
      int selected_item,
      std::vector<blink::mojom::MenuItemPtr> menu_items,
      bool right_aligned,
      bool allow_multiple_selection) override;
#endif

  // Overridden from aura::WindowDelegate:
  gfx::Size GetMinimumSize() const override;
  std::optional<gfx::Size> GetMaximumSize() const override;
  void OnBoundsChanged(const gfx::Rect& old_bounds,
                       const gfx::Rect& new_bounds) override;
  gfx::NativeCursor GetCursor(const gfx::Point& point) override;
  int GetNonClientComponent(const gfx::Point& point) const override;
  bool ShouldDescendIntoChildForEventHandling(
      aura::Window* child,
      const gfx::Point& location) override;
  bool CanFocus() override;
  void OnCaptureLost() override;
  void OnPaint(const ui::PaintContext& context) override;
  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override;
  void OnWindowDestroying(aura::Window* window) override;
  void OnWindowDestroyed(aura::Window* window) override;
  void OnWindowTargetVisibilityChanged(bool visible) override;
  void OnWindowOcclusionChanged(
      aura::Window::OcclusionState old_occlusion_state,
      aura::Window::OcclusionState new_occlusion_state) override;
  bool HasHitTestMask() const override;
  void GetHitTestMask(SkPath* mask) const override;

  // Overridden from ui::EventHandler:
  void OnKeyEvent(ui::KeyEvent* event) override;
  void OnMouseEvent(ui::MouseEvent* event) override;

  // Overridden from aura::client::DragDropDelegate:
  void OnDragEntered(const ui::DropTargetEvent& event) override;
  aura::client::DragUpdateInfo OnDragUpdated(
      const ui::DropTargetEvent& event) override;
  void OnDragExited() override;
  aura::client::DragDropDelegate::DropCallback GetDropCallback(
      const ui::DropTargetEvent& event) override;

  void DragEnteredCallback(uint64_t drag_session_id,
                           DropMetadata drop_metadata,
                           std::unique_ptr<DropData> drop_data,
                           base::WeakPtr<RenderWidgetHostViewBase> target,
                           std::optional<gfx::PointF> transformed_pt);
  void DragUpdatedCallback(uint64_t drag_session_id,
                           DropMetadata drop_metadata,
                           std::unique_ptr<DropData> drop_data,
                           base::WeakPtr<RenderWidgetHostViewBase> target,
                           std::optional<gfx::PointF> transformed_pt);
  // `drop_exit_cleanup` runs OnDropExit() on destruction, even if targeting
  // discards this callback. A pending drop takes ownership until it finishes.
  void PerformDropCallback(DropMetadata drop_metadata,
                           uint64_t drag_session_id,
                           std::unique_ptr<ui::OSExchangeData> data,
                           base::ScopedClosureRunner drop_exit_cleanup,
                           base::WeakPtr<RenderWidgetHostViewBase> target,
                           std::optional<gfx::PointF> transformed_pt);

  // Completes a drag exit operation by communicating with the renderer process.
  void CompleteDragExit();

  // Called from ProcessDropWithDelegateOrCompleteDrop() to finish processing
  // the drop. The override with `drop_data` updates `current_drag_data_`
  // before completing the drop.
  void GotModifiedDropDataFromDelegate(OnPerformingDropContext drop_context,
                                       std::optional<DropData> drop_data);

  // Completes a drop operation by communicating the drop data to the renderer
  // process.
  void CompleteDrop(OnPerformingDropContext drop_context);

  // Performs drop if it's run. Otherwise, it exits the drag. Returned by
  // GetDropCallback.
  void PerformDropOrExitDrag(
      base::ScopedClosureRunner drop_cancel_cleanup,
      DropMetadata drop_metadata,
      uint64_t drag_session_id,
      std::unique_ptr<ui::OSExchangeData> data,
      ui::mojom::DragOperation& output_drag_op,
      std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner);

  // Cleans up an unperformed deferred drop. With session tracking enabled,
  // leaves newer drag state intact and runs only the owning session's pending
  // source completion.
  void OnDropCancelled(uint64_t drag_session_id);

  // Completes cleanup for the matching drag session. Stale cleanup does not
  // clear a newer drag's state.
  void OnDropExit(uint64_t drag_session_id);

  // For unit testing, registers a callback for when a drop operation
  // completes.
  using DropCallbackForTesting =
      base::OnceCallback<void(RenderWidgetHostImpl* target_rwh,
                              const DropData& drop_data,
                              const gfx::PointF& client_pt,
                              const gfx::PointF& screen_pt,
                              int key_modifiers,
                              bool drop_allowed)>;
  void RegisterDropCallbackForTesting(DropCallbackForTesting callback);

  void SetDragDestDelegateForTesting(WebDragDestDelegate* delegate) {
    drag_dest_delegate_ = delegate;
  }

#if BUILDFLAG(IS_WIN)
  // Callback for asynchronous retrieval of virtual files.
  void OnGotVirtualFilesAsTempFiles(
      OnPerformingDropContext drop_context,
      const std::vector<std::pair</*temp path*/ base::FilePath,
                                  /*display name*/ base::FilePath>>&
          filepaths_and_names);


  class AsyncDropTempFileDeleter;
  std::unique_ptr<AsyncDropTempFileDeleter> async_drop_temp_file_deleter_;
#endif
  DropCallbackForTesting drop_callback_for_testing_;

  // Calls the delegate's OnPerformingDrop() if a delegate is present, otherwise
  // finishes performing the drop by calling CompleteDrop().
  void ProcessDropWithDelegateOrCompleteDrop(
      OnPerformingDropContext drop_context);

  // If this callback is initialized it must be run after the drop operation is
  // done to send dragend event in EndDrag function.
  base::ScopedClosureRunner end_drag_runner_;

  // Reserved on native target entry, before `end_drag_runner_` is installed.
  // Identifies the session that owns source completion. A source drag may
  // remain pending after a newer target drag starts, so stale drop cleanup runs
  // only its matching runner without clearing the newer drag's state.
  std::optional<uint64_t> end_drag_runner_session_id_;

  // Multiple target sessions can have asynchronous drop cleanup in flight.
  base::flat_set<uint64_t> pending_drop_session_ids_;

  std::unique_ptr<aura::Window> window_;

  std::unique_ptr<WindowObserver> window_observer_;

  // The WebContentsImpl whose contents we display.
  const raw_ptr<WebContentsImpl> web_contents_;

  std::unique_ptr<WebContentsViewDelegate> delegate_;

  // This member holds the dropped data from the drag enter phase to the end
  // of the drop.  A drop may end if the user releases the mouse button over
  // the view, if the cursor moves off the view, or some other events occurs
  // like a change in the RWH.  This member is null when no drop is happening.
  std::unique_ptr<DropData> current_drag_data_;

  raw_ptr<WebDragDestDelegate> drag_dest_delegate_ = nullptr;

  // We keep track of the RenderWidgetHost we're dragging over. If it changes
  // during a drag, we need to re-send the DragEnter message.
  base::WeakPtr<RenderWidgetHostImpl> current_rwh_for_drag_;

  // We also keep track of the ID of the RenderViewHost we're dragging over to
  // avoid sending the drag exited message after leaving the current view.
  GlobalRoutingID current_rvh_for_drag_;

  // For drags INITIATED by this view: The security info for the drag, and while
  // the native `StartDragAndDrop()` loop is active on the stack, a weak pointer
  // to the aura::Window whose DragDropClient is being used to effect the drag.
  WebContentsViewDragSecurityInfo drag_security_info_;
  base::WeakPtr<aura::Window> drag_drop_client_owner_;

  // Responsible for handling gesture-nav UI.
  std::unique_ptr<GestureNavSimple> gesture_nav_simple_;

  // For INCOMING drags: Set iff the drag is in process from the perspective of
  // this class (i.e. set when drag enters, reset when either a drop happens or
  // the drag exits).
  bool drag_in_progress_ = false;

  // Identifies the current drag lifecycle. Asynchronous callbacks capture this
  // value and ignore results from an earlier drag.
  uint64_t drag_session_id_ = 0;

  // Used to determine which enum value to fire for the "Event.DragDrop.Surface"
  // histogram.
  bool dropped_in_this_web_contents_ = false;

  bool init_rwhv_with_null_parent_for_testing_ = false;

  // Non-null when the WebContents is being captured for video.
  std::unique_ptr<aura::WindowTreeHost::VideoCaptureLock> video_capture_lock_;

  base::WeakPtrFactory<WebContentsViewAura> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_WEB_CONTENTS_WEB_CONTENTS_VIEW_AURA_H_
