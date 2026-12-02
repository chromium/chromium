// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_ENTRA_H_
#define CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_ENTRA_H_

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_auth_controller_delegate.h"

// `SSOServiceAuthControllerDelegate` implementation for Microsoft Entra ID.
@interface SSOServiceEntraAuthControllerDelegate
    : SSOServiceAuthControllerDelegate
@end

#endif  // CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_ENTRA_H_
