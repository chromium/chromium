// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_APP_PROFILE_DEFERRED_FIRST_RUN_PROFILE_AGENT_H_
#define IOS_CHROME_APP_PROFILE_DEFERRED_FIRST_RUN_PROFILE_AGENT_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/app/profile/observing_profile_agent.h"

// A `ProfileStateAgent` that removes the deferred First Run screens that are no
// longer eligible, then registers the `DeferredFirstRun` promo with the
// `PromosManager` if any remain, or deregisters it and removes itself.
@interface DeferredFirstRunProfileAgent : ObservingProfileAgent

@end

#endif  // IOS_CHROME_APP_PROFILE_DEFERRED_FIRST_RUN_PROFILE_AGENT_H_
