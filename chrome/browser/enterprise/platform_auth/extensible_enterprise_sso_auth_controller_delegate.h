// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_AUTH_CONTROLLER_DELEGATE_H_
#define CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_AUTH_CONTROLLER_DELEGATE_H_

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_provider_mac.h"
#include "net/http/http_request_headers.h"

// Base class that provides a presentation context to the platform and acts as
// the delegate for `ASAuthorizationController`. Subclasses implement the
// IdP-specific request and response formats.
@interface SSOServiceAuthControllerDelegate
    : NSObject <ASAuthorizationControllerDelegate,
                ASAuthorizationControllerPresentationContextProviding>

@property(nonatomic, readonly)
    ASAuthorizationSingleSignOnProvider* authProvider;

// `auth_provider` must be non-null and is retained by the delegate. Does not
// check whether the provider can perform the authorization: that check can
// block, so callers do it before creating the delegate.
- (instancetype)initWithAuthorizationSingleSignOnProvider:
    (ASAuthorizationSingleSignOnProvider*)auth_provider
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

- (void)performRequest;

- (ASAuthorizationController*)createAuthorizationControllerWithRequest:
    (ASAuthorizationSingleSignOnRequest*)request;

// Starts an SSO authorization request using `authProvider` and invokes
// `callback` with the `DelegateResult` once the OS completes or fails the
// request.
- (void)getAuthHeadersWithCallback:
    (base::OnceCallback<
        void(std::unique_ptr<enterprise_auth::ExtensibleEnterpriseSSOProvider::
                                 DelegateResult>)>)callback;

// Subclasses must override the methods below to provide IdP-specific behavior.
- (std::string)identityProviderName;

- (ASAuthorizationSingleSignOnRequest*)createRequest;

// Extracts the authentication headers from `response`. Returns `std::nullopt`
// when the response indicates a failed SSO attempt, or the headers to attach
// (which may be empty) on success. `response` can be nil.
- (std::optional<net::HttpRequestHeaders>)getHeadersFromHttpResponse:
    (NSHTTPURLResponse*)response;

@end

#endif  // CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_AUTH_CONTROLLER_DELEGATE_H_
