// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_MAGIC_STACK_COORDINATOR_MAGIC_STACK_RANKING_MODEL_H_
#define IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_MAGIC_STACK_COORDINATOR_MAGIC_STACK_RANKING_MODEL_H_

#import <UIKit/UIKit.h>

namespace bookmarks {
class BookmarkModel;
}  // namespace bookmarks

namespace commerce {
class ShoppingService;
}  // namespace commerce

namespace segmentation_platform {
class SegmentationPlatformService;
}  // namespace segmentation_platform

class AppStoreBundleService;
class AuthenticationService;

enum class ContentSuggestionsModuleType;
class GeminiService;
class LevelUpService;
@protocol HomeStartDataSource;
@protocol LevelUpCommands;
@class MagicStackModule;
@protocol MagicStackRankingModelDelegate;
class PrefService;
class TemplateURLService;
class TipsManagerIOS;
class HomeBackgroundCustomizationService;

// Manages the Magic Stack module ranking fetch and returns the
@interface MagicStackRankingModel : NSObject

// Delegate for this model.
@property(nonatomic, weak) id<MagicStackRankingModelDelegate> delegate;

// Data Source for the Home Start state.
@property(nonatomic, weak) id<HomeStartDataSource> homeStartDataSource;

// Handler for Level Up commands.
@property(nonatomic, weak) id<LevelUpCommands> levelUpHandler;

// Default initializer with the module mediators passed in through
// `moduleMediators`. `geminiService` may be null when Gemini is unavailable.
- (instancetype)
       initWithSegmentationService:
           (segmentation_platform::SegmentationPlatformService*)
               segmentationService
                   shoppingService:(commerce::ShoppingService*)shoppingService
                       authService:(AuthenticationService*)authenticationService
                       prefService:(PrefService*)prefService
                   moduleMediators:(NSArray*)moduleMediators
                       tipsManager:(TipsManagerIOS*)tipsManager
                templateURLService:(TemplateURLService*)templateURLService
             appStoreBundleService:(AppStoreBundleService*)appStoreBundleService
                     bookmarkModel:(bookmarks::BookmarkModel*)bookmarkModel
                    levelUpService:(LevelUpService*)levelUpService
    backgroundCustomizationService:
        (HomeBackgroundCustomizationService*)backgroundCustomizationService
                     geminiService:(GeminiService*)geminiService
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

- (void)disconnect;

// Fetches the latest module ranking.
- (void)fetchLatestMagicStackRanking;

// Logs engagement with a module of `type`.
- (void)logMagicStackEngagementForType:(ContentSuggestionsModuleType)type;

// Returns the index rank of `moduleType` or NSNotFound if not found.
- (NSUInteger)indexForMagicStackModule:(ContentSuggestionsModuleType)moduleType;

@end

#endif  // IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_MAGIC_STACK_COORDINATOR_MAGIC_STACK_RANKING_MODEL_H_
