// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/view_android.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/containers/adapters.h"
#include "base/memory/raw_ptr.h"
#include "cc/slim/layer.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "skia/ext/image_operations.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/android/event_forwarder.h"
#include "ui/android/ui_android_features.h"
#include "ui/android/window_android.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/layout.h"
#include "ui/events/android/drag_event_android.h"
#include "ui/events/android/event_handler_android.h"
#include "ui/events/android/gesture_event_android.h"
#include "ui/events/android/key_event_android.h"
#include "ui/events/android/motion_event_android.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_android_jni_headers/ViewAndroidDelegate_jni.h"

namespace ui {

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

ViewAndroid::ScopedAnchorView::ScopedAnchorView(
    JNIEnv* env,
    JavaRef<JView> jview,
    JavaRef<JViewAndroidDelegate> jdelegate) {
  // If there's a view, then we need a delegate to remove it.
  CHECK(!jdelegate.is_null() || jview.is_null(), base::NotFatalUntil::M163);
  if (jview.is_null()) {
    return;
  }
  has_view_ = true;
  // TODO(jinsukkim): Following weak refs can be cast to strong refs which
  //     cannot be garbage-collected and leak memory. Rewrite not to use them.
  //     see comments in crrev.com/2103243002.
  Java_ViewAndroidDelegate_onNativeSetDelegate(
      env, reinterpret_cast<intptr_t>(this), jdelegate);
  Java_ViewAndroidDelegate_onNativeSetView(
      env, reinterpret_cast<intptr_t>(this), jview);
}

ViewAndroid::ScopedAnchorView::ScopedAnchorView() {}

ViewAndroid::ScopedAnchorView::ScopedAnchorView(ScopedAnchorView&& other) {
  TransferViewAndDelegateFrom(other);
}

ViewAndroid::ScopedAnchorView& ViewAndroid::ScopedAnchorView::operator=(
    ScopedAnchorView&& other) {
  if (this != &other) {
    TransferViewAndDelegateFrom(other);
  }
  return *this;
}

ViewAndroid::ScopedAnchorView::~ScopedAnchorView() {
  Reset();
}

void ViewAndroid::ScopedAnchorView::Reset() {
  if (!has_view_) {
    return;
  }
  has_view_ = false;
  JNIEnv* env = AttachCurrentThread();
  const ScopedJavaLocalRef<JView> view =
      Java_ViewAndroidDelegate_getView(env, reinterpret_cast<intptr_t>(this));
  const ScopedJavaLocalRef<JViewAndroidDelegate> delegate =
      Java_ViewAndroidDelegate_getDelegate(env,
                                           reinterpret_cast<intptr_t>(this));
  if (!view.is_null() && !delegate.is_null()) {
    Java_ViewAndroidDelegate_removeView(env, delegate, view);
  }
  Java_ViewAndroidDelegate_onNativeReset(env, reinterpret_cast<intptr_t>(this));
}

ScopedJavaLocalRef<JView> ViewAndroid::ScopedAnchorView::view() const {
  if (!has_view_) {
    return nullptr;
  }
  JNIEnv* env = AttachCurrentThread();
  return Java_ViewAndroidDelegate_getView(env,
                                          reinterpret_cast<intptr_t>(this));
}

void ViewAndroid::ScopedAnchorView::TransferViewAndDelegateFrom(
    ScopedAnchorView& other) {
  Reset();
  if (!other.has_view_) {
    return;
  }
  has_view_ = true;
  other.has_view_ = false;

  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JViewAndroidDelegate> other_delegate =
      Java_ViewAndroidDelegate_getDelegate(env,
                                           reinterpret_cast<intptr_t>(&other));
  ScopedJavaLocalRef<JView> other_view =
      Java_ViewAndroidDelegate_getView(env, reinterpret_cast<intptr_t>(&other));

  Java_ViewAndroidDelegate_onNativeSetDelegate(
      env, reinterpret_cast<intptr_t>(this), other_delegate);
  Java_ViewAndroidDelegate_onNativeSetView(
      env, reinterpret_cast<intptr_t>(this), other_view);

  Java_ViewAndroidDelegate_onNativeReset(env,
                                         reinterpret_cast<intptr_t>(&other));
}

ViewAndroid::ViewAndroid(LayoutType layout_type)
    : parent_(nullptr), layout_type_(layout_type) {}

ViewAndroid::ViewAndroid() : ViewAndroid(LayoutType::kNormal) {}

ViewAndroid::~ViewAndroid() {
  while (!active_iters_.empty()) {
    active_iters_.head()->value()->ViewDestroyed();
  }
  RemoveAllChildren(GetWindowAndroid() != nullptr);
  observer_list_.Notify(&ViewAndroidObserver::OnViewAndroidDestroyed);
  observer_list_.Clear();
  RemoveFromParent();
  if (has_delegate_) {
    Java_ViewAndroidDelegate_onNativeReset(AttachCurrentThread(),
                                           reinterpret_cast<intptr_t>(this));
  }
}

void ViewAndroid::SetDelegate(JavaRef<JViewAndroidDelegate> delegate) {
  // A ViewAndroid may have its own delegate or otherwise will use the next
  // available parent's delegate.
  if (delegate.is_null()) {
    if (has_delegate_) {
      has_delegate_ = false;
      Java_ViewAndroidDelegate_onNativeReset(AttachCurrentThread(),
                                             reinterpret_cast<intptr_t>(this));
    }
  } else {
    has_delegate_ = true;
    Java_ViewAndroidDelegate_onNativeSetDelegate(
        AttachCurrentThread(), reinterpret_cast<intptr_t>(this), delegate);
  }
  observer_list_.Notify(&ViewAndroidObserver::OnDelegateSet);
}

void ViewAndroid::UpdateFrameInfo(const FrameInfo& frame_info) {
  frame_info_ = frame_info;
}

float ViewAndroid::GetDipScale() {
  return ui::GetScaleFactorForNativeView(this);
}

ScopedJavaLocalRef<JEventForwarder> ViewAndroid::GetEventForwarder() {
  if (!event_forwarder_) {
    DCHECK(!RootPathHasEventForwarder(parent_))
        << "The view tree path already has an event forwarder.";
    DCHECK(!SubtreeHasEventForwarder(this))
        << "The view tree path already has an event forwarder.";
    event_forwarder_.reset(new EventForwarder(this));
  }
  return event_forwarder_->GetOrCreateJavaObject(AttachCurrentThread());
}

void ViewAndroid::AddChild(ViewAndroid* child) {
  CHECK(child, base::NotFatalUntil::M163);
  CHECK(!std::ranges::contains(children_, child), base::NotFatalUntil::M163);
  DCHECK(!RootPathHasEventForwarder(this) || !SubtreeHasEventForwarder(child))
      << "Some view tree path will have more than one event forwarder "
         "if the child is added.";

  // Detach first since RemoveFromParent() may be reentrant.
  if (child->parent_) {
    child->RemoveFromParent();
  }
  children_.push_back(child);
  child->parent_ = this;

  // Empty physical backing size need not propagating down since it can
  // accidentally overwrite the valid ones in the children.
  if (!physical_size_.IsEmpty()) {
    child->OnPhysicalBackingSizeChanged(physical_size_);
  }

  child->OnControlsResizeViewChanged(controls_resize_view_);

  // Empty view size also need not propagating down in order to prevent
  // spurious events with empty size from being sent down.
  if (child->match_parent() && !bounds_device_px_.IsEmpty() &&
      child->GetSizeDevicePx() != bounds_device_px_.size()) {
    child->OnSizeChangedInternal(bounds_device_px_.size());
    child->DispatchOnSizeChanged();
  }

  if (GetTotalContentOffsetX() != 0.f) {
    child->NotifyContentOffsetXChanged();
  }

  if (GetWindowAndroid()) {
    child->OnAttachedToWindow();
  }
}

// static
bool ViewAndroid::RootPathHasEventForwarder(ViewAndroid* view) {
  while (view) {
    if (view->has_event_forwarder()) {
      return true;
    }
    view = view->parent_;
  }

  return false;
}

// static
bool ViewAndroid::SubtreeHasEventForwarder(ViewAndroid* view) {
  if (view->has_event_forwarder()) {
    return true;
  }

  for (ScopedChildrenIter it(view); ViewAndroid* child = it.GetNext();) {
    if (SubtreeHasEventForwarder(child)) {
      return true;
    }
  }
  return false;
}

void ViewAndroid::MoveToFront(ViewAndroid* child) {
  CHECK(child, base::NotFatalUntil::M163);
  auto it = std::ranges::find(children_, child);
  CHECK(it != children_.end());

  // Top element is placed at the end of the list.
  if (*it != children_.back()) {
    StepIteratorsOver(it);
    children_.splice(children_.end(), children_, it);
  }
}

void ViewAndroid::MoveToBack(ViewAndroid* child) {
  CHECK(child, base::NotFatalUntil::M163);
  auto it = std::ranges::find(children_, child);
  CHECK(it != children_.end());

  // Bottom element is placed at the beginning of the list.
  if (*it != children_.front()) {
    StepIteratorsOver(it);
    children_.splice(children_.begin(), children_, it);
  }
}

void ViewAndroid::RemoveFromParent() {
  if (parent_) {
    parent_->RemoveChild(this);
  }
}

ViewAndroid::ScopedAnchorView ViewAndroid::AcquireAnchorView() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return ViewAndroid::ScopedAnchorView();
  }

  return ViewAndroid::ScopedAnchorView(env, delegate->acquireView(env),
                                       delegate);
}

