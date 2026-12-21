// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_VIEW_ANDROID_H_
#define UI_ANDROID_VIEW_ANDROID_H_

#include <list>
#include <memory>
#include <optional>

#include "base/android/jni_array.h"
#include "base/containers/linked_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/ui_android_export.h"
#include "ui/android/ui_android_jni_headers/EventForwarder_shared_jni.h"
#include "ui/android/ui_android_jni_headers/ViewAndroidDelegate_shared_jni.h"
#include "ui/android/view_android_observer.h"
#include "ui/gfx/geometry/rect_f.h"

namespace cc::slim {
class Layer;
}

namespace gfx {
class Point;
class PointF;
class Size;
}

namespace viz {
class CopyOutputRequest;
}

namespace ui {
class Cursor;
class DragEventAndroid;
class EventForwarder;
class EventHandlerAndroid;
class GestureEventAndroid;
class KeyEventAndroid;
class MotionEventAndroid;
class WindowAndroid;
class ViewAndroidObserver;

// View-related parameters from frame updates.
struct FrameInfo {
  gfx::SizeF viewport_size;  // In dip.

  // Content offset from the top. Used to translate snapshots to
  // the correct part of the view. In dip.
  float content_offset = 0.f;
};

// A simple container for a UI layer.
// At the root of the hierarchy is a WindowAndroid, when attached.
// Dispatches input/view events coming from Java layer. Hit testing against
// those events is implemented so that the |ViewClient| will be invoked
// when the event got hit on the area defined by |layout_params_|.
// Hit testing is done in the order of parent -> child, and from top
// of the stack to back among siblings.
class UI_ANDROID_EXPORT ViewAndroid {
 public:
  using CopyViewCallback =
      base::RepeatingCallback<void(std::unique_ptr<viz::CopyOutputRequest>)>;

  using HitTestCallback = base::RepeatingCallback<bool()>;

  // Stores an anchored view to delete itself at the end of its lifetime
  // automatically. This helps manage the lifecyle without the dependency
  // on |ViewAndroid|.
  class ScopedAnchorView {
   public:
    ScopedAnchorView(JNIEnv* env,
                     jni_zero::JavaRef<JView> jview,
                     jni_zero::JavaRef<JViewAndroidDelegate> jdelegate);

    ScopedAnchorView();
    ScopedAnchorView(ScopedAnchorView&& other);
    ScopedAnchorView& operator=(ScopedAnchorView&& other);

    // Calls JNI removeView() on the delegate for cleanup.
    ~ScopedAnchorView();

    void Reset();

    jni_zero::ScopedJavaLocalRef<JView> view() const;

   private:
    void TransferViewAndDelegateFrom(ScopedAnchorView& other);

    // Default copy/assign disabled by move constructor.

    bool has_view_ = false;
  };

  enum class LayoutType {
    // Can have its own size given by |OnSizeChanged| events.
    kNormal,
    // Always follows its parent's size.
    kMatchParent
  };

  explicit ViewAndroid(LayoutType layout_type);

  ViewAndroid();

  ViewAndroid(const ViewAndroid&) = delete;
  ViewAndroid& operator=(const ViewAndroid&) = delete;

  virtual ~ViewAndroid();

  void UpdateFrameInfo(const FrameInfo& frame_info);
  // content_offset is in dip.
  float content_offset() const { return frame_info_.content_offset; }
  // Returns the accumulated horizontal content offset in device pixels from
  // this view and all of its ancestors.
  float GetTotalContentOffsetX() const;
  void set_content_offset_x(float content_offset_x);
  gfx::SizeF viewport_size() const { return frame_info_.viewport_size; }

  // Returns the window at the root of this hierarchy, or |null|
  // if disconnected.
  virtual WindowAndroid* GetWindowAndroid() const;

  // Virtual for testing.
  virtual float GetDipScale();

  cc::slim::Layer* GetLayer() const;
  void SetLayer(scoped_refptr<cc::slim::Layer> layer);

  void SetDelegate(jni_zero::JavaRef<JViewAndroidDelegate> delegate);

  // Gets (creates one if not present) Java object of the EventForwarder
  // for a view tree in the view hierarchy including this node.
  // Only one instance per the view tree is allowed.
  jni_zero::ScopedJavaLocalRef<JEventForwarder> GetEventForwarder();

