// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/web_contents_state.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/jni_bytebuffer.h"
#include "base/android/jni_string.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/pickle.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/common/webui_url_constants.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/session_command.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/page_transition_types.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/tab/jni_headers/WebContentsState_jni.h"

using content::BrowserContext;
using content::NavigationController;
using content::WebContents;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace {

// Represents the un-pickled header of a WebContentsState buffer.
struct StateHeader {
  bool is_off_the_record = false;
  int entry_count = 0;
  int current_entry_index = 0;
};

// Max size for serialized navigation entries taken from
// CommandStorageManager::CreateUpdateTabNavigationCommand, leaving headroom for
// session command overhead.
constexpr size_t kSessionCommandOverheadBytes = 1024;
constexpr size_t kMaxNavigationStateSize =
    std::numeric_limits<sessions::SessionCommand::size_type>::max() -
    kSessionCommandOverheadBytes;

ScopedJavaLocalRef<JByteBuffer> CreateByteBufferDirect(JNIEnv* env, int size) {
  return jni_zero::ByteBufferAllocateDirect(env, size);
}

void WriteStateHeaderToPickle(const StateHeader& header, base::Pickle* pickle) {
  pickle->WriteBool(header.is_off_the_record);
  pickle->WriteInt(header.entry_count);
  pickle->WriteInt(header.current_entry_index);
}

bool ReadStateHeaderFromPickle(base::PickleIterator* iter,
                               StateHeader* header) {
  return iter->ReadBool(&header->is_off_the_record) &&
         iter->ReadInt(&header->entry_count) &&
         iter->ReadInt(&header->current_entry_index);
}

// Populates `pickle` in place. `base::Pickle` has no move constructor, so
// wrapping a returned Pickle in std::optional or std::unique_ptr would
// deep-copy it.
void WriteSerializedNavigationsIntoPickle(
    bool is_off_the_record,
    base::span<const sessions::SerializedNavigationEntry> navigations,
    int current_entry,
    base::Pickle& pickle) {
  WriteStateHeaderToPickle({.is_off_the_record = is_off_the_record,
                            .entry_count = static_cast<int>(navigations.size()),
                            .current_entry_index = current_entry},
                           &pickle);

  // Write out all of the NavigationEntrys.
  for (const auto& navigation : navigations) {
    // Write each SerializedNavigationEntry as a separate pickle to avoid
    // optional reads of one tab bleeding into the next tab's data.
    base::Pickle tab_navigation_pickle;
    navigation.WriteToPickle(kMaxNavigationStateSize, &tab_navigation_pickle);
    pickle.WriteInt(tab_navigation_pickle.size());
    pickle.WriteBytes(tab_navigation_pickle.AsBytes());
  }
}

ScopedJavaLocalRef<JByteBuffer> WriteSerializedNavigationsAsByteBuffer(
    JNIEnv* env,
    bool is_off_the_record,
    base::span<const sessions::SerializedNavigationEntry> navigations,
    int current_entry) {
  base::Pickle pickle;
  WriteSerializedNavigationsIntoPickle(is_off_the_record, navigations,
                                       current_entry, pickle);
  ScopedJavaLocalRef<JByteBuffer> buffer =
      CreateByteBufferDirect(env, static_cast<int>(pickle.size()));
  if (buffer) {
    base::span<uint8_t> buffer_span =
        base::android::JavaByteBufferToMutableSpan(env, buffer);
    buffer_span.copy_from(pickle);
  }
  return buffer;
}

std::vector<sessions::SerializedNavigationEntry> SerializeNavigations(
    base::span<content::NavigationEntry* const> navigations) {
  std::vector<sessions::SerializedNavigationEntry> serialized;
  serialized.reserve(navigations.size());
  for (size_t i = 0; i < navigations.size(); ++i) {
    serialized.push_back(
        sessions::ContentSerializedNavigationBuilder::FromNavigationEntry(
            static_cast<int>(i), navigations[i]));
  }
  return serialized;
}

// Common implementation for GetContentsStateAsByteBuffer() and
// CreateContentsStateAsByteBuffer(). Does not assume ownership of the
// navigations.
ScopedJavaLocalRef<JByteBuffer> WriteNavigationsAsByteBuffer(
    JNIEnv* env,
    bool is_off_the_record,
    base::span<content::NavigationEntry* const> navigations,
    int current_entry) {
  std::vector<sessions::SerializedNavigationEntry> serialized =
      SerializeNavigations(navigations);
  return WriteSerializedNavigationsAsByteBuffer(env, is_off_the_record,
                                                serialized, current_entry);
}

std::unique_ptr<content::NavigationEntry> CreatePendingNavigationEntry(
    BrowserContext* browser_context,
    std::u16string&& title,
    GURL&& url,
    GURL&& referrer_url,
    int referrer_policy,
    std::optional<url::Origin>&& optional_initiator_origin) {
  content::Referrer referrer;
  if (!referrer_url.is_empty()) {
    referrer.url = std::move(referrer_url);
    referrer.policy = content::Referrer::ConvertToPolicy(referrer_policy);
  }

  url::Origin initiator_origin =
      std::move(optional_initiator_origin).value_or(url::Origin());
  // TODO(crbug.com/40062134): Deal with getting initiator_base_url
  // plumbed here too.
  auto navigation_entry = content::NavigationController::CreateNavigationEntry(
      std::move(url), referrer, initiator_origin,
      /* initiator_base_url= */ std::nullopt, ui::PAGE_TRANSITION_LINK,
      /* is_renderer_initiated= */ true,
      /* extra_headers= */ "", browser_context,
      /* blob_url_loader_factory= */ nullptr);
  navigation_entry->SetTitle(std::move(title));
  return navigation_entry;
}

bool WriteContentsStateToPickle(content::WebContents* web_contents,
                                base::Pickle& pickle) {
  if (!web_contents) {
    return false;
  }

  content::NavigationController& controller = web_contents->GetController();
  // Don't try to persist initial NavigationEntry, as it is not actually
  // associated with any navigation and will just result in about:blank on
  // session restore.
  if (!controller.GetLastCommittedEntry() ||
      controller.GetLastCommittedEntry()->IsInitialEntry()) {
    return false;
  }

  const int entry_count = controller.GetEntryCount();
  std::vector<content::NavigationEntry*> navigations(entry_count);
  for (int i = 0; i < entry_count; ++i) {
    navigations[i] = controller.GetEntryAtIndex(i);
  }

  std::vector<sessions::SerializedNavigationEntry> serialized =
      SerializeNavigations(navigations);
  WriteSerializedNavigationsIntoPickle(
      web_contents->GetBrowserContext()->IsOffTheRecord(), serialized,
      controller.GetLastCommittedEntryIndex(), pickle);
  return true;
}

}  // namespace