void ViewAndroid::SetAnchorRect(JavaRef<JView> anchor,
                                const gfx::RectF& bounds_dip) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }

  const gfx::PointF origin_px = ViewportDipToContainerPx(bounds_dip.origin());
  int left_margin = std::round(origin_px.x());
  int top_margin = std::round(origin_px.y());
  const gfx::RectF bounds_px = gfx::ScaleRect(bounds_dip, GetDipScale());
  Java_ViewAndroidDelegate_setViewPosition(
      env, delegate, anchor, bounds_px.x(), bounds_px.y(), bounds_px.width(),
      bounds_px.height(), left_margin, top_margin);
}

gfx::PointF ViewAndroid::ViewportDipToContainerPx(
    const gfx::PointF& point_dip) {
  const float dip_scale = GetDipScale();
  // GetTotalContentOffsetX() is in physical pixels.
  const float x_px = GetTotalContentOffsetX() + point_dip.x() * dip_scale;
  // Note that content_offset() is in CSS scale and `point_dip` is in DIP scale
  // (i.e., CSS pixels * page scale factor), but the height of browser control
  // is not affected by page scale factor. Thus, content_offset() in CSS scale
  // is also in DIP scale.
  const float y_px = (content_offset() + point_dip.y()) * dip_scale;
  return gfx::PointF(x_px, y_px);
}

