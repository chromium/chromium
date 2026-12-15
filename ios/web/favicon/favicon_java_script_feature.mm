// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/favicon/favicon_java_script_feature.h"

#import <vector>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/values.h"
#import "ios/web/favicon/favicon_util.h"
#import "ios/web/public/js_messaging/java_script_feature_util.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/web_state/web_state_impl.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {
const char kScriptName[] = "favicon";
const char kEventListenersScriptName[] = "favicon_event_listeners";
const char kFaviconScriptHandlerName[] = "FaviconUrlsHandler";
}  // namespace

namespace web {

BASE_FEATURE(kValidateFaviconScriptMessageOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);

FaviconJavaScriptFeature::FaviconJavaScriptFeature()
    : JavaScriptFeature(
          ContentWorld::kIsolatedWorld,
          {FeatureScript::CreateWithFilename(
               kScriptName,
               FeatureScript::InjectionTime::kDocumentEnd,
               FeatureScript::TargetFrames::kMainFrame,
               FeatureScript::ReinjectionBehavior::kInjectOncePerWindow),
           FeatureScript::CreateWithFilename(
               kEventListenersScriptName,
               FeatureScript::InjectionTime::kDocumentEnd,
               FeatureScript::TargetFrames::kMainFrame,
               FeatureScript::ReinjectionBehavior::
                   kReinjectOnDocumentRecreation)}) {}

FaviconJavaScriptFeature::~FaviconJavaScriptFeature() {}

std::optional<std::string>
FaviconJavaScriptFeature::GetScriptMessageHandlerName() const {
  return kFaviconScriptHandlerName;
}

void FaviconJavaScriptFeature::ScriptMessageReceived(
    web::WebState* web_state,
    const web::ScriptMessage& message) {
  if (!message.legacy_body() || !message.legacy_body()->is_list()) {
    return;
  }

  GURL page_url;
  if (base::FeatureList::IsEnabled(kValidateFaviconScriptMessageOrigin)) {
    if (!message.is_main_frame()) {
      return;
    }

    // Discard messages whose sender origin does not match the currently
    // committed document (e.g., stale messages from an outgoing document
    // delivered after a cross-origin navigation commits).
    // TODO(crbug.com/594648630): Bind favicon updates to WebFrame / document
    // identity instead of relying on WebState::GetLastCommittedURL().
    const GURL committed_url = web_state->GetLastCommittedURL();
    if (!message.security_origin().IsSameOriginWith(committed_url)) {
      return;
    }
    page_url = committed_url;
  } else {
    DCHECK(message.is_main_frame());
    const std::optional<GURL> request_url = message.request_url();
    if (!request_url.has_value()) {
      return;
    }
    page_url = *request_url;
  }

  const std::vector<FaviconURL> urls =
      ExtractFaviconURL(message.legacy_body()->GetList(), page_url);
  if (!urls.empty()) {
    WebStateImpl::FromWebState(web_state)->OnFaviconUrlUpdated(urls);
  }
}

}  // namespace web
