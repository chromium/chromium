// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_frames_tree_java_script_feature.h"

#import <optional>
#import <string>

#import "base/functional/bind.h"
#import "base/strings/sys_string_conversions.h"
#import "base/unguessable_token.h"
#import "ios/web/js_messaging/web_frames_manager_impl.h"
#import "ios/web/js_messaging/web_frames_manager_tree_details.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/web_state/web_state_impl.h"

namespace web {

namespace {

const char kFrameTreeScriptName[] = "frame_tree";
const char kFrameTreeListenersScriptName[] = "frame_tree_listeners";
const char kFrameChildRegistrationHandlerName[] = "FrameChildRegistration";

NSString* GetSecretToken() {
  static NSString* const kSecretToken =
      base::SysUTF8ToNSString(base::UnguessableToken::Create().ToString());
  return kSecretToken;
}

NSDictionary<NSString*, NSString*>* GetScriptReplacements() {
  return @{@"$(SECRET)" : GetSecretToken()};
}

}  // namespace

// static
WebFramesTreeJavaScriptFeature* WebFramesTreeJavaScriptFeature::GetInstance() {
  static base::NoDestructor<WebFramesTreeJavaScriptFeature> instance;
  return instance.get();
}

WebFramesTreeJavaScriptFeature::WebFramesTreeJavaScriptFeature()
    : JavaScriptFeature(
          ContentWorld::kIsolatedWorld,
          {FeatureScript::CreateWithFilename(
               kFrameTreeScriptName,
               FeatureScript::InjectionTime::kDocumentStart,
               FeatureScript::TargetFrames::kAllFrames,
               FeatureScript::ReinjectionBehavior::kInjectOncePerWindow,
               base::BindRepeating(&GetScriptReplacements)),
           FeatureScript::CreateWithFilename(
               kFrameTreeListenersScriptName,
               FeatureScript::InjectionTime::kDocumentStart,
               FeatureScript::TargetFrames::kAllFrames,
               FeatureScript::ReinjectionBehavior::
                   kReinjectOnDocumentRecreation,
               base::BindRepeating(&GetScriptReplacements))}) {}

WebFramesTreeJavaScriptFeature::~WebFramesTreeJavaScriptFeature() = default;

std::optional<std::string>
WebFramesTreeJavaScriptFeature::GetScriptMessageHandlerName() const {
  return kFrameChildRegistrationHandlerName;
}

void WebFramesTreeJavaScriptFeature::ScriptMessageReceived(
    WebState* web_state,
    const ScriptMessage& message) {
  const ScriptMessageDictValue* dict = message.body().GetIfDict();
  if (!dict) {
    return;
  }
  std::optional<std::string> parent_frame_id = dict->FindString("crwFrameId");
  std::optional<std::string> parent_child_token =
      dict->FindString("crwParentChildToken");
  if (!parent_frame_id || !parent_child_token) {
    return;
  }

  WebFramesManagerImpl& web_frames_manager =
      WebStateImpl::FromWebState(web_state)->GetWebFramesManagerImpl(
          GetSupportedContentWorld());
  if (WebFramesManagerTreeDetails* tree_details =
          web_frames_manager.GetFrameTreeDetails()) {
    tree_details->RegisterParentForParentChildToken(*parent_child_token,
                                                    *parent_frame_id);
  }
}

}  // namespace web