ScopedJavaLocalRef<JView> ViewAndroid::GetContainerView() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return nullptr;
  }

  return Java_ViewAndroidDelegate_getContainerView(env, delegate);
}

namespace {

gfx::Point JavaIntPairToPoint(JNIEnv* env, JavaRef<jintArray> j_location) {
  CHECK(j_location);
  std::array<jint, 2> location = {0, 0};
  const auto expected_len = static_cast<jsize>(location.size());
  CHECK_EQ(env->GetArrayLength(j_location.obj()), expected_len);
  env->GetIntArrayRegion(j_location.obj(), 0, expected_len, location.data());
  jni_zero::CheckException(env);
  return gfx::Point(location[0], location[1]);
}

}  // namespace

gfx::Point ViewAndroid::GetLocationOfContainerViewInWindow() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return gfx::Point();
  }

  return JavaIntPairToPoint(
      env, Java_ViewAndroidDelegate_getLocationOfContainerViewInWindow(
               env, delegate));
}

gfx::PointF ViewAndroid::GetLocationOnScreen(float x, float y) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return gfx::PointF(x, y);
  }

  const gfx::Point location = JavaIntPairToPoint(
      env, Java_ViewAndroidDelegate_getLocationOnScreen(env, delegate));
  return gfx::PointF(x + location.x(), y + location.y());
}