WebContentsStateByteBuffer::WebContentsStateByteBuffer(
    ScopedJavaLocalRef<JByteBuffer> web_contents_byte_buffer_result,
    int saved_state_version)
    : state_version_(saved_state_version) {
  java_buffer_.Reset(web_contents_byte_buffer_result);
}

WebContentsStateByteBuffer::~WebContentsStateByteBuffer() = default;

WebContentsStateByteBuffer& WebContentsStateByteBuffer::operator=(
    WebContentsStateByteBuffer&& other) noexcept = default;
WebContentsStateByteBuffer::WebContentsStateByteBuffer(
    WebContentsStateByteBuffer&& other) noexcept = default;

base::span<const uint8_t> WebContentsStateByteBuffer::GetBuffer() const {
  return base::android::JavaByteBufferToSpan(jni_zero::AttachCurrentThread(),
                                             java_buffer_);
}

// static
std::unique_ptr<base::Pickle> WebContentsState::WriteContentsStateAsPickle(
    content::WebContents* web_contents) {
  auto pickle = std::make_unique<base::Pickle>();
  if (!WriteContentsStateToPickle(web_contents, *pickle)) {
    return nullptr;
  }
  return pickle;
}

ScopedJavaLocalRef<JByteBuffer> WebContentsState::GetContentsStateAsByteBuffer(
    JNIEnv* env,
    content::WebContents* web_contents) {
  base::Pickle pickle;
  if (!WriteContentsStateToPickle(web_contents, pickle)) {
    return nullptr;
  }

  ScopedJavaLocalRef<JByteBuffer> buffer =
      CreateByteBufferDirect(env, static_cast<int>(pickle.size()));
  if (buffer) {
    base::span<uint8_t> buffer_span =
        base::android::JavaByteBufferToMutableSpan(env, buffer);
    buffer_span.copy_from(pickle);
  }
  return buffer;
}

