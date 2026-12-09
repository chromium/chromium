// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/supervised_user/model/supervised_user_interstitial_java_script_feature.h"

#import <optional>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "components/security_interstitials/core/controller_client.h"
#import "components/supervised_user/core/browser/supervised_user_interstitial.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/components/security_interstitials/ios_security_interstitial_page.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/navigation/navigation_util.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {
// The name of the message handler for messages from the error page. Must be
// kept in sync with components/neterror/resources/error_page_controller_ios.js.
const char kWebUIMessageHandlerName[] = "SupervisedUserInterstitialMessage";

std::optional<security_interstitials::SecurityInterstitialCommand>
GetEnumCommand(const std::string& command) {
  if (command == "requestUrlAccessLocal") {
    return security_interstitials::SecurityInterstitialCommand::CMD_PROCEED;
  } else if (command == "requestUrlAccessRemote") {
    return security_interstitials::SecurityInterstitialCommand::
        CMD_REQUEST_SITE_ACCESS_PERMISSION;
  } else if (command == "back") {
    return security_interstitials::SecurityInterstitialCommand::
        CMD_DONT_PROCEED;
  }
  return std::nullopt;
}

}  // namespace

// static
SupervisedUserInterstitialJavaScriptFeature*
SupervisedUserInterstitialJavaScriptFeature::GetInstance() {
  static base::NoDestructor<SupervisedUserInterstitialJavaScriptFeature>
      instance;
  return instance.get();
}

SupervisedUserInterstitialJavaScriptFeature::
    SupervisedUserInterstitialJavaScriptFeature()
    : JavaScriptFeature(web::ContentWorld::kPageContentWorld, {}) {}

SupervisedUserInterstitialJavaScriptFeature::
    ~SupervisedUserInterstitialJavaScriptFeature() = default;

std::optional<std::string>
SupervisedUserInterstitialJavaScriptFeature::GetScriptMessageHandlerName()
    const {
  return kWebUIMessageHandlerName;
}

void SupervisedUserInterstitialJavaScriptFeature::ScriptMessageReceived(
    web::WebState* web_state,
    const web::ScriptMessage& script_message) {
  // Interstitial messages are only sent from the main frame.
  if (!script_message.is_main_frame()) {
    return;
  }

  // Interstitials are committed at `ios/web`'s local error page URL; ignore
  // messages from web origins or arbitrary `file://` URLs.
  // Avoid gating on `is_user_interacting()`, which only tracks touch input and
  // is false for assistive technologies and external keyboards.
  const std::optional<GURL> request_url = script_message.request_url();
  if (!request_url || !web::IsErrorPageFileURL(*request_url)) {
    return;
  }

  // Ensure the committed security origin matches the error page URL.
  if (!script_message.security_origin().IsSameOriginWith(
          url::Origin::Create(*request_url))) {
    return;
  }

  const web::ScriptMessageValue& body = script_message.body();
  if (body.type() != base::Value::Type::DICT) {
    return;
  }

  const web::ScriptMessageDictValue& dict = body.GetDict();
  // Expected valid message body struct is:
  // `{"command": "requestUrlAccessRemote"}`, `{"command": "back"}`, or
  // `{"command": "requestUrlAccessLocal"}`
  std::optional<std::string> command = dict.FindString("command");
  if (!command) {
    return;
  }

  auto command_enum = GetEnumCommand(*command);
  if (!command_enum.has_value()) {
    return;
  }

  security_interstitials::IOSBlockingPageTabHelper* blocking_tab_helper =
      security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state);
  if (!blocking_tab_helper) {
    return;
  }

  // These commands are only handled by the supervised user interstitial, so
  // ignore them when a blocking page of another type is displayed.
  security_interstitials::IOSSecurityInterstitialPage* blocking_page =
      blocking_tab_helper->GetCurrentBlockingPage();
  if (!blocking_page ||
      blocking_page->GetInterstitialType() != kSupervisedUserInterstitialType) {
    return;
  }

  blocking_tab_helper->OnBlockingPageCommandReceived(command_enum.value());
}