void ViewAndroid::RemoveAllChildren(bool attached_to_window) {
  while (!children_.empty()) {
    ViewAndroid* child = children_.front();
    if (attached_to_window) {
      child->OnDetachedFromWindow();
    }
    // If the callback destroyed, unlinked, or reparented `child`, it is no
    // longer in `children_` and must not be dereferenced.
    auto it = std::ranges::find(children_, child);
    if (it != children_.end()) {
      CHECK_EQ(child->parent_, this);
      const bool had_parent_offset_x = GetTotalContentOffsetX() != 0.f;
      child->parent_ = nullptr;
      StepIteratorsOver(it);
      children_.erase(it);
      if (had_parent_offset_x) {
        child->NotifyContentOffsetXChanged();
      }
    }
  }
}

void ViewAndroid::RemoveChild(ViewAndroid* child) {
  CHECK(child, base::NotFatalUntil::M163);
  CHECK_EQ(child->parent_, this, base::NotFatalUntil::M163);

  if (GetWindowAndroid()) {
    child->OnDetachedFromWindow();
  }
  std::list<raw_ptr<ViewAndroid>>::iterator it =
      std::ranges::find(children_, child);
  CHECK(it != children_.end());

  const bool had_parent_offset_x = GetTotalContentOffsetX() != 0.f;
  StepIteratorsOver(it);
  children_.erase(it);
  child->parent_ = nullptr;
  if (had_parent_offset_x) {
    child->NotifyContentOffsetXChanged();
  }
}

void ViewAndroid::AddObserver(ViewAndroidObserver* observer) {
  observer_list_.AddObserver(observer);
}

void ViewAndroid::RemoveObserver(ViewAndroidObserver* observer) {
  observer_list_.RemoveObserver(observer);
}

void ViewAndroid::RequestDisallowInterceptTouchEvent() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_requestDisallowInterceptTouchEvent(env, delegate);
}

void ViewAndroid::RequestUnbufferedDispatch(const MotionEventAndroid& event) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_requestUnbufferedDispatch(env, delegate,
                                                     event.GetJavaObject());
}

void ViewAndroid::SetTooltip(const std::u16string& text) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_setTooltipText(env, delegate, text);
}

void ViewAndroid::SetTooltipFromKeyboard(const std::u16string& text,
                                         const gfx::Rect& bounds) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_setTooltipFromKeyboard(env, delegate, text);
}

void ViewAndroid::ClearTooltipFromKeyboard() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_clearTooltipFromKeyboard(env, delegate);
}

void ViewAndroid::SetCopyOutputCallback(CopyViewCallback callback) {
  copy_view_callback_ = std::move(callback);
}

void ViewAndroid::SetHitTestCallback(HitTestCallback callback) {
  hit_test_callback_ = std::move(callback);
}

// If view does not support copy request, return back the request.
std::unique_ptr<viz::CopyOutputRequest> ViewAndroid::MaybeRequestCopyOfView(
    std::unique_ptr<viz::CopyOutputRequest> request) {
  if (copy_view_callback_.is_null()) {
    return request;
  }
  copy_view_callback_.Run(std::move(request));
  return nullptr;
}

void ViewAndroid::OnAttachedToWindow() {
  observer_list_.Notify(&ViewAndroidObserver::OnAttachedToWindow);
  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->OnAttachedToWindow();
  }
}

void ViewAndroid::OnDetachedFromWindow() {
  observer_list_.Notify(&ViewAndroidObserver::OnDetachedFromWindow);
  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->OnDetachedFromWindow();
  }
}

float ViewAndroid::GetTotalContentOffsetX() const {
  float offset_x = 0.f;
  for (const ViewAndroid* view = this; view; view = view->parent_) {
    offset_x += view->content_offset_x_;
  }
  return offset_x;
}

void ViewAndroid::set_content_offset_x(float content_offset_x) {
  if (content_offset_x_ == content_offset_x) {
    return;
  }
  content_offset_x_ = content_offset_x;
  NotifyContentOffsetXChanged();
}

void ViewAndroid::NotifyContentOffsetXChanged() {
  observer_list_.Notify(&ViewAndroidObserver::OnContentOffsetXChanged);
  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->NotifyContentOffsetXChanged();
  }
}

