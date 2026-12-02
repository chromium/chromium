// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/handoff/handoff_bridge.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "components/send_tab_to_self/page_context.h"
#include "components/send_tab_to_self/proto_conversions.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/sync/protocol/send_tab_to_self_specifics.pb.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/HandoffBridge_jni.h"

namespace handoff {

std::vector<uint8_t> ExtractPageContext(content::WebContents* web_contents) {
  // 1. Never extract form fields from null or Off-The-Record WebContents.
  if (!web_contents || web_contents->GetBrowserContext()->IsOffTheRecord()) {
    return {};
  }

  // 2. Require a valid HTTP/HTTPS committed URL with no pending navigation.
  const GURL& committed_url = web_contents->GetLastCommittedURL();
  if (!send_tab_to_self::SendTabToSelfEntry::IsValidUrl(committed_url) ||
      committed_url != web_contents->GetVisibleURL()) {
    return {};
  }

  // 3. Extract non-empty, user-modified or autofilled fields from the main
  // frame's origin.
  send_tab_to_self::PageContext page_context;
  page_context.form_field_info =
      send_tab_to_self::ExtractFormFieldsFromWebContents(web_contents,
                                                         committed_url);
  if (page_context.form_field_info.fields.empty()) {
    return {};
  }

  // 4. Bind the proto to the fragment-free document URL so scroll directives
  // appended on Handoff cannot diverge from PageContextFromProto on receive.
  const GURL context_url = committed_url.GetWithoutRef();

  // 5. Serialize to `PageContext` proto if within the 4 KB size limit.
  sync_pb::PageContext proto =
      send_tab_to_self::PageContextToProto(page_context, context_url);
  const size_t size = proto.ByteSizeLong();
  if (size == 0 || size > send_tab_to_self::kMaxPageContextSizeBytes) {
    return {};
  }
  std::vector<uint8_t> bytes(size);
  if (!proto.SerializeToArray(bytes.data(), static_cast<int>(size))) {
    return {};
  }
  return bytes;
}

static std::vector<uint8_t> JNI_HandoffBridge_ExtractPageContext(
    JNIEnv* env,
    content::WebContents* web_contents) {
  return ExtractPageContext(web_contents);
}

}  // namespace handoff

DEFINE_JNI(HandoffBridge)
