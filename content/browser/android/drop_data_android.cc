// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/drop_data_android.h"

#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "content/browser/web_contents/web_contents_view_drag_security_info.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/events/android/drag_event_android.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_android_jni_headers/DropDataAndroid_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace content {

// This function refers to //content/browser/renderer_host/data_transfer_util.cc
// on how data fields are populated. If data_transfer_util.cc ever changed, this
// function will need updates to keep in sync.
ScopedJavaLocalRef<JDropDataAndroid> ToJavaDropData(const DropData& drop_data) {
  JNIEnv* env = AttachCurrentThread();
  std::optional<std::u16string_view> text = drop_data.text;
  const GURL* gurl = nullptr;
  if (!drop_data.url_infos.empty()) {
    const ui::ClipboardUrlInfo& url_info = drop_data.url_infos.front();
    gurl = &url_info.url;
    text = url_info.title;
  }

  // If file_contents is not empty, user is trying to drag image out of the
  // web contents. If the image contains a link, the link URL, represented by
  // `gurl`, will be ignored.
  // drop_data.file_contents_source_url represents the image source URL.
  std::optional<base::span<const uint8_t>> image_bytes;
  std::optional<std::string_view> image_extension;
  std::optional<std::string> image_filename;
  if (!drop_data.file_contents.empty()) {
    image_bytes = base::span(drop_data.file_contents);
    image_extension = drop_data.file_contents_filename_extension;
    std::optional<base::FilePath> filename =
        drop_data.GetSafeFilenameForImageFileContents();
    if (filename) {
      image_filename = filename->value();
    } else {
      // Use the current timestamp as the image file name in case the file name
      // is not retrieved from the source.
      image_filename = base::NumberToString(
                           base::Time::Now().since_origin().InMilliseconds()) +
                       "." + drop_data.file_contents_filename_extension;
    }
  }

  std::optional<std::string> custom_data;
  if (!drop_data.custom_data.empty()) {
    base::DictValue custom_data_dict;
    for (const auto& pair : drop_data.custom_data) {
      // Key must be converted to UTF-8 as base::Value only supports UTF-8 keys.
      // Value can remain UTF-16 as there is a specific overload for it.
      custom_data_dict.Set(base::UTF16ToUTF8(pair.first), pair.second);
    }
    custom_data = base::WriteJson(custom_data_dict);
  }

  std::optional<std::string> drag_id;
  if (drop_data.drag_id) {
    drag_id = drop_data.drag_id->ToString();
  }

  return DropDataAndroidJni::create(
      env, text, gurl, image_bytes, image_extension, image_filename,
      custom_data, drop_data.source_effect_allowed, drag_id);
}  // ToJavaDropData

std::optional<base::Value> ParseCustomDataFromEvent(
    const ui::DragEventAndroid& event) {
  ScopedJavaLocalRef<jstring> j_custom_data = event.GetJavaCustomData();
  if (j_custom_data.is_null()) {
    return std::nullopt;
  }
  JNIEnv* env = AttachCurrentThread();
  std::string custom_data_json =
      base::android::ConvertJavaStringToUTF8(env, j_custom_data);
  if (custom_data_json.empty()) {
    return std::nullopt;
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(custom_data_json, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return std::nullopt;
  }
  return value;
}

std::optional<base::UnguessableToken> ParseDragIdFromEvent(
    const ui::DragEventAndroid& event) {
  ScopedJavaLocalRef<jstring> j_drag_id = event.GetJavaDragId();
  if (j_drag_id.is_null()) {
    return std::nullopt;
  }
  return base::UnguessableToken::DeserializeFromString(
      base::android::ConvertJavaStringToUTF8(AttachCurrentThread(), j_drag_id));
}

namespace {
void PopulateCustomDataFromEvent(const ui::DragEventAndroid& event,
                                 DropData* drop_data) {
  std::optional<base::Value> value = ParseCustomDataFromEvent(event);
  if (!value) {
    return;
  }
  for (auto item : value->GetDict()) {
    if (!item.second.is_string()) {
      continue;
    }
    drop_data->custom_data.emplace(base::UTF8ToUTF16(item.first),
                                   base::UTF8ToUTF16(item.second.GetString()));
  }
}
}  // namespace

void PopulateDropDataFromEvent(
    const ui::DragEventAndroid& event,
    const WebContentsViewDragSecurityInfo& drag_security_info,
    DropData* drop_data) {
  JNIEnv* env = AttachCurrentThread();

  // If the image is not accessible from the frame, it means the drag contains a
  // cross-origin image or otherwise restricted file data. To prevent this data
  // from leaking to the renderer, we must not populate `filenames` or any
  // future file-related fields.
  if (drag_security_info.IsImageAccessibleFromFrame()) {
    std::vector<std::vector<std::string>> filenames =
        jni_zero::FromJniType<std::vector<std::vector<std::string>>>(
            event.GetJavaFilenames());
    for (const auto& info : filenames) {
      CHECK_EQ(info.size(), 2u);
      drop_data->filenames.emplace_back(base::FilePath(info[0]),
                                        base::FilePath(info[1]));
    }

    // An image dragged out of this browser's own web contents arrives as bytes
    // rather than as a file. Mirror WebContentsViewAura::PrepareDropData():
    // only add file contents when there are no filenames, and describe the
    // image by its filename extension and a file URL of its filename.
    ScopedJavaLocalRef<JArray<int8_t>> image_bytes = event.GetJavaImageBytes();
    if (drop_data->filenames.empty() && !image_bytes.is_null()) {
      base::android::JavaByteArrayToByteVector(env, image_bytes,
                                               &drop_data->file_contents);
      drop_data->file_contents_image_accessible = true;
      ScopedJavaLocalRef<jstring> image_extension =
          event.GetJavaImageExtension();
      if (!image_extension.is_null()) {
        drop_data->file_contents_filename_extension =
            base::android::ConvertJavaStringToUTF8(env, image_extension);
      }
      ScopedJavaLocalRef<jstring> image_filename = event.GetJavaImageFilename();
      if (!image_filename.is_null()) {
        drop_data->file_contents_source_url =
            GURL(ui::FilePathToFileURL(base::FilePath(
                base::android::ConvertJavaStringToUTF8(env, image_filename))));
      }
    }
  }

  if (!event.GetJavaText().is_null()) {
    drop_data->text =
        base::android::ConvertJavaStringToUTF16(env, event.GetJavaText());
  }
  if (!event.GetJavaHtml().is_null()) {
    drop_data->html =
        base::android::ConvertJavaStringToUTF16(env, event.GetJavaHtml());
  }
  if (!event.GetJavaUrl().is_null()) {
    GURL url(base::android::ConvertJavaStringToUTF16(env, event.GetJavaUrl()));
    drop_data->url_infos.emplace_back(std::move(url), std::u16string());
  }

  // Handle custom data.
  PopulateCustomDataFromEvent(event, drop_data);

  // Handle effectAllowed.
  if (!event.GetJavaEffectAllowed().is_null()) {
    drop_data->source_effect_allowed = base::android::ConvertJavaStringToUTF16(
        env, event.GetJavaEffectAllowed());
  }

  drop_data->drag_id = ParseDragIdFromEvent(event);
}

}  // namespace content

DEFINE_JNI(DropDataAndroid)