// static
ScopedJavaLocalRef<JByteBuffer>
WebContentsState::CreateContentsStateAsByteBuffer(
    JNIEnv* env,
    bool is_off_the_record,
    base::span<const sessions::SerializedNavigationEntry> navigations,
    int current_entry) {
  if (navigations.empty() || current_entry < 0 ||
      static_cast<size_t>(current_entry) >= navigations.size()) {
    return nullptr;
  }
  return WriteSerializedNavigationsAsByteBuffer(env, is_off_the_record,
                                                navigations, current_entry);
}

ScopedJavaLocalRef<JByteBuffer>
WebContentsState::DeleteNavigationEntriesFromByteBuffer(
    JNIEnv* env,
    base::span<const uint8_t> buffer,
    int saved_state_version,
    const DeletionPredicate& predicate) {
  bool is_off_the_record;
  int current_entry_index;
  std::vector<sessions::SerializedNavigationEntry> navigations;
  bool success = WebContentsState::ExtractNavigationEntries(
      buffer, saved_state_version, &is_off_the_record, &current_entry_index,
      &navigations);
  if (!success) {
    return nullptr;
  }

  size_t original_size = navigations.size();
  int deleted_navigations = 0;
  size_t write_index = 0;
  for (size_t read_index = 0; read_index < original_size; ++read_index) {
    sessions::SerializedNavigationEntry& navigation = navigations[read_index];
    if (current_entry_index != navigation.index() &&
        predicate.Run(navigations[read_index])) {
      deleted_navigations++;
    } else {
      // Adjust indices according to number of deleted navigations.
      if (current_entry_index == navigation.index()) {
        current_entry_index -= deleted_navigations;
      }
      navigation.set_index(navigation.index() - deleted_navigations);
      if (write_index != read_index) {
        navigations[write_index] = std::move(navigation);
      }
      write_index++;
    }
  }

  if (write_index == original_size) {
    return nullptr;
  }

  navigations.resize(write_index);

  return WriteSerializedNavigationsAsByteBuffer(
      env, is_off_the_record, navigations, current_entry_index);
}

std::unique_ptr<WebContents> WebContentsState::RestoreContentsFromByteBuffer(
    BrowserContext* browser_context,
    base::span<const uint8_t> buffer,
    int saved_state_version,
    bool initially_hidden,
    bool no_renderer) {
  bool is_off_the_record = browser_context->IsOffTheRecord();
  int current_entry_index;
  std::vector<sessions::SerializedNavigationEntry> navigations;
  bool success = WebContentsState::ExtractNavigationEntries(
      buffer, saved_state_version, &is_off_the_record, &current_entry_index,
      &navigations);
  if (!success) {
    return nullptr;
  }

  std::vector<std::unique_ptr<content::NavigationEntry>> entries =
      sessions::ContentSerializedNavigationBuilder::ToNavigationEntries(
          navigations, browser_context);

  WebContents::CreateParams params(browser_context);

  params.initially_hidden = initially_hidden;
  if (no_renderer) {
    params.desired_renderer_state =
        WebContents::CreateParams::kNoRendererProcess;
  }
  std::unique_ptr<WebContents> web_contents(WebContents::Create(params));
  web_contents->GetController().Restore(
      current_entry_index, content::RestoreType::kRestored, &entries);
  return web_contents;
}

