// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_URL_LOADING_MODEL_JAVA_SCRIPT_URL_TARGET_H_
#define IOS_CHROME_BROWSER_URL_LOADING_MODEL_JAVA_SCRIPT_URL_TARGET_H_

#include "ios/web/public/web_state_id.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace web {
class WebState;
}  // namespace web

// Represents the intended target page of a `javascript:` URL (the WebState ID,
// last committed URL, and main-frame security origin), used to check that the
// active tab is still on that page before running the script.
class JavaScriptURLTarget {
 public:
  // Captures the current page of `web_state`. Without a main frame (including
  // briefly right after a navigation commits, before frame registration),
  // nothing is captured and `Matches()` always returns false. Failing closed
  // in that window is an accepted limitation to keep this check simple rather
  // than desired behavior.
  static JavaScriptURLTarget Capture(web::WebState* web_state);

  // Creates an empty target that never matches.
  JavaScriptURLTarget();
  JavaScriptURLTarget(const JavaScriptURLTarget&);
  JavaScriptURLTarget& operator=(const JavaScriptURLTarget&);
  JavaScriptURLTarget(JavaScriptURLTarget&&);
  JavaScriptURLTarget& operator=(JavaScriptURLTarget&&);
  ~JavaScriptURLTarget();

  // Returns whether `web_state` is the same WebState and is still on the
  // captured page (same last committed URL, same main-frame security origin,
  // and no pending navigation).
  bool Matches(web::WebState* web_state) const;

 private:
  web::WebStateID web_state_id_;
  GURL last_committed_url_;
  url::Origin origin_;
};

#endif  // IOS_CHROME_BROWSER_URL_LOADING_MODEL_JAVA_SCRIPT_URL_TARGET_H_