WindowAndroid* ViewAndroid::GetWindowAndroid() const {
  return parent_ ? parent_->GetWindowAndroid() : nullptr;
}

ScopedJavaLocalRef<JViewAndroidDelegate> ViewAndroid::GetViewAndroidDelegate(
    JNIEnv* env) const {
  if (has_delegate_) {
    ScopedJavaLocalRef<JViewAndroidDelegate> delegate =
        Java_ViewAndroidDelegate_getDelegate(env,
                                             reinterpret_cast<intptr_t>(this));
    if (!delegate.is_null()) {
      return delegate;
    }
  }

  return parent_ ? parent_->GetViewAndroidDelegate(env) : nullptr;
}

cc::slim::Layer* ViewAndroid::GetLayer() const {
  return layer_.get();
}

void ViewAndroid::SetLayer(scoped_refptr<cc::slim::Layer> layer) {
  layer_ = std::move(layer);
}

bool ViewAndroid::HasFocus() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return false;
  }
  return Java_ViewAndroidDelegate_hasFocus(env, delegate);
}

void ViewAndroid::RequestFocus() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_requestFocus(env, delegate);
}

bool ViewAndroid::StartDragAndDrop(JavaRef<JBitmap> jshadow_image,
                                   JavaRef<JDropDataAndroid> jdrop_data,
                                   int32_t cursor_offset_x,
                                   int32_t cursor_offset_y,
                                   int32_t drag_obj_rect_width,
                                   int32_t drag_obj_rect_height) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return false;
  }
  WindowAndroid* window_android = GetWindowAndroid();
  return Java_ViewAndroidDelegate_startDragAndDrop(
      env, delegate, jshadow_image, jdrop_data,
      window_android ? window_android->GetJavaObject() : nullptr,
      cursor_offset_x, cursor_offset_y, drag_obj_rect_width,
      drag_obj_rect_height);
}

void ViewAndroid::OnCursorChanged(const Cursor& cursor) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  if (cursor.type() == mojom::CursorType::kCustom) {
    SkBitmap bitmap = cursor.custom_bitmap();
    gfx::Point hotspot = cursor.custom_hotspot();
    if (bitmap.drawsNothing()) {
      Java_ViewAndroidDelegate_onCursorChanged(
          env, delegate, static_cast<int>(mojom::CursorType::kPointer));
      return;
    }
    // Android's PointerIcon.create() renders raw pixels without a scale
    // factor, so rescale the bitmap and hotspot to the view's DIP scale.
    float dip_scale = GetDipScale();
    if (!std::isfinite(dip_scale) || dip_scale <= 0.f) {
      dip_scale = 1.f;
    }
    const float rescale = dip_scale / cursor.image_scale_factor();
    if (!std::isfinite(rescale) || rescale <= 0.f) {
      Java_ViewAndroidDelegate_onCursorChanged(
          env, delegate, static_cast<int>(mojom::CursorType::kPointer));
      return;
    }
    if (rescale != 1.f) {
      const gfx::Size scaled_size = gfx::ScaleToCeiledSize(
          gfx::Size(bitmap.width(), bitmap.height()), rescale);
      if (scaled_size.IsEmpty()) {
        Java_ViewAndroidDelegate_onCursorChanged(
            env, delegate, static_cast<int>(mojom::CursorType::kPointer));
        return;
      }
      bitmap = skia::ImageOperations::Resize(
          bitmap, skia::ImageOperations::RESIZE_BETTER, scaled_size.width(),
          scaled_size.height());
      if (bitmap.drawsNothing()) {
        Java_ViewAndroidDelegate_onCursorChanged(
            env, delegate, static_cast<int>(mojom::CursorType::kPointer));
        return;
      }
      hotspot = gfx::ScaleToRoundedPoint(hotspot, rescale);
      hotspot.SetToMin(gfx::Point(bitmap.width() - 1, bitmap.height() - 1));
      hotspot.SetToMax(gfx::Point(0, 0));
    }
    ScopedJavaLocalRef<JBitmap> java_bitmap = gfx::ConvertToJavaBitmap(bitmap);
    Java_ViewAndroidDelegate_onCursorChangedToCustom(env, delegate, java_bitmap,
                                                     hotspot.x(), hotspot.y());
  } else {
    Java_ViewAndroidDelegate_onCursorChanged(env, delegate,
                                             static_cast<int>(cursor.type()));
  }
}

