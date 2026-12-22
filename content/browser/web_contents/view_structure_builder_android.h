// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEB_CONTENTS_VIEW_STRUCTURE_BUILDER_ANDROID_H_
#define CONTENT_BROWSER_WEB_CONTENTS_VIEW_STRUCTURE_BUILDER_ANDROID_H_

#include <string>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "content/public/android/content_jni_headers/ViewStructureBuilder_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

void ViewStructureBuilder_populateViewStructureNode(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    jni_zero::JavaRef<jstring> text,
    bool has_selection,
    JniIntWrapper sel_start,
    JniIntWrapper sel_end,
    JniIntWrapper color,
    JniIntWrapper bgcolor,
    float size,
    bool bold,
    bool italic,
    bool underline,
    bool line_through,
    jni_zero::JavaRef<jstring> class_name,
    JniIntWrapper child_count);

void ViewStructureBuilder_setViewStructureNodeBounds(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    bool is_root_node,
    JniIntWrapper parent_relative_left,
    JniIntWrapper parent_relative_top,
    JniIntWrapper width,
    JniIntWrapper height,
    JniIntWrapper unclipped_left,
    JniIntWrapper unclipped_top,
    JniIntWrapper unclipped_width,
    JniIntWrapper unclipped_height,
    JniIntWrapper page_absolute_left,
    JniIntWrapper page_absolute_top,
    JniIntWrapper page_absolute_width,
    JniIntWrapper page_absolute_height);

void ViewStructureBuilder_setViewStructureNodeHtmlInfo(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    jni_zero::JavaRef<jstring> html_tag,
    jni_zero::JavaRef<jstring> css_display,
    const std::vector<std::vector<std::u16string>>& html_attributes);

void ViewStructureBuilder_setViewStructureNodeHtmlMetadata(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    jni_zero::JavaRef<JArray<jstring>> metadata_strings);

void ViewStructureBuilder_commitViewStructureNode(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node);

jni_zero::ScopedJavaLocalRef<JViewStructure>
ViewStructureBuilder_addViewStructureNodeChild(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    JniIntWrapper index);

}  // namespace content

#endif  // CONTENT_BROWSER_WEB_CONTENTS_VIEW_STRUCTURE_BUILDER_ANDROID_H_
