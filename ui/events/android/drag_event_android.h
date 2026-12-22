// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_EVENTS_ANDROID_DRAG_EVENT_ANDROID_H_
#define UI_EVENTS_ANDROID_DRAG_EVENT_ANDROID_H_

#include <jni.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/events_export.h"
#include "ui/gfx/geometry/point_conversions.h"

namespace gfx {
class PointF;
}

namespace ui {

// Event class used to carry the info from Java DragEvent through native.
// All coordinates are in DIPs.
// Android only includes `filenames` in the drop event, so `has_files` is used
// to indicate when the drag is for files.
class EVENTS_EXPORT DragEventAndroid {
 public:
  DragEventAndroid(JNIEnv* env,
                   int action,
                   const gfx::PointF& location,
                   const gfx::PointF& screen_location,
                   const std::vector<std::u16string>& mime_types,
                   bool has_files,
                   jni_zero::JavaRef<JArray<JArray<jstring>>> filenames,
                   jni_zero::JavaRef<jstring> text,
                   jni_zero::JavaRef<jstring> html,
                   jni_zero::JavaRef<jstring> url,
                   jni_zero::JavaRef<jstring> custom_data,
                   jni_zero::JavaRef<jstring> effect_allowed,
                   jni_zero::JavaRef<jstring> drag_id,
                   jni_zero::JavaRef<JArray<int8_t>> image_bytes,
                   jni_zero::JavaRef<jstring> image_extension,
                   jni_zero::JavaRef<jstring> image_filename);

  DragEventAndroid(const DragEventAndroid&) = delete;
  DragEventAndroid& operator=(const DragEventAndroid&) = delete;

  ~DragEventAndroid();

  int action() const { return action_; }
  const gfx::PointF& location() const { return location_; }
  const gfx::PointF& screen_location() const { return screen_location_; }
  const std::vector<std::u16string>& mime_types() const { return *mime_types_; }
  bool has_files() const { return has_files_; }

  jni_zero::ScopedJavaLocalRef<jstring> GetJavaCustomData() const;
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaEffectAllowed() const;
  // The drag ID read from the drag's ClipDescription extras. The browser sets
  // it on drags started from web content, but any app can set it, so it is
  // unverified. Unlike the drop items, it is available before the drop; it is
  // null on ACTION_DRAG_ENDED, which has no ClipDescription.
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaDragId() const;

  jni_zero::ScopedJavaLocalRef<JArray<JArray<jstring>>> GetJavaFilenames()
      const;
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaText() const;
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaHtml() const;
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaUrl() const;
  // The bytes, filename extension and filename of an image dragged out of this
  // browser's own web contents, delivered in place of its content URI. Only set
  // on a drop, and only for views that opted in via
  // EventForwarder::SetAllowIntraAppImageDrops().
  jni_zero::ScopedJavaLocalRef<JArray<int8_t>> GetJavaImageBytes() const;
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaImageExtension() const;
  jni_zero::ScopedJavaLocalRef<jstring> GetJavaImageFilename() const;

  // Creates a new DragEventAndroid instance different from |this| only by
  // its location.
  std::unique_ptr<DragEventAndroid> CreateFor(
      const gfx::PointF& new_location) const;

 private:
  int action_;
  // Location relative to the view which the event is targeted.
  gfx::PointF location_;
  // Location relative to the screen coordinate.
  gfx::PointF screen_location_;
  const raw_ref<const std::vector<std::u16string>> mime_types_;
  // The Java reference to the drop items to avoid unnecessary copying.
  bool has_files_;
  jni_zero::ScopedJavaGlobalRef<JArray<JArray<jstring>>> filenames_;
  jni_zero::ScopedJavaGlobalRef<jstring> text_;
  jni_zero::ScopedJavaGlobalRef<jstring> html_;
  jni_zero::ScopedJavaGlobalRef<jstring> url_;
  jni_zero::ScopedJavaGlobalRef<jstring> custom_data_;
  jni_zero::ScopedJavaGlobalRef<jstring> effect_allowed_;
  jni_zero::ScopedJavaGlobalRef<jstring> drag_id_;
  jni_zero::ScopedJavaGlobalRef<JArray<int8_t>> image_bytes_;
  jni_zero::ScopedJavaGlobalRef<jstring> image_extension_;
  jni_zero::ScopedJavaGlobalRef<jstring> image_filename_;
};

}  // namespace ui

#endif  // UI_EVENTS_ANDROID_DRAG_EVENT_ANDROID_H_
