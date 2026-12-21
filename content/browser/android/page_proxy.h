// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ANDROID_PAGE_PROXY_H_
#define CONTENT_BROWSER_ANDROID_PAGE_PROXY_H_

#include <cstdint>
#include <optional>

#include "base/android/jni_string.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "content/public/android/content_public_browser_jni/Page_shared_jni.h"
#include "net/http/http_request_headers.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

namespace content {

class PageImpl;

// JNI Bridge in between:
// - [C++] Page
// - [Java] Page
class PageProxy final {
 public:
  explicit PageProxy(PageImpl& cpp_page);
  ~PageProxy();

  void WillDeletePage(bool is_prerendering);

  jni_zero::ScopedJavaLocalRef<JPage> GetJavaPage() const;

  // Fetches the link-rel canonical URL of the page's main document from the
  // renderer process. Validated only to be an HTTP(S) URL (may be
  // cross-origin) and should not be considered trustworthy.
  void GetCanonicalUrl(
      base::OnceCallback<void(const std::optional<GURL>&)> callback) const;

 private:
  // `PageProxy` is owned by `PageImpl`, so this reference always outlives
  // `this`.
  const raw_ref<PageImpl> cpp_page_;
  int64_t java_peer_id_ = 0;
};

}  // namespace content

#endif  // CONTENT_BROWSER_ANDROID_PAGE_PROXY_H_
