// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_auth_controller_delegate.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/notreached.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_provider_mac.h"
#include "chrome/browser/platform_util.h"
#include "components/policy/core/common/policy_logger.h"
#include "net/http/http_request_headers.h"

@implementation SSOServiceAuthControllerDelegate {
  base::OnceCallback<void(
      std::unique_ptr<
          enterprise_auth::ExtensibleEnterpriseSSOProvider::DelegateResult>)>
      _callback;
  ASAuthorizationSingleSignOnProvider* _authProvider;
  ASAuthorizationController* _controller;
}

@synthesize authProvider = _authProvider;

- (instancetype)initWithAuthorizationSingleSignOnProvider:
    (ASAuthorizationSingleSignOnProvider*)auth_provider {
  CHECK(auth_provider);
  if ((self = [super init])) {
    _authProvider = auth_provider;
  }
  return self;
}

- (void)performRequest {
  ASAuthorizationSingleSignOnRequest* request = [self createRequest];
  _controller = [self createAuthorizationControllerWithRequest:request];
  [_controller performRequests];
}

- (ASAuthorizationController*)createAuthorizationControllerWithRequest:
    (ASAuthorizationSingleSignOnRequest*)request {
  ASAuthorizationController* controller = [[ASAuthorizationController alloc]
      initWithAuthorizationRequests:@[ request ]];
  controller.delegate = self;
  controller.presentationContextProvider = self;
  return controller;
}

- (void)getAuthHeadersWithCallback:
    (base::OnceCallback<
        void(std::unique_ptr<enterprise_auth::ExtensibleEnterpriseSSOProvider::
                                 DelegateResult>)>)callback {
  _callback = std::move(callback);
  [self performRequest];
}

- (std::string)identityProviderName {
  NOTREACHED();
}

- (ASAuthorizationSingleSignOnRequest*)createRequest {
  NOTREACHED();
}

- (std::optional<net::HttpRequestHeaders>)getHeadersFromHttpResponse:
    (NSHTTPURLResponse*)response {
  NOTREACHED();
}

#pragma mark - ASAuthorizationControllerDelegate

// Called when the authentication was successful and creates
// `HttpRequestHeaders` from `authorization`.
- (void)authorizationController:(ASAuthorizationController*)controller
    didCompleteWithAuthorization:(ASAuthorization*)authorization {
  VLOG_POLICY(2, EXTENSIBLE_SSO)
      << "[ExtensibleEnterpriseSSO] Fetching headers completed.";
  ASAuthorizationSingleSignOnCredential* credential = authorization.credential;
  NSHTTPURLResponse* response = credential.authenticatedResponse;
  std::optional<net::HttpRequestHeaders> headers =
      [self getHeadersFromHttpResponse:response];
  auto result = std::make_unique<
      enterprise_auth::ExtensibleEnterpriseSSOProvider::DelegateResult>(
      /*name=*/[self identityProviderName],
      /*success=*/headers.has_value(),
      /*headers=*/std::move(headers).value_or(net::HttpRequestHeaders()));
  std::move(_callback).Run(std::move(result));
}

// Called when the authentication failed and creates empty `HttpRequestHeaders`.
- (void)authorizationController:(ASAuthorizationController*)controller
           didCompleteWithError:(NSError*)error {
  LOG_POLICY(WARNING, EXTENSIBLE_SSO)
      << "[ExtensibleEnterpriseSSO] " << [self identityProviderName]
      << " SSO failed with an OS error: "
      << base::SysNSStringToUTF8(error.domain) << " (" << error.code
      << "): " << base::SysNSStringToUTF8(error.localizedDescription);
  auto result = std::make_unique<
      enterprise_auth::ExtensibleEnterpriseSSOProvider::DelegateResult>(
      /*name=*/[self identityProviderName],
      /*success=*/false);
  std::move(_callback).Run(std::move(result));
}

#pragma mark - ASAuthorizationControllerPresentationContextProviding

- (ASPresentationAnchor)presentationAnchorForAuthorizationController:
    (ASAuthorizationController*)controller {
  // TODO(https://crbug.com/340868357): Pick the window where the url is being
  // used.
  return platform_util::GetActiveWindow().GetNativeNSWindow();
}

@end
