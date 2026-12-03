// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_SAFE_BROWSING_APP_INTERFACE_H_
#define IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_SAFE_BROWSING_APP_INTERFACE_H_

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

// App interface for Safe Browsing tests.
@interface SafeBrowsingAppInterface : NSObject

// Sets a mock scorer in ClientSideDetectionService for the original profile.
+ (void)setMockScorer;

// Returns YES if the scorer is set in ClientSideDetectionService for the
// original profile.
+ (BOOL)isScorerSet;

// Clears the scorer in ClientSideDetectionService for the original profile.
+ (void)clearScorer;

// Returns YES if ClientSideDetectionFeatureCache has a cached verdict for
// the given `url`.
+ (BOOL)hasCachedVerdictForURL:(NSString*)url;

// Caches an artificial real-time URL verdict for `url`. `forceRequest` sets the
// `ClientSideDetectionType` to `FORCE_REQUEST`, and `intelligentScan` enables
// intelligent scan in `LlamaForcedTriggerInfo`.
+ (void)cacheRealTimeVerdictForURL:(NSString*)url
                      forceRequest:(BOOL)forceRequest
                   intelligentScan:(BOOL)intelligentScan;

// Caches an artificial real-time suspicious site (`WARN` /
// `SOCIAL_ENGINEERING`) verdict for `url`.
+ (void)cacheSuspiciousSiteVerdictForURL:(NSString*)url;

// Caches a PhishGuard `PHISHING` verdict for `NON_GAIA_ENTERPRISE` password
// reuse on `URL`.
+ (void)cacheEnterprisePhishGuardVerdictForURL:(NSString*)URL;

// Triggers the completion of visual classification for `url` with `scores`.
+ (void)triggerClassificationDoneWithURL:(NSString*)url
                            visualScores:(NSArray<NSNumber*>*)scores;

// Returns the cached real-time URL `ClientSideDetectionType` for the given
// `url`.
+ (NSInteger)cachedRealTimeURLClientSideDetectionTypeForURL:(NSString*)url;

// Sets whether the local resource / localhost pre-classification check should
// be bypassed (`bypass`) for testing.
+ (void)setBypassLocalResourceCheckForTesting:(BOOL)bypass;

// Sets up a mock phishing report server that records whether the outgoing
// ClientPhishingRequest contains intelligent scan info, and responds with a
// non-phishy ClientPhishingResponse carrying an intelligent scan verdict of
// SCAM_EXPERIMENT_VERDICT_1.
+ (void)setUpMockScamVerdictPhishingReportServer;

// Returns whether the last sent ClientPhishingRequest had intelligent scan
// info.
+ (BOOL)lastSentPhishingRequestHasIntelligentScanInfo;

// Pauses asynchronous Safe Browsing query completion for the current `WebState`
// for testing. Returns NO if there is no current `WebState` or it has no
// `SafeBrowsingQueryManager`, in which case nothing is paused.
+ (BOOL)pauseAsyncQueriesForTesting;

// Resumes asynchronous Safe Browsing query completion for the `WebState` paused
// by `pauseAsyncQueriesForTesting` and runs buffered query completions for
// testing.
+ (void)resumeAsyncQueriesForTesting;

// Enables Google Chrome branding in the app process for testing so that
// hash-prefix real-time lookups are eligible on non-branded builds.
+ (void)setUpGoogleChromeBrandingForTesting;

// Resets the Google Chrome branding override for testing.
+ (void)tearDownGoogleChromeBrandingForTesting;

@end

NS_ASSUME_NONNULL_END

#endif  // IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_SAFE_BROWSING_APP_INTERFACE_H_
