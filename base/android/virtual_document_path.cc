// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/virtual_document_path.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/virtual_document_path_jni/VirtualDocumentPath_jni.h"

namespace base::files_internal {

VirtualDocumentPath::VirtualDocumentPath(
    jni_zero::JavaRef<JVirtualDocumentPath> obj) {
  obj_.Reset(obj);
}

VirtualDocumentPath::VirtualDocumentPath(const VirtualDocumentPath& path) =
    default;
VirtualDocumentPath& VirtualDocumentPath::operator=(
    const VirtualDocumentPath& path) = default;

VirtualDocumentPath::~VirtualDocumentPath() = default;

std::optional<VirtualDocumentPath> VirtualDocumentPath::Parse(
    const std::string& path) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JVirtualDocumentPath> obj =
      VirtualDocumentPathJni::parse(env, path);
  if (obj.is_null()) {
    return std::nullopt;
  }
  return VirtualDocumentPath(obj);
}

std::optional<std::string> VirtualDocumentPath::ResolveToContentUri() const {
  auto resolved = ResolveDocument();
  if (!resolved.has_value() || resolved->content_uri.empty()) {
    return std::nullopt;
  }
  return std::move(resolved->content_uri);
}

base::expected<ResolvedDocument, base::File::Error>
VirtualDocumentPath::ResolveDocument() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JVirtualDocumentPath_ResolveResult> result =
      obj_->resolveDocument(env);
  if (result.is_null()) {
    return base::unexpected(base::File::FILE_ERROR_FAILED);
  }
  base::File::Error error = result->getStatus(env);
  if (error != base::File::FILE_OK) {
    return base::unexpected(error);
  }
  ResolvedDocument resolved;
  resolved.content_uri = result->getContentUriString(env);
  resolved.is_directory = result->isDirectory(env);
  if (resolved.content_uri.empty()) {
    return base::unexpected(base::File::FILE_ERROR_FAILED);
  }
  return resolved;
}

std::string VirtualDocumentPath::ToString() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return obj_->toString(env);
}

bool VirtualDocumentPath::Mkdir(mode_t mode) const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return obj_->mkdir(env);
}

bool VirtualDocumentPath::WriteFile(span<const uint8_t> data) const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return obj_->writeFile(env, base::android::ToJavaByteArray(env, data));
}

base::expected<std::string, base::File::Error>
VirtualDocumentPath::CreateDocument(std::string_view mime_type) const {
  CHECK(!mime_type.empty());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JVirtualDocumentPath_CreateDocumentResult>
      result = obj_->createDocument(env, mime_type);
  if (result.is_null()) {
    return base::unexpected(base::File::FILE_ERROR_FAILED);
  }
  base::File::Error error = result->getStatus(env);
  if (error != base::File::FILE_OK) {
    return base::unexpected(error);
  }
  std::string uri = result->getContentUriString(env);
  if (uri.empty()) {
    return base::unexpected(base::File::FILE_ERROR_FAILED);
  }
  return uri;
}

}  // namespace base::files_internal

DEFINE_JNI(VirtualDocumentPath)
