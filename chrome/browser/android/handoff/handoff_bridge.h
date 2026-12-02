// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_HANDOFF_HANDOFF_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_HANDOFF_HANDOFF_BRIDGE_H_

#include <cstdint>
#include <vector>

namespace content {
class WebContents;
}  // namespace content

namespace handoff {

// Extracts user-modified or autofilled form fields from `web_contents` and
// serializes them into a `sync_pb::PageContext` byte vector whose URL is the
// committed URL without its fragment. Returns an empty vector if `web_contents`
// is null or Off-The-Record, the committed URL is invalid or has a pending
// navigation, no extractable fields exist, or the serialized proto exceeds
// `send_tab_to_self::kMaxPageContextSizeBytes`.
std::vector<uint8_t> ExtractPageContext(content::WebContents* web_contents);

}  // namespace handoff

#endif  // CHROME_BROWSER_ANDROID_HANDOFF_HANDOFF_BRIDGE_H_
