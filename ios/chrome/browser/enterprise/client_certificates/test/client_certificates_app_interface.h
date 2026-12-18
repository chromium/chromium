// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_TEST_CLIENT_CERTIFICATES_APP_INTERFACE_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_TEST_CLIENT_CERTIFICATES_APP_INTERFACE_H_

#import <Foundation/Foundation.h>

// App interface for client certificate EarlGrey tests.
@interface ClientCertificatesAppInterface : NSObject

// Returns the enterprise profile ID for the current original profile, or nil if
// unavailable.
+ (NSString*)profileID;

// Returns the Subject Common Name of the currently provisioned profile client
// certificate when the provisioning policy is enabled, provisioning is idle,
// and a certificate is cached; otherwise returns nil.
+ (NSString*)profileCertificateSubjectCommonName;

@end

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_TEST_CLIENT_CERTIFICATES_APP_INTERFACE_H_