void ViewAndroid::NotifyHoverActionStylusWritable(bool stylus_writable) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_notifyHoverActionStylusWritable(env, delegate,
                                                           stylus_writable);
}

void ViewAndroid::OnBackgroundColorChanged(unsigned int color) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_onBackgroundColorChanged(env, delegate, color);
}

void ViewAndroid::OnControlsChanged(float top_controls_offset,
                                    float top_content_offset,
                                    float top_controls_min_height_offset,
                                    float bottom_controls_offset,
                                    float bottom_controls_min_height_offset) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_onControlsChanged(
      env, delegate, std::round(top_controls_offset),
      std::round(top_content_offset),
      std::round(top_controls_min_height_offset),
      std::round(bottom_controls_offset),
      std::round(bottom_controls_min_height_offset));
}

int ViewAndroid::GetViewportInsetBottom() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return 0;
  }
  return Java_ViewAndroidDelegate_getViewportInsetBottom(env, delegate);
}

void ViewAndroid::OnBrowserControlsHeightChanged() {
  if (event_handler_) {
    event_handler_->OnBrowserControlsHeightChanged();
  }
  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->match_parent()) {
      child->OnBrowserControlsHeightChanged();
    }
  }
}

void ViewAndroid::OnVerticalScrollDirectionChanged(bool direction_up,
                                                   float current_scroll_ratio) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_onVerticalScrollDirectionChanged(
      env, delegate, direction_up, current_scroll_ratio);
}

void ViewAndroid::OnBrowserControlsSnapHintChanged(
    int action,
    float slowness,
    bool is_scroll_end_or_inertial) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_onBrowserControlsSnapHintChanged(
      env, delegate, action, slowness, is_scroll_end_or_inertial);
}

void ViewAndroid::OnSizeChanged(int width, int height) {
  // Match-parent view must not receive size events.
  CHECK(!match_parent(), base::NotFatalUntil::M163);

  gfx::Size size_device_px(width, height);

  if (bounds_device_px_.size() == size_device_px) {
    return;
  }

  OnSizeChangedInternal(size_device_px);

  // Signal resize event after all the views in the tree get the updated size.
  DispatchOnSizeChanged();
}

void ViewAndroid::OnSizeChangedInternal(const gfx::Size& size_device_px) {
  if (bounds_device_px_.size() == size_device_px) {
    return;
  }

  bounds_device_px_.set_size(size_device_px);

  float scale = GetDipScale();
  bounds_dips_.set_size(gfx::Size(std::ceil(size_device_px.width() / scale),
                                  std::ceil(size_device_px.height() / scale)));

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->match_parent()) {
      child->OnSizeChangedInternal(size_device_px);
    }
  }
}

void ViewAndroid::DispatchOnSizeChanged() {
  if (event_handler_) {
    event_handler_->OnSizeChanged();
  }
  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->match_parent()) {
      child->DispatchOnSizeChanged();
    }
  }
}

void ViewAndroid::OnPhysicalBackingSizeChanged(
    const gfx::Size& size,
    std::optional<base::TimeDelta> deadline_override) {
  if (physical_size_ == size) {
    return;
  }
  physical_size_ = size;
  if (event_handler_) {
    event_handler_->OnPhysicalBackingSizeChanged(deadline_override);
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->OnPhysicalBackingSizeChanged(size, deadline_override);
  }
}

void ViewAndroid::OnControlsResizeViewChanged(bool controls_resize_view) {
  if (controls_resize_view == controls_resize_view_) {
    return;
  }
  controls_resize_view_ = controls_resize_view;
  if (event_handler_) {
    event_handler_->OnControlsResizeViewChanged();
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->OnControlsResizeViewChanged(controls_resize_view);
  }
}

void ViewAndroid::DispatchWindowPositionChange() {
  if (event_handler_) {
    event_handler_->OnWindowPositionChanged();
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->DispatchWindowPositionChange();
  }
}