std::unique_ptr<WebContents> WebContentsState::RestoreContentsFromByteBuffer(
    BrowserContext* browser_context,
    const WebContentsStateByteBuffer* byte_buffer,
    bool initially_hidden,
    bool no_renderer) {
  if (!byte_buffer) {
    return nullptr;
  }
  return WebContentsState::RestoreContentsFromByteBuffer(
      browser_context, byte_buffer->GetBuffer(), byte_buffer->state_version(),
      initially_hidden, no_renderer);
}

bool WebContentsState::ExtractNavigationEntries(
    base::span<const uint8_t> buffer,
    int saved_state_version,
    bool* is_off_the_record,
    int* current_entry_index,
    std::vector<sessions::SerializedNavigationEntry>* navigations) {
  base::PickleIterator iter = base::PickleIterator::WithData(buffer);
  StateHeader header;
  if (!ReadStateHeaderFromPickle(&iter, &header)) {
    LOG(ERROR) << "Failed to restore state from byte array (length="
               << buffer.size() << ").";
    return false;
  }
  *is_off_the_record = header.is_off_the_record;
  *current_entry_index = header.current_entry_index;

  // Support for versions 0 and 1 is removed in M142/M143. Metrics suggests
  // in-the-wild usage is virtually non-existent (see crbug.com/41493935).
  if (saved_state_version < kMinSupportedVersion) {
    LOG(ERROR) << "Unsupported saved_state_version: " << saved_state_version;
    return false;
  }

  // `saved_state_version` == 2 and greater.
  navigations->reserve(header.entry_count);
  for (int i = 0; i < header.entry_count; ++i) {
    // Read each SerializedNavigationEntry as a separate pickle to avoid
    // optional reads of one tab bleeding into the next tab's data.
    std::optional<base::span<const uint8_t>> tab_entry = iter.ReadData();
    if (!tab_entry.has_value()) {
      LOG(ERROR) << "Failed to restore tab entry from byte array.";
      return false;  // It's dangerous to keep deserializing now, give up.
    }
    base::PickleIterator tab_navigation_pickle_iterator =
        base::PickleIterator::WithData(*tab_entry);
    sessions::SerializedNavigationEntry nav;
    if (!nav.ReadFromPickle(&tab_navigation_pickle_iterator)) {
      return false;  // If we failed to read a navigation, give up on others.
    }

    navigations->push_back(std::move(nav));
  }

  // Validate the data.
  if (*current_entry_index < 0 ||
      *current_entry_index >= static_cast<int>(navigations->size())) {
    return false;
  }

  return true;
}

bool WebContentsState::ExtractMetadata(base::span<const uint8_t> buffer,
                                       int saved_state_version,
                                       bool* is_off_the_record,
                                       int* entry_count,
                                       std::u16string* title,
                                       std::string* virtual_url) {
  if (saved_state_version != kCurrentVersion) {
    return false;
  }

  base::PickleIterator iter = base::PickleIterator::WithData(buffer);
  StateHeader header;
  if (!ReadStateHeaderFromPickle(&iter, &header)) {
    return false;
  }

  if (header.current_entry_index < 0 ||
      header.current_entry_index >= header.entry_count) {
    return false;
  }

  // Skip entries before the active one.
  for (int i = 0; i < header.current_entry_index; ++i) {
    if (!iter.ReadData().has_value()) {
      return false;
    }
  }

  // Read the active entry.
  std::optional<base::span<const uint8_t>> active_tab_entry = iter.ReadData();
  if (!active_tab_entry.has_value()) {
    return false;
  }

  base::PickleIterator tab_navigation_pickle_iterator =
      base::PickleIterator::WithData(*active_tab_entry);
  int index;
  if (!tab_navigation_pickle_iterator.ReadInt(&index) ||
      !tab_navigation_pickle_iterator.ReadString(virtual_url) ||
      !tab_navigation_pickle_iterator.ReadString16(title)) {
    return false;
  }

  *is_off_the_record = header.is_off_the_record;
  *entry_count = header.entry_count;

  // To match the sanitization in ChromeSerializedNavigationDriver::Sanitize.
  if (!search::IsWebUiNtpEnabledForDesktopAndroid()) {
    std::string_view newtab_no_slash = chrome::kChromeUINewTabURL;
    if (!newtab_no_slash.empty() && newtab_no_slash.back() == '/') {
      newtab_no_slash.remove_suffix(1);
    }
    if (*virtual_url == chrome::kChromeUINewTabURL ||
        *virtual_url == newtab_no_slash) {
      *virtual_url = chrome::kChromeUINativeNewTabURL;
    }
  }

  return true;
}

