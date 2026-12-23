// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_WEB_CONTENTS_STATE_H_
#define CHROME_BROWSER_TAB_WEB_CONTENTS_STATE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/pickle.h"
#include "content/public/common/referrer.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace sessions {
class SerializedNavigationEntry;
}

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

// A struct to store the WebContentsState passed down from the JNI to be
// potentially used in restoring a frozen tab, as a byte buffer.
//
// An instance of this type holds a reference to a java.nio.ByteBuffer.
// Callers can obtain a view of that ByteBuffer's contents via GetBuffer().
//
// The saved_state_version parameter is which version of the saved state format
// the buffer stores; the known versions are:
//   0: Chrome <= 18 (Deprecated)
//   1: Chrome 18 - 25 (Deprecated)
//   2: Chrome 26+
class WebContentsStateByteBuffer {
 public:
  WebContentsStateByteBuffer(
      jni_zero::ScopedJavaLocalRef<JByteBuffer> web_contents_byte_buffer_result,
      int saved_state_version);

  WebContentsStateByteBuffer(const WebContentsStateByteBuffer&) = delete;
  WebContentsStateByteBuffer& operator=(const WebContentsStateByteBuffer&) =
      delete;

  WebContentsStateByteBuffer& operator=(
      WebContentsStateByteBuffer&& other) noexcept;
  WebContentsStateByteBuffer(WebContentsStateByteBuffer&& other) noexcept;

  ~WebContentsStateByteBuffer();

  int state_version() const { return state_version_; }
  base::span<const uint8_t> GetBuffer() const;

  // This class and its parameters are only meant for use in storing web
  // contents parsed from the JNI createHistoricalTab and syncedTabDelegate
  // family of function calls, and transferring the data to the
  // RestoreContentsFromByteBuffer function as needed. Outside of this scope,
  // this class is not meant to be used for any other purposes. Please do not
  // attempt to use this class anywhere else except for in the provided
  // callstack/use case.
 private:
  int state_version_;
  jni_zero::ScopedJavaGlobalRef<JByteBuffer> java_buffer_;
};

// Stores state for a WebContents, including its navigation history.
class WebContentsState {
 public:
  // LINT.IfChange(WebContentsStateVersion)
  static constexpr int kInvalidBufferVersion = -1;
  static constexpr int kMinSupportedVersion = 2;
  static constexpr int kCurrentVersion = 2;
  // LINT.ThenChange(//chrome/browser/tab/java/src/org/chromium/chrome/browser/tab/WebContentsState.java:WebContentsStateVersion)

  using DeletionPredicate = base::RepeatingCallback<bool(
      const sessions::SerializedNavigationEntry& entry)>;

  static jni_zero::ScopedJavaLocalRef<JByteBuffer> GetContentsStateAsByteBuffer(
      JNIEnv* env,
      content::WebContents* web_contents);

  // Serializes `navigations` and `current_entry` into a direct Java ByteBuffer
  // in the current WebContentsState format without instantiating a WebContents.
  // Returns nullptr if `navigations` is empty or `current_entry` is out of
  // bounds.
  static jni_zero::ScopedJavaLocalRef<JByteBuffer>
  CreateContentsStateAsByteBuffer(
      JNIEnv* env,
      bool is_off_the_record,
      base::span<const sessions::SerializedNavigationEntry> navigations,
      int current_entry);

  // Serializes the WebContents navigation history into a heap-allocated Pickle.
  // Returns nullptr if serialization was not possible (e.g. if `web_contents`
  // is null or on the initial navigation entry).
  static std::unique_ptr<base::Pickle> WriteContentsStateAsPickle(
      content::WebContents* web_contents);

  // Returns a new buffer without the navigations matching |predicate|.
  // Returns null if no deletions happened.
  static jni_zero::ScopedJavaLocalRef<JByteBuffer>
  DeleteNavigationEntriesFromByteBuffer(JNIEnv* env,
                                        base::span<const uint8_t> buffer,
                                        int saved_state_version,
                                        const DeletionPredicate& predicate);

  // Restores a WebContents from the passed in state buffer.
  static std::unique_ptr<content::WebContents> RestoreContentsFromByteBuffer(
      content::BrowserContext* browser_context,
      base::span<const uint8_t> buffer,
      int saved_state_version,
      bool initially_hidden,
      bool no_renderer);

  // Restores a WebContents from the passed in WebContentsStateByteBuffer.
  static std::unique_ptr<content::WebContents> RestoreContentsFromByteBuffer(
      content::BrowserContext* browser_context,
      const WebContentsStateByteBuffer* byte_buffer,
      bool initially_hidden,
      bool no_renderer);

  // Extracts state and navigation entries from the given Pickle data and
  // returns whether un-pickling the data succeeded.
  static bool ExtractNavigationEntries(
      base::span<const uint8_t> buffer,
      int saved_state_version,
      bool* is_off_the_record,
      int* current_entry_index,
      std::vector<sessions::SerializedNavigationEntry>* navigations);

  // Extracts buffer-level metadata (incognito status and navigation entry
  // count) plus the active navigation entry's title and virtual URL, avoiding
  // full deserialization.
  static bool ExtractMetadata(base::span<const uint8_t> buffer,
                              int saved_state_version,
                              bool* is_off_the_record,
                              int* entry_count,
                              std::u16string* title,
                              std::string* virtual_url);

  // Synthesizes a stub, single-navigation state for a tab that will be loaded
  // lazily.
  static jni_zero::ScopedJavaLocalRef<JByteBuffer>
  CreateSingleNavigationStateAsByteBuffer(
      JNIEnv* env,
      content::BrowserContext* browser_context,
      std::u16string&& title,
      GURL&& url,
      GURL&& referrer_url,
      int referrer_policy,
      std::optional<url::Origin>&& initiator_origin);

  // Creates a single navigation entry in a serialized form.
  static base::Pickle CreateSingleNavigationStateAsPickle(
      content::BrowserContext* browser_context,
      std::u16string title,
      const GURL& url,
      content::Referrer referrer,
      url::Origin initiator_origin);

  // Appends a single-navigation state to a WebContentsState to be later loaded
  // lazily.
  static jni_zero::ScopedJavaLocalRef<JByteBuffer> AppendPendingNavigation(
      JNIEnv* env,
      content::BrowserContext* browser_context,
      base::span<const uint8_t> buffer,
      int saved_state_version,
      bool clobber_current_entry,
      std::u16string&& title,
      GURL&& url,
      GURL&& referrer_url,
      int referrer_policy,
      std::optional<url::Origin>&& initiator_origin);
};

#endif  // CHROME_BROWSER_TAB_WEB_CONTENTS_STATE_H_
