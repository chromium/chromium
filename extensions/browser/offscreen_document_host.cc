// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/offscreen_document_host.h"

#include "base/check.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace extensions {

OffscreenDocumentHost::OffscreenDocumentHost(
    const Extension& extension,
    content::BrowserContext* browser_context,
    const GURL& url)
    : ExtensionHost(&extension,
                    browser_context,
                    url,
                    mojom::ViewType::kOffscreenDocument) {
  DCHECK_EQ(url::Origin::Create(url), extension.origin());
  DCHECK_GE(extension.manifest_version(), 3);
}

OffscreenDocumentHost::~OffscreenDocumentHost() = default;

void OffscreenDocumentHost::OnDidStopFirstLoad() {
  // Nothing to do for offscreen documents.
}

bool OffscreenDocumentHost::IsBackgroundPage() const {
  return false;
}

}  // namespace extensions
