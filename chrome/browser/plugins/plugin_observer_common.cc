// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/plugins/plugin_observer_common.h"

#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/referrer.h"
#include "url/gurl.h"
#include "url/origin.h"

bool CanOpenPdfUrl(content::RenderFrameHost& render_frame_host,
                   const GURL& url,
                   content::Referrer* referrer) {
  if (!render_frame_host.IsActive()) {
    return false;
  }

  if (!content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
          render_frame_host.GetProcess()->GetDeprecatedID(), url)) {
    return false;
  }

  // Clear the referrer URL for opaque origins (e.g., sandboxed frames) because
  // Referrer::SanitizeForRequest() only inspects the URL scheme, not origin
  // opaqueness.
  const GURL referrer_url = render_frame_host.GetLastCommittedOrigin().opaque()
                                ? GURL()
                                : render_frame_host.GetLastCommittedURL();
  *referrer = content::Referrer::SanitizeForRequest(
      url, content::Referrer(referrer_url,
                             network::mojom::ReferrerPolicy::kDefault));
  return true;
}