  // Adds a child to this view.
  void AddChild(ViewAndroid* child);

  // Moves the give child ViewAndroid to the front of the list so that it can be
  // the first responder of events.
  void MoveToFront(ViewAndroid* child);
  // Moves the given child ViewAndroid to the back of the list so that any other
  // view may respond to events first.
  void MoveToBack(ViewAndroid* child);

  // Detaches this view from its parent.
  void RemoveFromParent();

  bool HasFocus();
  void RequestFocus();

  // Pass necessary |jdrop_data| to build Android ClipData for drag and drop.
  // |jshadow_image| is a bitmap presentation of the shadow image to be used
  // for dragging.
  // |cursor_offset_x| is the x offset of the cursor w.r.t. to top-left corner
  // of the drag-image.
  // |cursor_offset_y| is the y offset of the cursor w.r.t. to top-left corner
  // of the drag-image.
  // |drag_obj_rect_width| is the width of the drag object.
  // |drag_obj_rect_height| is the height of the drag object.
  bool StartDragAndDrop(jni_zero::JavaRef<JBitmap> jshadow_image,
                        jni_zero::JavaRef<JDropDataAndroid> jdrop_data,
                        int32_t cursor_offset_x,
                        int32_t cursor_offset_y,
                        int32_t drag_obj_rect_width,
                        int32_t drag_obj_rect_height);

  gfx::Size GetPhysicalBackingSize() const;
  gfx::Size GetSizeDIPs() const;
  gfx::Size GetSizeDevicePx() const;

  // |width| and |height| are in device pixels.
  void OnSizeChanged(int width, int height);
  // |deadline_override| if not nullopt will be used as the cc::DeadlinePolicy
  // timeout for this resize.
  void OnPhysicalBackingSizeChanged(
      const gfx::Size& size,
      std::optional<base::TimeDelta> deadline_override = std::nullopt);
  void OnCursorChanged(const Cursor& cursor);
  void NotifyHoverActionStylusWritable(bool stylus_writable);
  void OnBackgroundColorChanged(unsigned int color);
  void OnControlsChanged(float top_controls_offset,
                         float top_content_offset,
                         float top_controls_min_height_offset,
                         float bottom_controls_offset,
                         float bottom_controls_min_height_offset);
  void OnBrowserControlsHeightChanged();
  // |current_scroll_ratio| is the ratio of vertical scroll in [0, 1] range.
  // Scroll at top of page is 0, and bottom of page is 1. It is defined as 0
  // if page is not scrollable, though this should not be called in that case.
  void OnVerticalScrollDirectionChanged(bool direction_up,
                                        float current_scroll_ratio);
  // Forwards a browser controls snap hint from the renderer. |action| is a
  // cc::BrowserControlsSnapHint::Action and |slowness| is in [0, 1].
  void OnBrowserControlsSnapHintChanged(int action,
                                        float slowness,
                                        bool is_scroll_end_or_inertial);
  void OnControlsResizeViewChanged(bool controls_resize_view);
  void DispatchWindowPositionChange();

  // Gets the Visual Viewport inset to apply in physical pixels.
  int GetViewportInsetBottom();

  ScopedAnchorView AcquireAnchorView();
  void SetAnchorRect(jni_zero::JavaRef<JView> anchor, const gfx::RectF& bounds);

  // Returns where `point_dip` is in the container view (see
  // GetContainerView()), in physical pixels. `point_dip` is in DIPs from the
  // top left of the viewport. The container view also covers the top controls
  // and any UI on the left side, so the viewport is offset in it: vertically
  // by content_offset() and horizontally by GetTotalContentOffsetX().
  gfx::PointF ViewportDipToContainerPx(const gfx::PointF& point_dip);

  // This may return null.
  jni_zero::ScopedJavaLocalRef<JView> GetContainerView();

  // Returns the location of the container view in physical pixels. Must be
  // called on the UI thread.
  gfx::Point GetLocationOfContainerViewInWindow();

  // Returns the location of the point relative to screen coordinates in pixels.
  // Must be called on the UI thread.
  gfx::PointF GetLocationOnScreen(float x, float y);

  // ViewAndroid does not own |observer|s.
  void AddObserver(ViewAndroidObserver* observer);
  void RemoveObserver(ViewAndroidObserver* observer);

