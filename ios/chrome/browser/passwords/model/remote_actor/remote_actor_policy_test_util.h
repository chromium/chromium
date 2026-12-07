// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_REMOTE_ACTOR_POLICY_TEST_UTIL_H_
#define IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_REMOTE_ACTOR_POLICY_TEST_UTIL_H_

#include <string_view>

class ProfileIOS;

// Updates the hosted domain on the extended `AccountInfo` for `profile`'s
// signed-in primary account, triggering `OnExtendedAccountInfoUpdated`.
void SetPrimaryAccountHostedDomainForTesting(ProfileIOS* profile,
                                             std::string_view hosted_domain);

#endif  // IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_REMOTE_ACTOR_POLICY_TEST_UTIL_H_
