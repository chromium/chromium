// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_FIRST_RUN_UI_GEMINI_CONSENT_CONFIGURATION_FACTORY_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_FIRST_RUN_UI_GEMINI_CONSENT_CONFIGURATION_FACTORY_H_

#import <Foundation/Foundation.h>

@class GeminiConsentConfiguration;

// Factory for building `GeminiConsentConfiguration` instances for each Gemini
// first-run experience.
@interface GeminiConsentConfigurationFactory : NSObject

// Builds the configuration for the standard new-user first-run consent.
// - `isManaged`: Whether the primary account is managed. Uses enterprise data
//   governance copy and takes precedence over `useStrict` for the row layout.
// - `useStrict`: Whether strict legal consent copy and layout are enforced.
// - `country`: ISO 3166-1 alpha-2 country code (matched case-insensitively,
//   e.g. `@"us"`, `@"kr"`). May be `nil` or empty, in which case the default
//   footnote without country-specific text is used.
+ (GeminiConsentConfiguration*)newUserConfigurationForManaged:(BOOL)isManaged
                                                       strict:(BOOL)useStrict
                                                      country:
                                                          (NSString*)country;

// Builds the configuration for the Gemini Live first-run consent.
+ (GeminiConsentConfiguration*)liveConfigurationForManaged:(BOOL)isManaged;

// Builds the configuration for the Gemini Actor (Chrome auto browse) first-run
// consent.
+ (GeminiConsentConfiguration*)actorConfiguration;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_FIRST_RUN_UI_GEMINI_CONSENT_CONFIGURATION_FACTORY_H_
