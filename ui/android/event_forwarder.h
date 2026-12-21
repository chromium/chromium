// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_EVENT_FORWARDER_H_
#define UI_ANDROID_EVENT_FORWARDER_H_

#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/ui_android_export.h"
#include "ui/android/ui_android_jni_headers/EventForwarder_shared_jni.h"
#include "ui/gfx/geometry/point_f.h"

namespace ui {

class KeyEventAndroid;
class MotionEventAndroid;
class ViewAndroid;

class UI_ANDROID_EXPORT EventForwarder {
 public:
  // Interface for observing events on the `EventForwarder`.
  class Observer : public base::CheckedObserver {
   public:
    ~Observer() override = default;

    virtual void OnMouseEvent(const ui::MotionEventAndroid&) {}

    virtual void OnGenericMotionEvent(const ui::MotionEventAndroid&) {}
  };

  EventForwarder(const EventForwarder&) = delete;
  EventForwarder& operator=(const EventForwarder&) = delete;

  ~EventForwarder();

  jni_zero::ScopedJavaLocalRef<jobject> GetJavaWindowAndroid(JNIEnv* env);

  // |oldest_event_time| and |latest_event_time| would be same for a MotionEvent
  // without any historical events attached to it. For cases when there are
  // historical events |oldest_event_time| will be the event time of earliest
  // input i.e. MotionEvent.getHistoricalEventTimeNanos(0) and
  // |latest_event_time| will be the event time of most recent event i.e.
  // MotionEvent.getEventTimeNanos().
  bool OnTouchEvent(JNIEnv* env,
                    jni_zero::JavaRef<JMotionEvent> motion_event,
                    int64_t oldest_event_time_ns,
                    int64_t latest_event_time_ns,
                    int32_t android_action,
                    float touch_major_0,
                    float touch_major_1,
                    float touch_minor_0,
                    float touch_minor_1,
                    int32_t android_gesture_classification,
                    bool is_touch_handle_event,
                    bool is_latest_event_time_resampled);

  void OnMouseEvent(JNIEnv* env,
                    jni_zero::JavaRef<JMotionEvent> motion_event,
                    int64_t time_ns,
                    int32_t android_action,
                    int32_t android_changed_button,
                    int32_t tool_type,
                    bool skip_dip_scale);

  void OnDragEvent(JNIEnv* env,
                   int32_t action,
                   float x,
                   float y,
                   float screen_x,
                   float screen_y,
                   jni_zero::JavaRef<JArray<jstring>> j_mimeTypes,
                   bool has_files,
                   jni_zero::JavaRef<jobjectArray> j_filenames,
                   jni_zero::JavaRef<jstring> j_text,
                   jni_zero::JavaRef<jstring> j_html,
                   jni_zero::JavaRef<jstring> j_url,
                   jni_zero::JavaRef<jstring> j_customData,
                   jni_zero::JavaRef<jstring> j_effectAllowed,
                   jni_zero::JavaRef<jstring> j_dragId,
                   jni_zero::JavaRef<jbyteArray> j_imageBytes,
                   jni_zero::JavaRef<jstring> j_imageExtension,
                   jni_zero::JavaRef<jstring> j_imageFilename);

  // Dispatches a drag event carrying `clip_data` (an
  // `android.content.ClipData`) through the Java `EventForwarder`, as if it had
  // been delivered by `View#onDragEvent`, so that its `ClipData` parsing and
  // content URI filtering run. Coordinates are in physical pixels relative to
  // this forwarder's view. Used by browser tests to replay drags captured from
  // a `DragAndDropDelegate`.
  void DispatchDragEventForTesting(int32_t action,
                                   float x,
                                   float y,
                                   float screen_x,
                                   float screen_y,
                                   jni_zero::JavaRef<JClipData> clip_data);

  bool OnGestureEvent(int32_t type, int64_t time_ms, float scale);

  bool OnGenericMotionEvent(JNIEnv* env,
                            jni_zero::JavaRef<JMotionEvent> motion_event,
                            int64_t event_time_ns,
                            int64_t down_time_ms);

  void OnMouseWheelEvent(JNIEnv* env,
                         jni_zero::JavaRef<JMotionEvent> motion_event,
                         int64_t time_ns,
                         int32_t action,
                         float x,
                         float y,
                         float raw_x,
                         float raw_y,
                         float delta_x,
                         float delta_y);

  bool OnKeyUp(const ui::KeyEventAndroid& key_event);

  bool DispatchKeyEvent(const ui::KeyEventAndroid& key_event);

  void ScrollBy(float delta_x, float delta_y);

  void ScrollTo(float x, float y);

  void DoubleTap(int64_t time_ms, int32_t x, int32_t y);

  void StartFling(int64_t time_ms,
                  float x,
                  float y,
                  float raw_x,
                  float raw_y,
                  float velocity_x,
                  float velocity_y,
                  bool synthetic_scroll,
                  bool prevent_boosting,
                  bool is_touchpad_event,
                  bool target_viewport);

  void CancelFling(int64_t time_ms,
                   bool prevent_boosting,
                   bool is_touchpad_event);

  void AddObserver(Observer* observer);

  void RemoveObserver(Observer* observer);

  gfx::PointF GetCurrentTouchSequenceOffset();

  // Delivers images dragged out of this browser's own web contents to this
  // view as DropData::file_contents, as desktop platforms do for every drop
  // target. Off by default so that ordinary tabs continue receiving intra-app
  // image drags as DropData::filenames.
  void SetAllowIntraAppImageDrops(bool allow);

  base::ObserverList<Observer>& GetObserversForTesting() { return observers_; }

 private:
  friend class ViewAndroid;

  explicit EventForwarder(ViewAndroid* view);

  jni_zero::ScopedJavaLocalRef<JEventForwarder> GetJavaObject(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JEventForwarder> GetOrCreateJavaObject(
      JNIEnv* env);

  // last_x_pos_ & last_y_pos_ are only used for trace events (see b/315762684
  // for a relevant investigation). They are useful in debugging but could be
  // removed easily if needed.
  float last_x_pos_{-1.0};
  float last_y_pos_{-1.0};
  const raw_ptr<ViewAndroid> view_;

  base::ObserverList<Observer> observers_;
};

}  // namespace ui

#endif  // UI_ANDROID_EVENT_FORWARDER_H_
