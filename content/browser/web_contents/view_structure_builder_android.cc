// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/web_contents/view_structure_builder_android.h"

#include "base/android/jni_string.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after headers that provide symbols used by @JniType.
#include "content/public/android/content_jni_headers/ViewStructureBuilder_jni.h"

namespace content {

void ViewStructureBuilder_populateViewStructureNode(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    const std::u16string& text,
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
    const std::string& class_name,
    JniIntWrapper child_count) {
  obj->populateViewStructureNode(
      env, node, text, has_selection, sel_start, sel_end, color, bgcolor, size,
      bold, italic, underline, line_through, class_name, child_count);
}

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
    JniIntWrapper page_absolute_height) {
  obj->setViewStructureNodeBounds(
      env, node, is_root_node, parent_relative_left, parent_relative_top, width,
      height, unclipped_left, unclipped_top, unclipped_width, unclipped_height,
      page_absolute_left, page_absolute_top, page_absolute_width,
      page_absolute_height);
}

void ViewStructureBuilder_setViewStructureNodeHtmlInfo(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    const std::string& html_tag,
    const std::string& css_display,
    const std::vector<std::vector<std::u16string>>& html_attributes) {
  obj->setViewStructureNodeHtmlInfo(env, node, html_tag, css_display,
                                    html_attributes);
}

void ViewStructureBuilder_setViewStructureNodeHtmlMetadata(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    const std::vector<std::string>& metadata_strings) {
  obj->setViewStructureNodeHtmlMetadata(env, node, metadata_strings);
}

void ViewStructureBuilder_commitViewStructureNode(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node) {
  obj->commitViewStructureNode(env, node);
}

jni_zero::ScopedJavaLocalRef<JViewStructure>
ViewStructureBuilder_addViewStructureNodeChild(
    JNIEnv* env,
    jni_zero::JavaRef<JViewStructureBuilder> obj,
    jni_zero::JavaRef<JViewStructure> node,
    JniIntWrapper index) {
  return obj->addViewStructureNodeChild(env, node, index);
}

}  // namespace content

DEFINE_JNI(ViewStructureBuilder)