ScopedJavaLocalRef<JByteBuffer>
WebContentsState::CreateSingleNavigationStateAsByteBuffer(
    JNIEnv* env,
    BrowserContext* browser_context,
    std::u16string&& title,
    GURL&& url,
    GURL&& referrer_url,
    int referrer_policy,
    std::optional<url::Origin>&& initiator_origin) {
  bool is_off_the_record = browser_context->IsOffTheRecord();
  std::unique_ptr<content::NavigationEntry> entry =
      CreatePendingNavigationEntry(browser_context, std::move(title),
                                   std::move(url), std::move(referrer_url),
                                   referrer_policy,
                                   std::move(initiator_origin));

  content::NavigationEntry* entry_ptr = entry.get();
  return WriteNavigationsAsByteBuffer(env, is_off_the_record,
                                      base::span_from_ref(entry_ptr), 0);
}

base::Pickle WebContentsState::CreateSingleNavigationStateAsPickle(
    BrowserContext* browser_context,
    std::u16string title,
    const GURL& url,
    content::Referrer referrer,
    url::Origin initiator_origin) {
  std::unique_ptr<content::NavigationEntry> navigation_entry =
      content::NavigationController::CreateNavigationEntry(
          url, referrer, initiator_origin,
          /* initiator_base_url= */ std::nullopt, ui::PAGE_TRANSITION_LINK,
          /* is_renderer_initiated= */ true,
          /* extra_headers= */ "", browser_context,
          /* blob_url_loader_factory= */ nullptr);
  navigation_entry->SetTitle(std::move(title));

  content::NavigationEntry* entry_ptr = navigation_entry.get();
  std::vector<sessions::SerializedNavigationEntry> serialized =
      SerializeNavigations(base::span_from_ref(entry_ptr));

  base::Pickle pickle;
  WriteSerializedNavigationsIntoPickle(browser_context->IsOffTheRecord(),
                                       serialized, 0, pickle);
  return pickle;
}

ScopedJavaLocalRef<JByteBuffer> WebContentsState::AppendPendingNavigation(
    JNIEnv* env,
    BrowserContext* browser_context,
    base::span<const uint8_t> buffer,
    int saved_state_version,
    bool clobber_current_entry,
    std::u16string&& title,
    GURL&& url,
    GURL&& referrer_url,
    int referrer_policy,
    std::optional<url::Origin>&& initiator_origin) {
  bool is_off_the_record;
  bool is_context_off_the_record = browser_context->IsOffTheRecord();
  int current_entry_index;
  std::vector<sessions::SerializedNavigationEntry> navigations;
  bool success = WebContentsState::ExtractNavigationEntries(
      buffer, saved_state_version, &is_off_the_record, &current_entry_index,
      &navigations);

  bool safeToAppend = success && is_context_off_the_record == is_off_the_record;
  base::UmaHistogramBoolean(
      "Tabs.DeserializationResultForAppendPendingNavigation", safeToAppend);
  if (!safeToAppend) {
    LOG(WARNING) << "Failed to deserialize navigation entries, clobbering "
                    "previous navigation state.";
    return CreateSingleNavigationStateAsByteBuffer(
        env, browser_context, std::move(title), std::move(url),
        std::move(referrer_url), referrer_policy, std::move(initiator_origin));
  }

  int new_entry_index = current_entry_index + (clobber_current_entry ? 0 : 1);
  navigations.erase(std::next(navigations.begin(), new_entry_index),
                    navigations.end());

  std::unique_ptr<content::NavigationEntry> new_entry =
      CreatePendingNavigationEntry(browser_context, std::move(title),
                                   std::move(url), std::move(referrer_url),
                                   referrer_policy,
                                   std::move(initiator_origin));
  navigations.push_back(
      sessions::ContentSerializedNavigationBuilder::FromNavigationEntry(
          new_entry_index, new_entry.get()));

  return WriteSerializedNavigationsAsByteBuffer(env, is_off_the_record,
                                                navigations, new_entry_index);
}

