// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_FILES_FILE_ANDROID_H_
#define BASE_FILES_FILE_ANDROID_H_

#include <string_view>

#include "base/base_export.h"
#include "base/content_uri_utils_jni/ContentUriUtils_shared_jni.h"  // For JParcelFileDescriptor.
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/platform_file.h"
#include "base/types/expected.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {

// Access modes for OpenAndroidDocument(). Each maps to exactly one
// ParcelFileDescriptor mode string. "w" is not offered because providers
// disagree on whether it truncates.
enum class AndroidDocumentAccessMode {
  kRead,                // "r"
  kReadWrite,           // "rw"
  kOverwrite,           // "wt"
  kReadWriteOverwrite,  // "rwt"
  kAppend,              // "wa"
};

// Resolves a SAF virtual document path (/SAF/...) to the content URI of an
// existing document. FILE_ERROR_NOT_FOUND means a complete provider listing
// had no match. An incomplete or failed listing returns FILE_ERROR_FAILED,
// duplicate display names or an unsupported provider query return
// FILE_ERROR_INVALID_OPERATION, a non-directory intermediate segment returns
// FILE_ERROR_NOT_A_DIRECTORY, and a directory target returns
// FILE_ERROR_NOT_A_FILE.
BASE_EXPORT expected<FilePath, File::Error> ResolveAndroidDocument(
    const FilePath& virtual_path);

// MIME type for creating a document when the caller has no type information.
// AOSP providers keep the requested display name unchanged for this type. For
// any other type they append an extension when their own MIME map does not
// associate the requested type with the name's extension, after which lookups
// by the requested name fail.
inline constexpr char kUnknownAndroidDocumentMimeType[] =
    "application/octet-stream";

// Creates a document of type `mime_type` in the parent directory of
// `virtual_path` with a single DocumentsContract.createDocument() call and
// returns its content URI. The provider may assign a different display name, so
// callers that need to keep operating on the newly created document must retain
// the returned URI rather than resolving `virtual_path` again. `mime_type` must
// not be empty; callers that do not know the type pass
// kUnknownAndroidDocumentMimeType. Nothing is deleted if a later step of the
// caller fails.
BASE_EXPORT expected<FilePath, File::Error> CreateAndroidDocument(
    const FilePath& virtual_path,
    std::string_view mime_type);

// Opens the document identified by `content_uri` with `access`. The returned
// File reports created() == false; callers that created the document keep that
// result from CreateAndroidDocument().
BASE_EXPORT File OpenAndroidDocument(const FilePath& content_uri,
                                     AndroidDocumentAccessMode access);

namespace files_internal {

struct OpenAndroidFileResult {
  OpenAndroidFileResult(FilePath content_uri,
                        ScopedPlatformFile fd,
                        jni_zero::ScopedJavaGlobalRef<JParcelFileDescriptor>
                            java_parcel_file_descriptor,
                        bool created);

  OpenAndroidFileResult(const OpenAndroidFileResult&) = delete;
  OpenAndroidFileResult& operator=(const OpenAndroidFileResult&) = delete;
  OpenAndroidFileResult(OpenAndroidFileResult&&);
  OpenAndroidFileResult& operator=(OpenAndroidFileResult&&);

  ~OpenAndroidFileResult();

  // The content URI of the file that was opened.
  FilePath content_uri;
  // Duplicated file descriptor (with FD_CLOEXEC) independent of
  // `java_parcel_file_descriptor`. Both must be closed when `File` closes.
  ScopedPlatformFile fd;
  // The corresponding Java ParcelFileDescriptor object.
  jni_zero::ScopedJavaGlobalRef<JParcelFileDescriptor>
      java_parcel_file_descriptor;
  // Set to true for `File::FLAG_CREATE_ALWAYS`, matching the POSIX convention
  // of reporting creation also when an existing file was truncated.
  bool created;
};

// Opens a content URI or SAF virtual document path for `base::File`. Supports
// only `FLAG_OPEN | FLAG_READ`, `FLAG_CREATE_ALWAYS | FLAG_WRITE` and
// `FLAG_CREATE_ALWAYS | FLAG_READ | FLAG_WRITE`; other dispositions fail with
// `FILE_ERROR_INVALID_OPERATION` before any provider call. `FLAG_CREATE_ALWAYS`
// on a missing SAF path creates the document once through
// `CreateAndroidDocument()`.
expected<OpenAndroidFileResult, File::Error> OpenAndroidFile(
    const FilePath& path,
    uint32_t flags);

}  // namespace files_internal

}  // namespace base

#endif  // BASE_FILES_FILE_ANDROID_H_
