// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_COORDINATOR_TAB_GROUP_INDICATOR_MEDIATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_COORDINATOR_TAB_GROUP_INDICATOR_MEDIATOR_H_

#import <UIKit/UIKit.h>

#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_mutator.h"

namespace collaboration {
class CollaborationService;
}  // namespace collaboration

namespace data_sharing {
class DataSharingService;
}  // namespace data_sharing

namespace feature_engagement {
class Tracker;
}  // namespace feature_engagement

namespace tab_groups {
class TabGroupSyncService;
}  // namespace tab_groups

class FullscreenBrowserAgent;
@protocol SceneCommands;
class ShareKitService;
class TabGroup;
@protocol TabGroupIndicatorConsumer;
@protocol TabGroupIndicatorMediatorDelegate;
class UrlLoadingBrowserAgent;
class WebStateList;

// Mediator used to propagate tab group updates to the TabGroupIndicatorView.
@interface TabGroupIndicatorMediator
    : NSObject <SceneStateObserver, TabGroupIndicatorMutator>

// Delegate for actions happening in the mediator.
@property(nonatomic, weak) id<TabGroupIndicatorMediatorDelegate> delegate;

// The view controller on which to present the share view.
@property(nonatomic, strong) UIViewController* baseViewController;

// Scene commands handler.
@property(nonatomic, weak) id<SceneCommands> sceneHandler;

// Creates an instance of the mediator.
- (instancetype)
    initWithTabGroupSyncService:
        (tab_groups::TabGroupSyncService*)tabGroupSyncService
                shareKitService:(ShareKitService*)shareKitService
           collaborationService:
               (collaboration::CollaborationService*)collaborationService
             dataSharingService:
                 (data_sharing::DataSharingService*)dataSharingService
         fullscreenBrowserAgent:(FullscreenBrowserAgent*)fullscreenBrowserAgent
                       consumer:(id<TabGroupIndicatorConsumer>)consumer
                   webStateList:(WebStateList*)webStateList
                      URLLoader:(UrlLoadingBrowserAgent*)URLLoader
                 featureTracker:(feature_engagement::Tracker*)tracker
                      incognito:(BOOL)incognito;

- (instancetype)init NS_UNAVAILABLE;

// Disconnects the mediator.
- (void)disconnect;

// Returns the active tab group if its identifier matches `groupID`, or
// `nullptr` otherwise.
- (const TabGroup*)activeTabGroupWithID:(tab_groups::TabGroupId)groupID;

// Ungroups `tabGroup` if it is still the active non-shared group.
- (void)ungroupTabGroup:(const TabGroup*)tabGroup;

// Deletes `tabGroup` if it is still the active non-shared group.
- (void)deleteTabGroup:(const TabGroup*)tabGroup;

// Returns YES if `tabGroup` is still the active shared group.
- (BOOL)isActiveSharedTabGroup:(const TabGroup*)tabGroup;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_COORDINATOR_TAB_GROUP_INDICATOR_MEDIATOR_H_
