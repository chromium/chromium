// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/android/motion_event_android_source_java.h"

#include "base/memory/ptr_util.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/android/events_android_utils.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/events/motionevent_jni_headers/MotionEvent_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace ui {

// static
std::unique_ptr<MotionEventAndroidSource> MotionEventAndroidSourceJava::Create(
    jni_zero::JavaRef<JMotionEvent> event,
    bool is_latest_event_time_resampled) {
  return base::WrapUnique(
      new MotionEventAndroidSourceJava(event, is_latest_event_time_resampled));
}

MotionEventAndroidSourceJava::MotionEventAndroidSourceJava(
    jni_zero::JavaRef<JMotionEvent> event,
    bool is_latest_event_time_resampled)
    : event_(event),
      is_latest_event_time_resampled_(is_latest_event_time_resampled) {
  CHECK(!event_.is_null());
}

MotionEventAndroidSourceJava::~MotionEventAndroidSourceJava() = default;

int MotionEventAndroidSourceJava::GetPointerId(size_t pointer_index) const {
  return event_->getPointerId(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetXPix(size_t pointer_index) const {
  return event_->getX(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetYPix(size_t pointer_index) const {
  return event_->getY(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetTouchMajorPix(
    size_t pointer_index) const {
  return event_->getTouchMajor(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetTouchMinorPix(
    size_t pointer_index) const {
  return event_->getTouchMinor(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetRawOrientation(
    size_t pointer_index) const {
  return event_->getOrientation(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetPressure(size_t pointer_index) const {
  return event_->getPressure(AttachCurrentThread(), pointer_index);
}

float MotionEventAndroidSourceJava::GetAxisHscroll(size_t pointer_index) const {
  return event_->getAxisValue(AttachCurrentThread(),
                              MotionEventJni::AXIS_HSCROLL, pointer_index);
}

float MotionEventAndroidSourceJava::GetAxisVscroll(size_t pointer_index) const {
  return event_->getAxisValue(AttachCurrentThread(),
                              MotionEventJni::AXIS_VSCROLL, pointer_index);
}

float MotionEventAndroidSourceJava::GetRawTilt(size_t pointer_index) const {
  return event_->getAxisValue(AttachCurrentThread(), MotionEventJni::AXIS_TILT,
                              pointer_index);
}

MotionEvent::ToolType MotionEventAndroidSourceJava::GetToolType(
    size_t pointer_index) const {
  return FromAndroidToolType(
      event_->getToolType(AttachCurrentThread(), pointer_index));
}

int MotionEventAndroidSourceJava::GetActionMasked() const {
  return event_->getActionMasked(AttachCurrentThread());
}

int MotionEventAndroidSourceJava::GetButtonState() const {
  return event_->getButtonState(AttachCurrentThread());
}

base::TimeTicks MotionEventAndroidSourceJava::GetHistoricalEventTime(
    size_t historical_index) const {
  int64_t time_ms =
      event_->getHistoricalEventTime(AttachCurrentThread(), historical_index);
  return base::TimeTicks::FromUptimeMillis(time_ms);
}

float MotionEventAndroidSourceJava::GetHistoricalTouchMajorPix(
    size_t pointer_index,
    size_t historical_index) const {
  return event_->getHistoricalTouchMajor(AttachCurrentThread(), pointer_index,
                                         historical_index);
}

float MotionEventAndroidSourceJava::GetHistoricalXPix(
    size_t pointer_index,
    size_t historical_index) const {
  return event_->getHistoricalX(AttachCurrentThread(), pointer_index,
                                historical_index);
}

float MotionEventAndroidSourceJava::GetHistoricalYPix(
    size_t pointer_index,
    size_t historical_index) const {
  return event_->getHistoricalY(AttachCurrentThread(), pointer_index,
                                historical_index);
}

bool MotionEventAndroidSourceJava::IsLatestEventTimeResampled() const {
  return is_latest_event_time_resampled_;
}

int MotionEventAndroidSourceJava::GetSource() const {
  return event_->getSource(AttachCurrentThread());
}

ScopedJavaLocalRef<JMotionEvent> MotionEventAndroidSourceJava::GetJavaObject()
    const {
  return ScopedJavaLocalRef<JMotionEvent>(event_);
}

int MotionEventAndroidSourceJava::GetMetaState() const {
  return event_->getMetaState(AttachCurrentThread());
}

std::unique_ptr<MotionEventAndroidSource> MotionEventAndroidSourceJava::Clone()
    const {
  return Create(event_, is_latest_event_time_resampled_);
}

}  // namespace ui