  void RequestDisallowInterceptTouchEvent();
  void RequestUnbufferedDispatch(const MotionEventAndroid& event);

  void SetTooltip(const std::u16string& text);

  void SetTooltipFromKeyboard(const std::u16string& text,
                              const gfx::Rect& bounds);

  void ClearTooltipFromKeyboard();

  void SetCopyOutputCallback(CopyViewCallback callback);
  // Return the CopyOutputRequest back if view cannot perform readback.
  std::unique_ptr<viz::CopyOutputRequest> MaybeRequestCopyOfView(
      std::unique_ptr<viz::CopyOutputRequest> request);

  void SetHitTestCallback(HitTestCallback callback);

  void set_event_handler(EventHandlerAndroid* handler) {
    event_handler_ = handler;
  }

  ViewAndroid* parent() const { return parent_; }

  bool OnTouchEventForTesting(const MotionEventAndroid& event) {
    return OnTouchEvent(event);
  }

  void NotifyVirtualKeyboardOverlayRect(const gfx::Rect& keyboard_rect);

  void SetLayoutForTesting(int x, int y, int width, int height);

  EventForwarder* event_forwarder() { return event_forwarder_.get(); }

  size_t GetChildrenCountForTesting() const;

  const ViewAndroid* GetTopMostChildForTesting() const;

  void SetIsHitTestEligible(bool is_hit_test_eligible) {
    is_hit_test_eligible_ = is_hit_test_eligible;
  }

  // Checks whether the view is eligible for a Check Hit. This checks the
  // visibility of the view so that we make sure that we do not send a touch
  // event to a prerendered (and hidden) view.
  bool IsCheckHitEligible() const;

  void ReportScrollJankStats(uint32_t total_frames, uint32_t janky_frames);

 protected:
  void RemoveAllChildren(bool attached_to_window);

  void OnPointerLockRelease();

  raw_ptr<ViewAndroid> parent_;

 private:
  FRIEND_TEST_ALL_PREFIXES(ViewAndroidBoundsTest, MatchesViewInFront);
  FRIEND_TEST_ALL_PREFIXES(ViewAndroidBoundsTest, MatchesViewArea);
  FRIEND_TEST_ALL_PREFIXES(ViewAndroidBoundsTest, MatchesViewAfterMove);
  FRIEND_TEST_ALL_PREFIXES(ViewAndroidBoundsTest,
                           MatchesViewSizeOfkMatchParent);
  FRIEND_TEST_ALL_PREFIXES(ViewAndroidBoundsTest, MatchesViewsWithOffset);
  FRIEND_TEST_ALL_PREFIXES(ViewAndroidBoundsTest, OnSizeChanged);
  friend class EventForwarder;
  friend class ViewAndroidBoundsTest;
  friend class WindowAndroid;

  bool OnDragEvent(const DragEventAndroid& event);
  bool OnTouchEvent(const MotionEventAndroid& event);
  bool OnMouseEvent(const MotionEventAndroid& event);
  bool OnMouseWheelEvent(const MotionEventAndroid& event);
  bool OnGestureEvent(const GestureEventAndroid& event);
  bool OnGenericMotionEvent(const MotionEventAndroid& event);
  bool OnKeyUp(const KeyEventAndroid& event);
  bool DispatchKeyEvent(const KeyEventAndroid& event);
  bool ScrollBy(float delta_x, float delta_y);
  bool ScrollTo(float x, float y);

  void RemoveChild(ViewAndroid* child);

  void OnAttachedToWindow();
  void OnDetachedFromWindow();
  void NotifyContentOffsetXChanged();

  template <typename E>
  using EventHandlerCallback =
      const base::RepeatingCallback<bool(EventHandlerAndroid*, const E&)>;
  template <typename E>
  bool HitTest(EventHandlerCallback<E> handler_callback,
               const E& event,
               const gfx::PointF& point);

  static bool SendDragEventToHandler(EventHandlerAndroid* handler,
                                     const DragEventAndroid& event);
  static bool SendTouchEventToHandler(EventHandlerAndroid* handler,
                                      const MotionEventAndroid& event);
  static bool SendMouseEventToHandler(EventHandlerAndroid* handler,
                                      const MotionEventAndroid& event);
  static bool SendMouseWheelEventToHandler(EventHandlerAndroid* handler,
                                           const MotionEventAndroid& event);
  static bool SendGestureEventToHandler(EventHandlerAndroid* handler,
                                        const GestureEventAndroid& event);

