// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/browser_url_rewriter_impl.h"

#import "base/check.h"
#import "base/no_destructor.h"
#import "base/notreached.h"
#import "base/strings/string_util.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/web_client.h"
#import "url/gurl.h"
#import "url/url_constants.h"

namespace web {

namespace {

// Rewrites `javascript:` URLs to `about:blank` so browser-initiated URL
// rewriting never produces an executable `javascript:` navigation target.
// Like the other rewriters in this file, it is only invoked by
// `RewriteURLWithWriters()`, which guarantees `url` is non-null.
bool HandleJavaScriptURL(GURL* url, BrowserState* browser_state) {
  if (url->SchemeIs(url::kJavaScriptScheme)) {
    *url = GURL(url::kAboutBlankURL);
    return true;
  }
  return false;
}

// Handles rewriting `view-source:` URLs for what we'll actually load. Since
// WebUI-based view-source isn't supported on iOS, strip out the scheme only
// when the inner URL is a valid `http:` or `https:` URL. This gracefully
// handles tabs synced from other platforms while preventing arbitrary scheme
// smuggling (e.g., `view-source:javascript:`) and unwrapping into app-specific
// URLs.
bool HandleViewSource(GURL* url, BrowserState* browser_state) {
  if (!url->SchemeIs(url::kViewSourceScheme)) {
    return false;
  }
  GURL inner_url(url->GetContentPiece());
  if (!inner_url.is_valid() || !inner_url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  // Load the inner URL instead.
  *url = std::move(inner_url);
  return true;
}
}  // namespace

// static
BrowserURLRewriter* BrowserURLRewriter::GetInstance() {
  return BrowserURLRewriterImpl::GetInstance();
}

// static
bool BrowserURLRewriter::RewriteURLWithWriters(
    GURL* url,
    web::BrowserState* browser_state,
    const std::vector<BrowserURLRewriter::URLRewriter>& rewriters) {
  if (!url) {
    NOTREACHED(base::NotFatalUntil::M164);
    return false;
  }
  bool rewritten = false;
  for (URLRewriter rewriter : rewriters) {
    if ((rewritten = rewriter(url, browser_state))) {
      break;
    }
  }
  // Defense-in-depth: never allow URL rewriting to produce a `javascript:` URL
  // (e.g., via unwrapping a nested scheme or a custom rewriter).
  if (HandleJavaScriptURL(url, browser_state)) {
    rewritten = true;
  }
  return rewritten;
}

// static
BrowserURLRewriterImpl* BrowserURLRewriterImpl::GetInstance() {
  static base::NoDestructor<BrowserURLRewriterImpl> instance;
  return instance.get();
}

BrowserURLRewriterImpl::BrowserURLRewriterImpl() {
  AddURLRewriter(&HandleJavaScriptURL);

  web::WebClient* web_client = web::GetWebClient();
  if (web_client) {
    web_client->PostBrowserURLRewriterCreation(this);
  }

  // view-source:
  AddURLRewriter(&HandleViewSource);
}

BrowserURLRewriterImpl::~BrowserURLRewriterImpl() {}

void BrowserURLRewriterImpl::AddURLRewriter(URLRewriter rewriter) {
  DCHECK(rewriter);
  url_rewriters_.push_back(rewriter);
}

bool BrowserURLRewriterImpl::RewriteURLIfNecessary(
    GURL* url,
    BrowserState* browser_state) {
  return BrowserURLRewriter::RewriteURLWithWriters(url, browser_state,
                                                   url_rewriters_);
}

}  // namespace web
