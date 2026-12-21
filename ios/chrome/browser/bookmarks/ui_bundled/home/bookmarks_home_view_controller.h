// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_BOOKMARKS_UI_BUNDLED_HOME_BOOKMARKS_HOME_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_BOOKMARKS_UI_BUNDLED_HOME_BOOKMARKS_HOME_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#include <set>
#include <vector>

#import "ios/chrome/browser/keyboard/ui_bundled/key_command_actions.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller.h"

@protocol BookmarkMutator;
@class BookmarksHomeViewController;
class Browser;
class GURL;
@protocol SceneCommands;
@protocol SnackbarCommands;

namespace bookmarks {
class BookmarkNode;
}  // namespace bookmarks

@protocol BookmarksHomeViewControllerDelegate
// The view controller wants to be dismissed. If `urls` is not empty, then
// the user has selected to navigate to those URLs in the current tab mode.
- (void)bookmarkHomeViewControllerWantsDismissal:
            (BookmarksHomeViewController*)controller
                                navigationToUrls:(const std::vector<GURL>&)urls;

// The view controller wants to be dismissed. If `urls` is not empty, then
// the user has selected to navigate to those URLs with specified tab mode.
- (void)bookmarkHomeViewControllerWantsDismissal:
            (BookmarksHomeViewController*)controller
                                navigationToUrls:(const std::vector<GURL>&)urls
                                     inIncognito:(BOOL)inIncognito
                                          newTab:(BOOL)newTab;

// The view controller wants to show the 'Set a Reminder' UI for `node`.
- (void)bookmarkHomeViewController:(BookmarksHomeViewController*)controller
    wantsToShowSetTabReminderUIForNode:(const bookmarks::BookmarkNode*)node;

@end

// Class to navigate the bookmark hierarchy.
@interface BookmarksHomeViewController
    : LegacyChromeTableViewController <KeyCommandActions>

// Delegate for presenters. Note that this delegate is currently being set only
// in case of handset, and not tablet. In the future it will be used by both
// cases.
@property(nonatomic, weak) id<BookmarksHomeViewControllerDelegate> homeDelegate;

// Mutator for pasteboard copy actions.
@property(nonatomic, weak) id<BookmarkMutator> mutator;

// Handler for Scene Commands.
@property(nonatomic, weak) id<SceneCommands> sceneHandler;

// Handler for Snackbar Commands.
@property(nonatomic, weak) id<SnackbarCommands> snackbarCommandsHandler;

// The bookmark folder currently being displayed.
// Nil if the view controller is being dismissed.
@property(nonatomic, assign) const bookmarks::BookmarkNode* displayedFolderNode;

// Initializers.
- (instancetype)initWithBrowser:(Browser*)browser NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithStyle:(UITableViewStyle)tableViewStyle NS_UNAVAILABLE;

// Called before the instance is deallocated.
- (void)shutdown;

// Setter to set _externalBookmark value.
- (void)setExternalBookmark:(const bookmarks::BookmarkNode*)node;

// Returns an array of BookmarksHomeViewControllers, one per BookmarkNode in the
// path from this view controller's node to the latest cached node (as
// determined by BookmarkPathCache).  Includes `self` as the first element of
// the returned array.  Sets the cached scroll position for the last element of
// the returned array, if appropriate.
- (NSArray<BookmarksHomeViewController*>*)cachedViewControllerStack;

// Whether the browser can be dismissed.
- (BOOL)canDismiss;

// Called when the user is swiping down the view, and
// `BookmarksHomeViewController` is on the top of the navigation view.
- (void)willDismissBySwipeDown;

// Called when the view will be dismissed.
- (void)willDismiss;

@end

#endif  // IOS_CHROME_BROWSER_BOOKMARKS_UI_BUNDLED_HOME_BOOKMARKS_HOME_VIEW_CONTROLLER_H_