  bool has_event_forwarder() const { return !!event_forwarder_; }

  bool match_parent() const { return layout_type_ == LayoutType::kMatchParent; }

  // Checks if there is any event forwarder in any node up to root.
  static bool RootPathHasEventForwarder(ViewAndroid* view);

  // Checks if there is any event forwarder in the node paths down to
  // each leaf of subtree.
  static bool SubtreeHasEventForwarder(ViewAndroid* view);

  void OnSizeChangedInternal(const gfx::Size& size_device_px);
  void DispatchOnSizeChanged();

  // Returns the Java delegate for this view. This is used to delegate work
  // up to the embedding view (or the embedder that can deal with the
  // implementation details).
  jni_zero::ScopedJavaLocalRef<JViewAndroidDelegate> GetViewAndroidDelegate(
      JNIEnv* env) const;

  // Supports safe traversal of `children_` during synchronous mutations (e.g.
  // child addition, removal, or reordering during event dispatch). Active
  // iterators register themselves in `active_iters_` so mutating operations can
  // update them in-place, preventing UAF and iterator invalidation.
  class ScopedChildrenIter : public base::SafeLinkNode<ScopedChildrenIter> {
   public:
    enum class IterationType {
      kForward,
      kReverse,
    };
    explicit ScopedChildrenIter(ViewAndroid* view,
                                IterationType type = IterationType::kForward);
    ~ScopedChildrenIter();
    ScopedChildrenIter(const ScopedChildrenIter&) = delete;
    ScopedChildrenIter& operator=(const ScopedChildrenIter&) = delete;

    // Returns the next element, or nullptr if there are no more elements.
    // Always called *after* the previous element has been processed, so the
    // loop body is free to mutate `children_` in between.
    ViewAndroid* GetNext();

   private:
    friend class ViewAndroid;

    // Called from `~ViewAndroid` to detach iterators that outlive their view.
    void ViewDestroyed();

    raw_ptr<ViewAndroid> view_;
    IterationType type_;
    std::list<raw_ptr<ViewAndroid>>::iterator it_;
  };

  // Safely advances any active iterators currently pointing to `child_it`
  // before a mutation (e.g. Remove, MoveToFront) changes the list.
  void StepIteratorsOver(std::list<raw_ptr<ViewAndroid>>::iterator child_it);

  std::list<raw_ptr<ViewAndroid>> children_;

  // Tracks all active iterators traversing the `children_` list, allowing
  // real-time updates when the list structure changes (e.g. RemoveChild).
  base::SafeLinkedList<ScopedChildrenIter> active_iters_;

  base::ObserverList<ViewAndroidObserver>::Unchecked observer_list_;
  scoped_refptr<cc::slim::Layer> layer_;

  raw_ptr<EventHandlerAndroid> event_handler_ = nullptr;  // Not owned

  // Basic view layout information. Used to do hit testing deciding whether
  // the passed events should be processed by the view. Unit in DIP.
  gfx::Rect bounds_dips_;

  // Same as above, but before dividing by the device scale factor.
  gfx::Rect bounds_device_px_;

  const LayoutType layout_type_;

  // In physical pixel.
  gfx::Size physical_size_;

  FrameInfo frame_info_;

  // Left content offset in device pixels.
  float content_offset_x_ = 0.f;

  std::unique_ptr<EventForwarder> event_forwarder_;

  // Copy output of View rather than window.
  CopyViewCallback copy_view_callback_;

  // Conducts additional HitTest check to determine if a HitTest can actually
  // be sent to the view.
  HitTestCallback hit_test_callback_;

  bool controls_resize_view_ = false;
  bool has_delegate_ = false;

  // Whether the view is showing. This is used to check if the view is eligible
  // for a Check Hit.
  // TODO(crbug.com/442832509): Replace this temporary fix in favor of
  // a more clean solution by checking the existence of the parent for the view.
  bool is_hit_test_eligible_ = false;
};

}  // namespace ui

#endif  // UI_ANDROID_VIEW_ANDROID_H_
