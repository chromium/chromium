// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/handoff/handoff_bridge.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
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

namespace {

void RecordExtractionOutcome(HandoffFormExtractionOutcome outcome) {
  base::UmaHistogramEnumeration(
      "Android.Handoff.FormPropagation.ExtractionOutcome", outcome);
}

}  // namespace

std::vector<uint8_t> ExtractPageContext(content::WebContents* web_contents) {
  // 1. Never extract form fields from null or Off-The-Record WebContents.
  if (!web_contents || web_contents->GetBrowserContext()->IsOffTheRecord()) {
    return {};
  }

  // 2. Require a valid HTTP/HTTPS visible URL with no pending navigation.
  // Validate visible_url before checking mismatch so pending navigations to
  // non-HTTP(S) pages (e.g. chrome://dino/ or about:blank) do not record
  // kUrlMismatch, while initial pending HTTP(S) navigations still do.
  const GURL& visible_url = web_contents->GetVisibleURL();
  if (!send_tab_to_self::SendTabToSelfEntry::IsValidUrl(visible_url)) {
    return {};
  }
  const GURL& committed_url = web_contents->GetLastCommittedURL();
  if (committed_url != visible_url) {
    RecordExtractionOutcome(HandoffFormExtractionOutcome::kUrlMismatch);
    return {};
  }

  // 3. Extract non-empty, user-modified or autofilled fields from the main
  // frame's origin.
  send_tab_to_self::PageContext page_context;
  page_context.form_field_info =
      send_tab_to_self::ExtractFormFieldsFromWebContents(web_contents,
                                                         committed_url);
  if (page_context.form_field_info.fields.empty()) {
    RecordExtractionOutcome(HandoffFormExtractionOutcome::kEmptyFormData);
    return {};
  }

  // 4. Bind the proto to the fragment-free document URL so scroll directives
  // appended on Handoff cannot diverge from PageContextFromProto on receive.
  const GURL context_url = committed_url.GetWithoutRef();

  // 5. Serialize to `PageContext` proto and record pre-cap size before
  // enforcing the 4 KB size limit.
  sync_pb::PageContext proto =
      send_tab_to_self::PageContextToProto(page_context, context_url);
  const size_t size = proto.ByteSizeLong();
  if (size == 0) {
    RecordExtractionOutcome(HandoffFormExtractionOutcome::kEmptyFormData);
    return {};
  }
  base::UmaHistogramCounts100000(
      "Android.Handoff.FormPropagation.PayloadSizeBytes",
      base::saturated_cast<int>(size));
  if (size > send_tab_to_self::kMaxPageContextSizeBytes) {
    RecordExtractionOutcome(
        HandoffFormExtractionOutcome::kExceedsMaxPayloadSize);
    return {};
  }
  std::vector<uint8_t> bytes(size);
  if (!proto.SerializeToArray(bytes.data(), static_cast<int>(size))) {
    return {};
  }
  RecordExtractionOutcome(HandoffFormExtractionOutcome::kPopulatable);
  return bytes;
}

static std::vector<uint8_t> JNI_HandoffBridge_ExtractPageContext(
    JNIEnv* env,
    content::WebContents* web_contents) {
  return ExtractPageContext(web_contents);
}

}  // namespace handoff

DEFINE_JNI(HandoffBridge)
