// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/password_tab_helper.h"

#import <optional>
#import <utility>

#import "base/check.h"
#import "base/memory/ptr_util.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/no_destructor.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "components/password_manager/core/browser/password_manager_constants.h"
#import "ios/chrome/browser/passwords/model/password_controller.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

// Returns the parsed Google Password Manager destination URL.
const GURL& ManageMyPasswordsURL() {
  static const base::NoDestructor<GURL> kManageMyPasswordsURL(
      password_manager::kManageMyPasswordsURL);
  return *kManageMyPasswordsURL;
}

// Returns whether `source_frame_origin` matches an allowed Google Password
// Manager origin, consistent with `PasswordManagerNavigationThrottle` on other
// platforms.
bool HasAllowedSourceFrameOrigin(
    const std::optional<url::Origin>& source_frame_origin) {
  static const base::NoDestructor<url::Origin> kReferrerOrigin(
      url::Origin::Create(GURL(password_manager::kReferrerURL)));
  static const base::NoDestructor<url::Origin> kManageMyPasswordsOrigin(
      url::Origin::Create(ManageMyPasswordsURL()));
  return source_frame_origin &&
         (source_frame_origin->IsSameOriginWith(*kReferrerOrigin) ||
          source_frame_origin->IsSameOriginWith(*kManageMyPasswordsOrigin));
}

// Returns whether `request_info` and `web_state` satisfy the preconditions for
// presenting native Password Manager settings in response to a navigation.
bool IsValidPasswordManagerNavigationRequest(
    const web::WebState& web_state,
    const web::WebStatePolicyDecider::RequestInfo& request_info) {
  const web::NavigationManager* navigation_manager =
      web_state.GetNavigationManager();
  if (!web_state.IsVisible() || !navigation_manager ||
      navigation_manager->GetPendingItem()) {
    return false;
  }
  return request_info.target_frame_is_main &&
         !request_info.target_frame_is_cross_origin &&
         !request_info.target_window_is_cross_origin &&
         ui::PageTransitionCoreTypeIs(request_info.transition_type,
                                      ui::PAGE_TRANSITION_LINK) &&
         (request_info.transition_type &
          ui::PAGE_TRANSITION_RENDERER_DISALLOWED_QUALIFIERS_MASK) == 0 &&
         HasAllowedSourceFrameOrigin(request_info.source_frame_origin);
}

}  // namespace

PasswordTabHelper::~PasswordTabHelper() = default;

void PasswordTabHelper::SetDispatcher(CommandDispatcher* dispatcher) {
  controller_.dispatcher = dispatcher;
}

id<FormSuggestionProvider> PasswordTabHelper::GetSuggestionProvider() {
  return controller_.suggestionProvider;
}

SharedPasswordController* PasswordTabHelper::GetSharedPasswordController() {
  return controller_.sharedPasswordController;
}

password_manager::PasswordManager* PasswordTabHelper::GetPasswordManager() {
  return controller_.passwordManager;
}

password_manager::PasswordManagerClient*
PasswordTabHelper::GetPasswordManagerClient() {
  return controller_.passwordManagerClient;
}

id<PasswordGenerationProvider>
PasswordTabHelper::GetPasswordGenerationProvider() {
  return controller_.generationProvider;
}

PasswordTabHelper::PasswordTabHelper(web::WebState* web_state)
    : web::WebStatePolicyDecider(web_state) {
  web_state_observation_.Observe(web_state);
  if (web_state->IsRealized()) {
    WebStateRealized(web_state);
  }
}

void PasswordTabHelper::WebStateRealized(web::WebState* web_state) {
  controller_ = [[PasswordController alloc] initWithWebState:web_state];
}

void PasswordTabHelper::WebStateDestroyed(web::WebState* web_state) {
  web_state_observation_.Reset();
  controller_ = nil;
}

void PasswordTabHelper::ShouldAllowRequest(
    NSURLRequest* request,
    web::WebStatePolicyDecider::RequestInfo request_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  if (net::GURLWithNSURL(request.URL) != ManageMyPasswordsURL() ||
      !IsValidPasswordManagerNavigationRequest(*web_state(), request_info) ||
      !controller_.dispatcher) {
    std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
    return;
  }

  id<SettingsCommands> settings_command_handler =
      HandlerForProtocol(controller_.dispatcher, SettingsCommands);

  [settings_command_handler showSavedPasswordsSettingsFromViewController:nil];
  std::move(callback).Run(web::WebStatePolicyDecider::PolicyDecision::Cancel());
  UMA_HISTOGRAM_ENUMERATION(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kPasswordsGoogleWebsite);
  base::RecordAction(
      base::UserMetricsAction("MobileWebsiteOpenPasswordManager"));
}

void PasswordTabHelper::WebStateDestroyed() {}
