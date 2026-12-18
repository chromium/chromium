// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_MENU_UI_BUNDLED_BROWSER_ACTION_FACTORY_H_
#define IOS_CHROME_BROWSER_MENU_UI_BUNDLED_BROWSER_ACTION_FACTORY_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/menu/public/menu_action_type.h"
#import "ios/chrome/browser/menu/ui_bundled/action_factory.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"

class Browser;
@class CrURL;
class GURL;

namespace web {
class WebState;
struct ContextMenuParams;
}

// Factory providing methods to create UIActions that depends on the provided
// browser with consistent titles, images and metrics structure. When using any
// action from this class, an histogram will be recorded on
// Mobile.ContextMenu.<Scenario>.Action.
@interface BrowserActionFactory : ActionFactory

// Initializes a factory instance for `browser` to create action instances for
// `scenario`, which is used to choose the histogram in which to record the
// actions. `browser` must be non-null and remain alive while action-creation
// methods are invoked on this factory.
- (instancetype)initWithBrowser:(Browser*)browser
                       scenario:(MenuScenarioHistogram)scenario;

// Creates a UIAction instance configured to copy `URL` using `browser`'s
// profile (applying off-the-record restrictions when applicable). Executing the
// returned action does nothing when `URL` is `nil` or invalid, or after
// `browser` has been destroyed.
- (UIAction*)actionToCopyURL:(CrURL*)URL;

// Creates a UIAction instance configured for opening the `URL` in a new tab and
// which will invoke the given `completion` block after execution.
- (UIAction*)actionToOpenInNewTabWithURL:(const GURL&)URL
                              completion:(ProceduralBlock)completion;

// Creates a UIAction instance configured for opening the `URL` in a new
// incognito tab and which will invoke the given `completion` block after
// execution.
- (UIAction*)actionToOpenInNewIncognitoTabWithURL:(const GURL&)URL
                                       completion:(ProceduralBlock)completion;

// Creates a UIAction instance whose title and icon are configured for opening a
// URL in a new incognito tab. When triggered, the action will invoke the
// `block` which needs to open a URL in a new incognito tab.
- (UIAction*)actionToOpenInNewIncognitoTabWithBlock:(ProceduralBlock)block;

// Creates a UIAction instance configured for opening the `URL` in a new window
// from `activityOrigin`.
- (UIAction*)actionToOpenInNewWindowWithURL:(const GURL&)URL
                             activityOrigin:
                                 (WindowActivityOrigin)activityOrigin;

// Creates a UIAction instance configured for opening the `URL` in a new window
// from `activityOrigin` and invokes `completion` after execution.
- (UIAction*)actionToOpenInNewWindowWithURL:(const GURL&)URL
                             activityOrigin:(WindowActivityOrigin)activityOrigin
                                 completion:(ProceduralBlock)completion;

// Creates a UIAction instance configured for opening a new window using
// `activity` and invokes `completion` after execution.
- (UIAction*)actionToOpenInNewWindowWithActivity:(NSUserActivity*)activity
                                      completion:(ProceduralBlock)completion;

// Creates a UIAction instance for opening an image `URL` in current tab and
// invoke the given `completion` block after execution.
- (UIAction*)actionOpenImageWithURL:(const GURL&)URL
                         completion:(ProceduralBlock)completion;

// Creates a UIAction instance for opening an image `params` in a new tab and
// invoke the given `completion` block after execution.
- (UIAction*)actionOpenImageInNewTabWithUrlLoadParams:(UrlLoadParams)params
                                           completion:
                                               (ProceduralBlock)completion;

// Creates a UIAction instance for searching with Lens.
- (UIAction*)actionToSearchWithLensWithEntryPoint:(LensEntrypoint)entryPoint;

// Creates a UIAction instance for saving an image to Photos. `block` will be
// executed if the action is triggered to perform any additional action before
// the Save to Photos UI is started.
- (UIAction*)actionToSaveToPhotosWithImageURL:(const GURL&)url
                                     referrer:(const web::Referrer&)referrer
                                     webState:(web::WebState*)webState
                                       params:
                                           (const web::ContextMenuParams&)params
                                        block:(ProceduralBlock)block;

// Creates a UIAction instance whose title and icon are configured for opening a
// new tab. When triggered, the action will invoke the `block` which needs to
// open a new tab.
- (UIAction*)actionToOpenNewTabWithBlock:(ProceduralBlock)block;

// Creates a UIAction instance whose title and icon are configured for opening a
// new incognito tab. When triggered, the action will invoke the `block` which
// needs to open a new incognito tab.
- (UIAction*)actionToOpenNewIncognitoTabWithBlock:(ProceduralBlock)block;

// Creates a UIAction instance for opening a new tab.
- (UIAction*)actionToOpenNewTab;

// Creates a UIAction instance for opening a new incognito tab.
- (UIAction*)actionToOpenNewIncognitoTab;

// Creates a UIAction instance for closing the current tab.
- (UIAction*)actionToCloseCurrentTab;

// Creates a UIAction instance for showing the QR Scanner.
- (UIAction*)actionToShowQRScanner;

// Creates a UIAction instance for starting a voice search.
- (UIAction*)actionToStartVoiceSearch;

// Creates a UIAction instance for opening a new search.
- (UIAction*)actionToStartNewSearch;

// Creates a UIAction instance for opening a new incognito search.
- (UIAction*)actionToStartNewIncognitoSearch;

// Creates a UIAction instance for searching with Lens the image in the
// pasteboard.
- (UIAction*)actionToLensCopiedImage;

// Creates a UIAction instance for searching for the image in the pasteboard.
- (UIAction*)actionToSearchCopiedImage;

// Creates a UIAction instance for searching for the URL in the pasteboard.
- (UIAction*)actionToSearchCopiedURL;

// Creates a UIAction instance for searching for the text in the pasteboard.
- (UIAction*)actionToSearchCopiedText;

// Creates a UIAction instance for opening the AI debug menu.
- (UIAction*)actionToOpenAIMenu;

@end

#endif  // IOS_CHROME_BROWSER_MENU_UI_BUNDLED_BROWSER_ACTION_FACTORY_H_