// Static JNI methods.

static content::WebContents* JNI_WebContentsState_RestoreContentsFromByteBuffer(
    JNIEnv* env,
    Profile* profile,
    JavaRef<JByteBuffer> state,
    int32_t saved_state_version,
    bool initially_hidden,
    bool no_renderer) {
  base::span<const uint8_t> span =
      base::android::JavaByteBufferToSpan(env, state);

  return WebContentsState::RestoreContentsFromByteBuffer(
             profile, span, saved_state_version, initially_hidden, no_renderer)
      .release();
}

static ScopedJavaLocalRef<JByteBuffer>
JNI_WebContentsState_GetContentsStateAsByteBuffer(JNIEnv* env,
                                                  WebContents* web_contents) {
  return WebContentsState::GetContentsStateAsByteBuffer(env, web_contents);
}

static ScopedJavaLocalRef<JByteBuffer>
JNI_WebContentsState_DeleteNavigationEntries(JNIEnv* env,
                                             JavaRef<JByteBuffer> state,
                                             int32_t saved_state_version,
                                             int64_t predicate_ptr) {
  base::span<const uint8_t> span =
      base::android::JavaByteBufferToSpan(env, state);

  const auto* predicate =
      reinterpret_cast<WebContentsState::DeletionPredicate*>(predicate_ptr);

  return WebContentsState::DeleteNavigationEntriesFromByteBuffer(
      env, span, saved_state_version, *predicate);
}

static ScopedJavaLocalRef<JByteBuffer>
JNI_WebContentsState_CreateSingleNavigationStateAsByteBuffer(
    JNIEnv* env,
    Profile* profile,
    std::u16string&& title,
    const std::string& url,
    const std::string& referrer_url,
    int32_t referrer_policy,
    std::optional<url::Origin>&& initiator_origin) {
  return WebContentsState::CreateSingleNavigationStateAsByteBuffer(
      env, profile, std::move(title), GURL(url), GURL(referrer_url),
      referrer_policy, std::move(initiator_origin));
}

static ScopedJavaLocalRef<JByteBuffer>
JNI_WebContentsState_AppendPendingNavigation(
    JNIEnv* env,
    Profile* profile,
    JavaRef<JByteBuffer> state,
    int32_t saved_state_version,
    bool clobber_current_entry,
    std::u16string&& title,
    const std::string& url,
    const std::string& referrer_url,
    int32_t referrer_policy,
    std::optional<url::Origin>&& initiator_origin) {
  base::span<const uint8_t> span =
      base::android::JavaByteBufferToSpan(env, state);

  return WebContentsState::AppendPendingNavigation(
      env, profile, span, saved_state_version, clobber_current_entry,
      std::move(title), GURL(url), GURL(referrer_url), referrer_policy,
      std::move(initiator_origin));
}

static ScopedJavaLocalRef<JWebContentsState_WebContentsStateMetadata>
JNI_WebContentsState_GetMetadata(JNIEnv* env,
                                 JavaRef<JByteBuffer> state,
                                 int32_t saved_state_version) {
  base::span<const uint8_t> span =
      base::android::JavaByteBufferToSpan(env, state);

  bool is_off_the_record = false;
  int entry_count = 0;
  std::u16string title;
  std::string virtual_url;

  if (!WebContentsState::ExtractMetadata(span, saved_state_version,
                                         &is_off_the_record, &entry_count,
                                         &title, &virtual_url)) {
    return nullptr;
  }

  return WebContentsStateJni::createMetadata(env, title, virtual_url,
                                             is_off_the_record, entry_count);
}

DEFINE_JNI(WebContentsState)