gfx::Size ViewAndroid::GetPhysicalBackingSize() const {
  return physical_size_;
}

gfx::Size ViewAndroid::GetSizeDIPs() const {
  return bounds_dips_.size();
}

gfx::Size ViewAndroid::GetSizeDevicePx() const {
  return bounds_device_px_.size();
}

bool ViewAndroid::OnDragEvent(const DragEventAndroid& event) {
  return HitTest(base::BindRepeating(&ViewAndroid::SendDragEventToHandler),
                 event, event.location());
}

// static
bool ViewAndroid::SendDragEventToHandler(EventHandlerAndroid* handler,
                                         const DragEventAndroid& event) {
  return handler->OnDragEvent(event);
}

bool ViewAndroid::OnTouchEvent(const MotionEventAndroid& event) {
  return HitTest(base::BindRepeating(&ViewAndroid::SendTouchEventToHandler),
                 event, event.GetPoint());
}

// static
bool ViewAndroid::SendTouchEventToHandler(EventHandlerAndroid* handler,
                                          const MotionEventAndroid& event) {
  return handler->OnTouchEvent(event);
}

bool ViewAndroid::OnMouseEvent(const MotionEventAndroid& event) {
  return HitTest(base::BindRepeating(&ViewAndroid::SendMouseEventToHandler),
                 event, event.GetPoint());
}

// static
bool ViewAndroid::SendMouseEventToHandler(EventHandlerAndroid* handler,
                                          const MotionEventAndroid& event) {
  return handler->OnMouseEvent(event);
}

bool ViewAndroid::OnMouseWheelEvent(const MotionEventAndroid& event) {
  return HitTest(
      base::BindRepeating(&ViewAndroid::SendMouseWheelEventToHandler), event,
      event.GetPoint());
}

// static
bool ViewAndroid::SendMouseWheelEventToHandler(
    EventHandlerAndroid* handler,
    const MotionEventAndroid& event) {
  return handler->OnMouseWheelEvent(event);
}

bool ViewAndroid::OnGestureEvent(const GestureEventAndroid& event) {
  return HitTest(base::BindRepeating(&ViewAndroid::SendGestureEventToHandler),
                 event, event.location());
}

// static
bool ViewAndroid::SendGestureEventToHandler(EventHandlerAndroid* handler,
                                            const GestureEventAndroid& event) {
  return handler->OnGestureEvent(event);
}

bool ViewAndroid::OnGenericMotionEvent(const MotionEventAndroid& event) {
  if (event_handler_ && event_handler_->OnGenericMotionEvent(event)) {
    return true;
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->OnGenericMotionEvent(event)) {
      return true;
    }
  }
  return false;
}

bool ViewAndroid::OnKeyUp(const KeyEventAndroid& event) {
  if (event_handler_ && event_handler_->OnKeyUp(event)) {
    return true;
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->OnKeyUp(event)) {
      return true;
    }
  }
  return false;
}

bool ViewAndroid::DispatchKeyEvent(const KeyEventAndroid& event) {
  if (event_handler_ && event_handler_->DispatchKeyEvent(event)) {
    return true;
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->DispatchKeyEvent(event)) {
      return true;
    }
  }
  return false;
}

bool ViewAndroid::ScrollBy(float delta_x, float delta_y) {
  if (event_handler_ && event_handler_->ScrollBy(delta_x, delta_y)) {
    return true;
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->ScrollBy(delta_x, delta_y)) {
      return true;
    }
  }
  return false;
}

bool ViewAndroid::ScrollTo(float x, float y) {
  if (event_handler_ && event_handler_->ScrollTo(x, y)) {
    return true;
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    if (child->ScrollTo(x, y)) {
      return true;
    }
  }
  return false;
}

void ViewAndroid::NotifyVirtualKeyboardOverlayRect(
    const gfx::Rect& keyboard_rect) {
  if (event_handler_) {
    event_handler_->NotifyVirtualKeyboardOverlayRect(keyboard_rect);
  }

  for (ScopedChildrenIter it(this); ViewAndroid* child = it.GetNext();) {
    child->NotifyVirtualKeyboardOverlayRect(keyboard_rect);
  }
}

