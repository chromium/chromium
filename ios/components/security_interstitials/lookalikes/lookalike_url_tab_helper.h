// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_COMPONENTS_SECURITY_INTERSTITIALS_LOOKALIKES_LOOKALIKE_URL_TAB_HELPER_H_
#define IOS_COMPONENTS_SECURITY_INTERSTITIALS_LOOKALIKES_LOOKALIKE_URL_TAB_HELPER_H_

#import "base/memory/raw_ptr.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/web_state_user_data.h"

class PrefService;

class LookalikeUrlTabHelper
    : public web::WebStatePolicyDecider,
      public web::WebStateUserData<LookalikeUrlTabHelper> {
 public:
  ~LookalikeUrlTabHelper() override;

  LookalikeUrlTabHelper(const LookalikeUrlTabHelper&) = delete;
  LookalikeUrlTabHelper& operator=(const LookalikeUrlTabHelper&) = delete;

 private:
  // `web_state` must be non-null and is observed via `WebStatePolicyDecider`.
  // `pref_service` may be null (e.g. ChromeWebView), in which case the
  // `LookalikeWarningAllowlistDomains` policy is not consulted. If non-null,
  // `pref_service` is stored as a non-owning pointer and must outlive this
  // tab helper.
  LookalikeUrlTabHelper(web::WebState* web_state,
                        const PrefService* pref_service);
  friend class web::WebStateUserData<LookalikeUrlTabHelper>;

  // web::WebStatePolicyDecider implementation
  void ShouldAllowResponse(
      NSURLResponse* response,
      web::WebStatePolicyDecider::ResponseInfo response_info,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback) override;

  raw_ptr<const PrefService> pref_service_;
};

#endif  // IOS_COMPONENTS_SECURITY_INTERSTITIALS_LOOKALIKES_LOOKALIKE_URL_TAB_HELPER_H_
