// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_ANDROID_CONTENT_URI_UTILS_H_
#define BASE_ANDROID_CONTENT_URI_UTILS_H_

#include <jni.h>

#include <string>
#include <string_view>
#include <vector>

#include "base/base_export.h"
#include "base/content_uri_utils_jni/ContentUriUtils_shared_jni.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/platform_file.h"
#include "base/types/expected.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
namespace internal {

// Check whether a content URI exists.
BASE_EXPORT bool ContentUriExists(const FilePath& content_uri);

// `base::File` flags that select the disposition and access mode.
inline constexpr uint32_t kCoreAndroidFileFlags =
    File::FLAG_OPEN | File::FLAG_CREATE | File::FLAG_OPEN_ALWAYS |
    File::FLAG_CREATE_ALWAYS | File::FLAG_OPEN_TRUNCATED | File::FLAG_READ |
    File::FLAG_WRITE | File::FLAG_APPEND;

// Flags whose guarantees a provider descriptor cannot give. They are rejected
// rather than dropped so that, for example, a `FLAG_NO_FOLLOW` caller does not
// get a handle without the protection it asked for.
inline constexpr uint32_t kUnhandledAndroidFileModifiers =
    File::FLAG_NO_FOLLOW | File::FLAG_DELETE_ON_CLOSE |
    File::FLAG_WRITE_ATTRIBUTES | File::FLAG_TERMINAL_DEVICE;

// Flags with no meaning on Android that are accepted and ignored.
inline constexpr uint32_t kIgnoredAndroidFileFlags =
    File::FLAG_WIN_SHARE_DELETE | File::FLAG_WIN_EXCLUSIVE_WRITE |
    File::FLAG_WIN_TEMPORARY | File::FLAG_WIN_HIDDEN |
    File::FLAG_WIN_EXCLUSIVE_READ | File::FLAG_WIN_BACKUP_SEMANTICS |
    File::FLAG_WIN_EXECUTE | File::FLAG_WIN_SEQUENTIAL_SCAN |
    File::FLAG_WIN_NO_EXECUTE | File::FLAG_CAN_DELETE_ON_CLOSE |
    File::FLAG_ASYNC;

inline constexpr uint32_t kKnownAndroidFileFlags =
    kCoreAndroidFileFlags | kUnhandledAndroidFileModifiers |
    kIgnoredAndroidFileFlags;

// Translates `File::FLAG_*` `open_flags` to a `ParcelFileDescriptor` mode.
// Only `FLAG_OPEN | FLAG_READ` ("r"), `FLAG_CREATE_ALWAYS | FLAG_WRITE` ("wt")
// and `FLAG_CREATE_ALWAYS | FLAG_READ | FLAG_WRITE` ("rwt") are supported.
// Other dispositions promise creation or non-creation semantics that a provider
// open cannot guarantee, so they return `std::nullopt`, as do unhandled
// modifiers and unknown bits.
BASE_EXPORT std::optional<std::string> TranslateOpenFlagsToJavaMode(
    uint32_t open_flags);

// Opens `content_uri` with a ParcelFileDescriptor mode ("r", "rw", "wt", "rwt"
// or "wa") and returns the Java ParcelFileDescriptor, which the caller owns.
// Other modes, including "w", fail with FILE_ERROR_INVALID_OPERATION.
base::expected<jni_zero::ScopedJavaLocalRef<JParcelFileDescriptor>, File::Error>
OpenContentUriWithExplicitMode(const FilePath& content_uri,
                               std::string_view mode);

// Duplicates the underlying platform FD with FD_CLOEXEC, or returns an invalid
// descriptor if `java_parcel_file_descriptor` is invalid.
ScopedPlatformFile ContentUriGetFd(
    jni_zero::JavaRef<JParcelFileDescriptor> java_parcel_file_descriptor);

// Closes `java_parcel_file_descriptor`.
void ContentUriClose(
    jni_zero::JavaRef<JParcelFileDescriptor> java_parcel_file_descriptor);

// Returns true if file exists and results are populated, else returns false.
bool ContentUriGetFileInfo(const FilePath& content_uri,
                           FileEnumerator::FileInfo* results);

// Returns list of files in `content_uri` directory. `file_type` is the
// FileEnumerator::FileType flag that specifies the type of files to be
// enumerated.
std::vector<FileEnumerator::FileInfo> ListContentUriDirectory(
    const FilePath& content_uri,
    int file_type);

// Deletes a content URI.
bool DeleteContentUri(const FilePath& content_uri);

// Returns whether `content_uri` is a Document URI.
bool IsDocumentUri(const FilePath& content_uri);

}  // namespace internal

// The owner of the ContentProvider that serves a content URI.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.base
enum class ContentUriOwner {
  // The URI does not resolve to any ContentProvider.
  kUnresolved,
  // The provider belongs to an app with a different Android UID.
  kOtherApp,
  // The provider has the same Android UID as the current process and is
  // android:exported="true".
  kExportedFromCurrentApp,
  // The provider has the same Android UID as the current process and is
  // android:exported="false". Only the current app can access it.
  kNonExportedFromCurrentApp,
};

// Resolves the owner of the ContentProvider that serves `content_uri`.
BASE_EXPORT ContentUriOwner ResolveContentUriOwner(const FilePath& content_uri);

// Gets MIME type from a content URI. Returns an empty string if the URI is
// invalid or the content cannot be read.
BASE_EXPORT std::string GetContentUriMimeType(const FilePath& content_uri);

// Gets the display name from a content URI. Returns true if the name was found.
BASE_EXPORT bool MaybeGetFileDisplayName(const FilePath& content_uri,
                                         std::u16string* file_display_name);

// Build URI using tree_uri and encoded_document_id.
BASE_EXPORT FilePath
ContentUriBuildDocumentUriUsingTree(const FilePath& tree_uri,
                                    const std::string& encoded_document_id);

// Returns the URI of the matching document, or if document does not exist and
// `create` is true then returns a URI that can be used with
// ContentUriGetDocumentFromQuery() to create the specified document under
// `parent` directory with the specified `display_name` and `mime_type`.
BASE_EXPORT FilePath
ContentUriGetChildDocumentOrQuery(const FilePath& parent,
                                  const std::string& display_name,
                                  const std::string& mime_type,
                                  bool is_directory,
                                  bool create);

// Returns whether this is a create-child-document query returned by
// ContentUriGetChildDocumentOrQuery().
BASE_EXPORT bool ContentUriIsCreateChildDocumentQuery(
    const FilePath& content_uri);

// Gets a document with the details encoded in `document_query` which must be
// the result of calling ContentUriGetChildDocumentOrQuery(). If `create` is
// true, the document will be created if it does not exist.
BASE_EXPORT FilePath
ContentUriGetDocumentFromQuery(const FilePath& document_query, bool create);

}  // namespace base

#endif  // BASE_ANDROID_CONTENT_URI_UTILS_H_