template <typename E>
bool ViewAndroid::HitTest(EventHandlerCallback<E> handler_callback,
                          const E& event,
                          const gfx::PointF& point) {
  if (!IsCheckHitEligible()) {
    return false;
  }

  if (event_handler_) {
    if (bounds_dips_.origin().IsOrigin()) {  // (x, y) == (0, 0)
      if (handler_callback.Run(event_handler_.get(), event)) {
        return true;
      }
    } else {
      std::unique_ptr<E> e(event.CreateFor(point));
      if (handler_callback.Run(event_handler_.get(), *e)) {
        return true;
      }
    }
  }

  if (!children_.empty()) {
    gfx::PointF offset_point(point);
    offset_point.Offset(-bounds_dips_.x(), -bounds_dips_.y());
    gfx::Point int_point = gfx::ToFlooredPoint(offset_point);

    // Match from back to front for hit testing.
    for (ScopedChildrenIter it(this,
                               ScopedChildrenIter::IterationType::kReverse);
         ViewAndroid* child = it.GetNext();) {
      bool matched = child->match_parent();
      if (!matched) {
        matched = child->bounds_dips_.Contains(int_point);
      }
      if (matched && child->HitTest(handler_callback, event, offset_point)) {
        return true;
      }
    }
  }
  return false;
}

void ViewAndroid::SetLayoutForTesting(int x, int y, int width, int height) {
  bounds_dips_.SetRect(x, y, width, height);
  bounds_device_px_.SetRect(x, y, width, height);
}

size_t ViewAndroid::GetChildrenCountForTesting() const {
  return children_.size();
}

const ViewAndroid* ViewAndroid::GetTopMostChildForTesting() const {
  // The top-most refers to the back element of the children. This is mirroring
  // the children ordering of the cc Layer tree.
  return children_.back();
}

void ViewAndroid::OnPointerLockRelease() {
  if (event_handler_) {
    event_handler_->OnPointerLockRelease();
  }
}

bool ViewAndroid::IsCheckHitEligible() const {
  return !base::FeatureList::IsEnabled(kCheckHitEligibility) ||
         hit_test_callback_.is_null() || hit_test_callback_.Run();
}

void ViewAndroid::ReportScrollJankStats(uint32_t total_frames,
                                        uint32_t janky_frames) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JViewAndroidDelegate> delegate(
      GetViewAndroidDelegate(env));
  if (delegate.is_null()) {
    return;
  }
  Java_ViewAndroidDelegate_reportScrollJankStats(env, delegate, total_frames,
                                                 janky_frames);
}

ViewAndroid::ScopedChildrenIter::ScopedChildrenIter(ViewAndroid* view,
                                                    IterationType type)
    : view_(view),
      type_(type),
      it_(type == IterationType::kForward ? view->children_.begin()
                                          : view->children_.end()) {
  CHECK(view_);
  view_->active_iters_.Append(this);
}

ViewAndroid::ScopedChildrenIter::~ScopedChildrenIter() {
  if (view_) {
    RemoveFromList();
  }
}

ViewAndroid* ViewAndroid::ScopedChildrenIter::GetNext() {
  if (!view_) {
    return nullptr;
  }

  // Forward leaves `it_` past the element just returned, so erasing that
  // element cannot invalidate it. Reverse leaves `it_` on the element just
  // returned, and relies on StepIteratorsOver() to move it off before an
  // erase or splice.
  if (type_ == IterationType::kForward) {
    return it_ == view_->children_.end() ? nullptr : *it_++;
  }

  return it_ == view_->children_.begin() ? nullptr : *--it_;
}

void ViewAndroid::ScopedChildrenIter::ViewDestroyed() {
  view_ = nullptr;
  RemoveFromList();
}

void ViewAndroid::StepIteratorsOver(
    std::list<raw_ptr<ViewAndroid>>::iterator child_it) {
  for (auto* node = active_iters_.head(); node != active_iters_.end();
       node = node->next()) {
    if (node->value()->it_ == child_it) {
      ++node->value()->it_;
    }
  }
}

}  // namespace ui

DEFINE_JNI(ViewAndroidDelegate)
