// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/url_loading/model/java_script_url_target.h"

#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"

namespace {

// Returns the main frame of `web_state` in the page content world, if any.
web::WebFrame* GetMainWebFrame(web::WebState* web_state) {
  web::WebFramesManager* web_frames_manager =
      web_state->GetPageWorldWebFramesManager();
  return web_frames_manager ? web_frames_manager->GetMainWebFrame() : nullptr;
}

}  // namespace

// static
JavaScriptURLTarget JavaScriptURLTarget::Capture(web::WebState* web_state) {
  JavaScriptURLTarget target;
  if (!web_state) {
    return target;
  }
  if (web::WebFrame* main_frame = GetMainWebFrame(web_state)) {
    target.web_state_id_ = web_state->GetUniqueIdentifier();
    target.last_committed_url_ = web_state->GetLastCommittedURL();
    target.origin_ = main_frame->GetSecurityOrigin();
  }
  return target;
}

JavaScriptURLTarget::JavaScriptURLTarget() = default;
JavaScriptURLTarget::JavaScriptURLTarget(const JavaScriptURLTarget&) = default;
JavaScriptURLTarget& JavaScriptURLTarget::operator=(
    const JavaScriptURLTarget&) = default;
JavaScriptURLTarget::JavaScriptURLTarget(JavaScriptURLTarget&&) = default;
JavaScriptURLTarget& JavaScriptURLTarget::operator=(JavaScriptURLTarget&&) =
    default;
JavaScriptURLTarget::~JavaScriptURLTarget() = default;

bool JavaScriptURLTarget::Matches(web::WebState* web_state) const {
  if (!web_state || !web_state_id_.valid() ||
      web_state->GetUniqueIdentifier() != web_state_id_) {
    return false;
  }
  // The script runs in the last committed page.
  if (web_state->GetLastCommittedURL() != last_committed_url_) {
    return false;
  }
  // Pages with the same URL can have different origins, so also check the
  // origin of the main frame, where the script runs.
  web::WebFrame* main_frame = GetMainWebFrame(web_state);
  if (!main_frame ||
      !main_frame->GetSecurityOrigin().IsSameOriginWith(origin_)) {
    return false;
  }
  // A pending navigation could commit before the script runs.
  const web::NavigationManager* navigation_manager =
      web_state->GetNavigationManager();
  return navigation_manager && !navigation_manager->GetPendingItem();
}
