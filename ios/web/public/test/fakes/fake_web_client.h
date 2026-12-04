// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_TEST_FAKES_FAKE_WEB_CLIENT_H_
#define IOS_WEB_PUBLIC_TEST_FAKES_FAKE_WEB_CLIENT_H_

#import <Foundation/Foundation.h>

#include <optional>
#include <vector>

#import "base/memory/raw_ptr.h"
#import "ios/web/public/web_client.h"
#include "net/ssl/ssl_info.h"
#include "url/gurl.h"

namespace web {

class BrowserState;
class ExtensionController;

// A WebClient used for testing purposes.
class FakeWebClient : public web::WebClient {
 public:
  FakeWebClient();
  ~FakeWebClient() override;

  // WebClient implementation.
  void AddAdditionalSchemes(Schemes* schemes) const override;

  // Returns true for kTestWebUIScheme URL.
  bool IsAppSpecificURL(const GURL& url) const override;

  std::string GetUserAgent(UserAgentType type) const override;

  scoped_refptr<base::RefCountedMemory> GetDataResourceBytes(
      int id) const override;

  std::vector<JavaScriptFeature*> GetJavaScriptFeatures(
      BrowserState* browser_state) const override;

  void PrepareErrorPage(WebState* web_state,
                        const GURL& url,
                        NSError* error,
                        bool is_post,
                        bool is_off_the_record,
                        const std::optional<net::SSLInfo>& info,
                        int64_t navigation_id,
                        base::OnceCallback<void(NSString*)> callback) override;
  UIView* GetWindowedContainer() override;
  bool EnableWebInspector(web::BrowserState* browser_state) const override;
  UserAgentType GetDefaultUserAgent(web::WebState* web_state,
                                    const GURL& url) const override;
  bool IsSmoothScrollingSupported() const override;
  UniversalOptOutState GetUniversalOptOutState(
      BrowserState* browser_state) const override;
  ExtensionController* GetExtensionController(
      BrowserState* browser_state) const override API_AVAILABLE(ios(18.4));
  bool ShouldBlockUniversalLinksForURL(WebState* web_state,
                                       const GURL& url) const override;

  // Changes Java Script Features for testing.
  void SetJavaScriptFeatures(std::vector<JavaScriptFeature*> features);

  void SetDefaultUserAgent(UserAgentType type) { default_user_agent_ = type; }
  void SetUniversalOptOutState(UniversalOptOutState state) {
    universal_opt_out_state_ = state;
  }
  void SetExtensionController(ExtensionController* extension_controller)
      API_AVAILABLE(ios(18.4));
  void SetBlockUniversalLinks(bool block_universal_links) {
    block_universal_links_ = block_universal_links;
  }

 private:
  std::vector<raw_ptr<JavaScriptFeature, DanglingUntriaged>>
      java_script_features_;
  UserAgentType default_user_agent_ = UserAgentType::MOBILE;
  UniversalOptOutState universal_opt_out_state_ =
      UniversalOptOutState::kNotEligible;
  API_AVAILABLE(ios(18.4))
  raw_ptr<ExtensionController> extension_controller_ = nullptr;
  bool block_universal_links_ = false;
};

}  // namespace web

#endif  // IOS_WEB_PUBLIC_TEST_FAKES_FAKE_WEB_CLIENT_H_
