// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"

#import <AppKit/AppKit.h>
#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>

#import "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/browser_process.h"
#import "chrome/browser/chrome_browser_application_mac.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/waap/window_creation.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/common/url_constants.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"

namespace {

// Recursively resolves an AppleScript something until either it is found to be
// a ProfileAppleScript or not.
ProfileAppleScript* ResolveProfileAppleScript(id obj) {
  if (!obj) {
    return nil;
  }

  if (ProfileAppleScript* profile =
          base::apple::ObjCCast<ProfileAppleScript>(obj)) {
    return profile;
  }

  if (NSScriptObjectSpecifier* specifier =
          base::apple::ObjCCast<NSScriptObjectSpecifier>(obj)) {
    return ResolveProfileAppleScript(specifier.objectsByEvaluatingSpecifier);
  }

  if (NSAppleEventDescriptor* descriptor =
          base::apple::ObjCCast<NSAppleEventDescriptor>(obj);
      descriptor.descriptorType == typeObjectSpecifier) {
    return ResolveProfileAppleScript(
        [NSScriptObjectSpecifier objectSpecifierWithDescriptor:descriptor]);
  }

  return nil;
}

// Given a ProfileAppleScript, returns the loaded Profile* which it refers to.
// If the profile is not loaded into memory, or if there is an error, returns
// null.
Profile* GetLoadedProfileForProfileAppleScript(ProfileAppleScript* profile) {
  if (!g_browser_process || !g_browser_process->profile_manager()) {
    return nullptr;
  }
  return g_browser_process->profile_manager()->GetProfileByPath(
      profile.profilePath);
}

// Given an NSScriptCommand, returns any ProfileAppleScript it refers to. If the
// script command does not refer to a profile, returns nil.
//
// Why is this function needed? While the standard AppleScript machinery will do
// the job of creating a browser window and then "inserting" it into its owning
// profile, it doesn't understand that the profile is needed to correctly create
// the window in the first place. That's what this function is for: to do the
// job of looking into the future of which profile this window will end up being
// a part of, and using that profile to create the window.
//
// This is also why this doesn't have to be perfect. This function can return
// nil for both the cases of no specified profile or invalid specified profile,
// because the requirement to know what profile the window will end up being a
// part of only matters if the window is actually created. If the user specifies
// an invalid profile, AppleScript itself will fail to resolve the profile, and
// will error out before getting to browser window creation.
//
// Note that this intentionally does not attempt to handle contradictory
// locations. For example, the command "tell profile p1 to make new window with
// properties { profile: p2 } at end of windows of profile p3" would likely end
// up creating a window with profile p2 (because the properties are checked
// first), but then the AppleScript machinery would probably try to insert it
// relative to the window list of the profile p3. Maybe? Anyone who tries such
// shenanigans deserves whatever mess they create.
ProfileAppleScript* ProfileForCreateCommand(NSScriptCommand* command) {
  // For create commands of the type
  //
  //   make new window with properties { profile: p }
  //
  // the profile is specified using "with properties", which in the .sdef file
  // is given a key of "KeyDictionary". The .sdef specifies that the profile
  // property has the name "profile".

  NSDictionary* key_dictionary = base::apple::ObjCCast<NSDictionary>(
      command.evaluatedArguments[@"KeyDictionary"]);
  ProfileAppleScript* profile =
      base::apple::ObjCCast<ProfileAppleScript>(key_dictionary[@"profile"]);
  if (profile) {
    return profile;
  }

  // For create commands of the type
  //
  //   tell <<profile>> to make new window
  //
  // the profile is specified as the subject. This should be exposed as the
  // -evaluatedReceivers on the NSScriptCommand, but for some reason that's
  // always nil. Therefore, pull it from the source event and resolve it
  // manually.

  // For tests.
  id evaluated_receivers = command.evaluatedReceivers;
  if ((profile = ResolveProfileAppleScript(evaluated_receivers))) {
    return profile;
  }

  if (NSAppleEventDescriptor* subject_desc =
          [command.appleEvent attributeDescriptorForKeyword:keySubjectAttr]) {
    if ((profile = ResolveProfileAppleScript(subject_desc))) {
      return profile;
    }
  }

  // For create commands of the type
  //
  //   make new window at end of windows of <<profile>>
  //   make new window at before window 1 of <<profile>>
  //   make new window at end of <<profile>>
  //
  // the receiver is the app, and the profile is only specified by the location.
  //
  // Do NOT access `location.insertionContainer` here. This function is called
  // from -[ChromeCreateCommand performDefaultImplementation] *before*
  // -[NSCreateCommand performDefaultImplementation] runs, and any evaluation
  // accessor on NSPositionalSpecifier (`insertionContainer`, `insertionKey`,
  // `insertionIndex`, etc.) lazily calls -[NSPositionalSpecifier evaluate] and
  // caches the result behind an internal `_evaluated` flag:
  //
  //  1. NSCreateCommand has not yet called -[NSPositionalSpecifier
  //     setInsertionClassDescription:] on `location`. Evaluating `location`
  //     with a nil insertion class description fails (for e.g. `at end`),
  //     marks `location` as `_evaluated = YES` with a nil `insertionContainer`,
  //     and records an error on NSScriptExecutionContext.
  //  2. -[NSPositionalSpecifier setInsertionClassDescription:] does NOT reset
  //     `_evaluated`, so when -[NSCreateCommand performDefaultImplementation]
  //     later calls `setInsertionClassDescription:` and `evaluate`, `evaluate`
  //     is a no-op and NSCreateCommand silently bails out returning nil with
  //     `scriptErrorNumber == 0` without ever creating the window.
  //  3. Even if `insertionClassDescription` were set early, evaluating
  //     `location` before suspending to load an unloaded profile would freeze a
  //     stale `insertionIndex` from before the profile finished loading.
  //
  // Instead, read `location.objectSpecifier` (which is a pure getter and does
  // not trigger evaluation) and walk its `containerSpecifier` chain, only
  // evaluating specifiers whose `keyClassDescription` is ProfileAppleScript.
  // Filtering by `keyClassDescription` also avoids evaluating non-profile
  // sub-specifiers (such as `window 1` on an unloaded profile), which would
  // fail and poison NSScriptExecutionContext's error state.
  NSPositionalSpecifier* location =
      base::apple::ObjCCast<NSPositionalSpecifier>(
          command.evaluatedArguments[@"Location"]);
  if (location) {
    NSString* profile_class_name =
        NSStringFromClass([ProfileAppleScript class]);
    for (NSScriptObjectSpecifier* spec = location.objectSpecifier; spec;
         spec = spec.containerSpecifier) {
      if ([spec.keyClassDescription.implementationClassName
              isEqualToString:profile_class_name]) {
        if ((profile = ResolveProfileAppleScript(spec))) {
          return profile;
        }
      }
    }
  }

  return nil;
}

}  // namespace

@implementation ChromeCreateCommand

- (id)performDefaultImplementation {
  // Profiles only need to be loaded in the case of window creation, so if this
  // creation command isn't for a window, let the default implementation
  // continue.
  if (![self.createClassDescription.implementationClassName
          isEqualToString:NSStringFromClass([WindowAppleScript class])]) {
    return [super performDefaultImplementation];
  }

  // Suspend the window creation command, load the profile, and when the profile
  // is loaded, resume.
  __block bool errorOccurred = false;
  __block bool executionSuspended = false;
  __block bool profileLoadedSynchronously = false;

  auto profileLoadedCallback = base::BindOnce(^(Profile* profile) {
    std::optional<AppleScript::ScopedCurrentScriptCommand> current_command;
    if (executionSuspended) {
      current_command.emplace(self);
    }

    if (!profile) {
      AppleScript::SetError(AppleScript::Error::kGetProfile);
      if (executionSuspended) {
        [self resumeExecutionWithResult:nil];
      } else {
        errorOccurred = true;
      }
      return;
    }

    if (executionSuspended) {
      id result = [super performDefaultImplementation];
      [self resumeExecutionWithResult:result];
    } else {
      profileLoadedSynchronously = true;
    }
  });

  if (ProfileAppleScript* specifiedProfile = ProfileForCreateCommand(self)) {
    app_controller_mac::RunInProfileSafely(
        specifiedProfile.profilePath, std::move(profileLoadedCallback),
        app_controller_mac::kIgnoreOnFailure);
  } else {
    app_controller_mac::RunInLastProfileSafely(
        std::move(profileLoadedCallback), app_controller_mac::kIgnoreOnFailure);
  }

  if (errorOccurred) {
    return nil;
  }

  if (profileLoadedSynchronously) {
    // The profile was loaded successfully, so let the default implementation
    // continue.
    return [super performDefaultImplementation];
  }

  executionSuspended = true;
  [self suspendExecution];
  return nil;
}

@end

@interface WindowAppleScript ()

// The NSWindow that corresponds to this window.
@property(readonly) NSWindow* nativeHandle;

@end

@implementation WindowAppleScript {
  // A note about lifetimes: It's not expected that this object will ever be
  // deleted behind the back of this class. AppleScript does not hold onto
  // objects between script runs; it will retain the object specifier, and if
  // needed again, AppleScript will re-iterate over the objects, and look for
  // the specified object. However, there's no hard guarantee that a race
  // couldn't be made to happen, and in tests things are torn down at odd times,
  // so it's best to use a real weak pointer.
  base::WeakPtr<BrowserWindowInterface> _browser;
}

- (instancetype)init {
  // Check which mode to open a new window.
  NSScriptCommand* command = AppleScript::GetCurrentScriptCommand();
  NSString* mode = command.evaluatedArguments[@"KeyDictionary"][@"mode"];

  ProfileAppleScript* specifiedProfile = ProfileForCreateCommand(command);
  Profile* targetProfile =
      specifiedProfile ? GetLoadedProfileForProfileAppleScript(specifiedProfile)
                       : AppController.sharedController.lastProfileIfLoaded;

  // At this point, ChromeCreateCommand has attempted to load any profiles that
  // are not loaded. If the target profile is still null, there is nothing left
  // to be done except return an error.
  if (!targetProfile) {
    AppleScript::SetError(AppleScript::Error::kGetProfile);
    return nil;
  } else {
    // Ensure that the profile is a non-OTR profile, so that it's possible to
    // create a non-OTR window, below.
    targetProfile = targetProfile->GetOriginalProfile();
  }

  Profile* profile;
  if ([mode isEqualToString:AppleScript::kIncognitoWindowMode]) {
    profile = targetProfile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  } else if ([mode isEqualToString:AppleScript::kNormalWindowMode] || !mode) {
    profile = targetProfile;
  } else {
    // Mode cannot be anything else.
    AppleScript::SetError(AppleScript::Error::kInvalidMode);
    return nil;
  }
  // Set mode and profile to nil, to ensure that they are not set once more.
  id keyDict = command.evaluatedArguments[@"KeyDictionary"];
  if ([keyDict isKindOfClass:[NSMutableDictionary class]]) {
    [keyDict setValue:nil forKey:@"mode"];
    [keyDict setValue:nil forKey:@"profile"];
  }

  return [self initWithProfile:profile];
}

- (instancetype)initWithProfile:(Profile*)aProfile {
  CHECK(aProfile);

  // Since AppleScript requests can arrive at any time, including during browser
  // shutdown or profile deletion, we have to check whether it's okay to spawn a
  // new browser for the specified profile or not.
  if (GetBrowserWindowCreationStatusForProfile(*aProfile) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    self = nil;
    return nil;
  }

  BrowserWindowInterface* browser =
      waap::CreateBrowserWindowAndRecordCreationSource(
          BrowserWindowCreateParams(aProfile, /*from_user_gesture=*/false),
          waap::NewWindowCreationSource::kNewEmptyWindow);
  // TODO(crbug.com/452431839): Make a new NewTabTypes enum value for new tabs
  // made with AppleScript requests.
  chrome::NewTab(browser, NewTabTypes::kNewTabCommand);
  browser->GetWindow()->Show();

  return [self initWithBrowser:browser];
}

- (instancetype)initWithBrowser:(BrowserWindowInterface*)browser {
  CHECK(browser);

  if ((self = [super init])) {
    // It is safe to be weak, if a window goes away (eg user closing a window)
    // the AppleScript runtime calls appleScriptWindows in
    // BrowserCrApplication and this particular window is never returned.
    _browser = browser->GetWeakPtr();
    self.uniqueID =
        [NSString stringWithFormat:@"%d", _browser->GetSessionID().id()];

    // Windows are owned by profiles, unless the profile is a guest profile.
    //
    // Guest profiles are not in the list of the app's profiles, so making a
    // window a child of that profile would be weird. Therefore, make such a
    // window be owned directly by the app.
    [self setContainer:self.profile ?: NSApp
              property:AppleScript::kWindowsProperty];
  }
  return self;
}

- (NSWindow*)nativeHandle {
  if (!_browser) {
    return nil;
  }

  // GetWindow() can return null during startup.
  if (_browser->GetWindow()) {
    return _browser->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  }
  return nil;
}

- (NSNumber*)activeTabIndex {
  if (!_browser) {
    return nil;
  }

  int activeTabIndex = _browser->GetTabStripModel()->active_index();
  if (activeTabIndex == TabStripModel::kNoTab) {
    return nil;
  }
  // Note: AppleScript is 1-based, that is lists begin with index 1.
  return @(activeTabIndex + 1);
}

- (void)setActiveTabIndex:(NSNumber*)anActiveTabIndex {
  if (!_browser) {
    return;
  }
  TabStripModel* tabStrip = _browser->GetTabStripModel();

  // Note: AppleScript is 1-based, that is lists begin with index 1.
  int atIndex = anActiveTabIndex.intValue - 1;
  if (atIndex >= 0 && atIndex < tabStrip->count()) {
    tabStrip->ActivateTabAt(
        atIndex, TabStripUserGestureDetails(
                     TabStripUserGestureDetails::GestureType::kOther));
  } else {
    AppleScript::SetError(AppleScript::Error::kInvalidTab);
  }
}

- (NSString*)givenName {
  if (!_browser) {
    return nil;
  }

  return base::SysUTF8ToNSString(
      WindowMetadataController::From(_browser.get())->user_title());
}

- (void)setGivenName:(NSString*)name {
  if (!_browser) {
    return;
  }

  WindowMetadataController::From(_browser.get())
      ->SetWindowUserTitle(base::SysNSStringToUTF8(name));
}

- (NSString*)mode {
  if (!_browser) {
    return nil;
  }

  Profile* profile = _browser->GetProfile();
  if (profile->IsOffTheRecord()) {
    return AppleScript::kIncognitoWindowMode;
  }
  return AppleScript::kNormalWindowMode;
}

- (void)setMode:(NSString*)theMode {
  // Cannot set mode after window is created.
  if (theMode) {
    AppleScript::SetError(AppleScript::Error::kSetMode);
  }
}

- (ProfileAppleScript*)profile {
  if (!_browser || !_browser->GetProfile()) {
    return nil;
  }

  return [[ProfileAppleScript alloc] initWithProfile:_browser->GetProfile()];
}

- (TabAppleScript*)activeTab {
  if (!_browser) {
    return nil;
  }

  TabAppleScript* currentTab = [[TabAppleScript alloc]
      initWithWebContents:_browser->GetTabStripModel()->GetActiveWebContents()];
  [currentTab setContainer:self property:AppleScript::kTabsProperty];
  return currentTab;
}

- (void)setActiveTab:(TabAppleScript*)aTab {
  if (!_browser) {
    return;
  }
  TabStripModel* tabStrip = _browser->GetTabStripModel();

  int tabIndex = tabStrip->GetIndexOfWebContents(aTab.webContents);
  if (tabIndex != TabStripModel::kNoTab) {
    tabStrip->ActivateTabAt(
        tabIndex, TabStripUserGestureDetails(
                      TabStripUserGestureDetails::GestureType::kOther));
  } else {
    AppleScript::SetError(AppleScript::Error::kInvalidTab);
  }
}

- (NSArray<TabAppleScript*>*)tabs {
  if (!_browser) {
    return nil;
  }

  TabStripModel* tabStrip = _browser->GetTabStripModel();
  NSMutableArray* tabs = [NSMutableArray arrayWithCapacity:tabStrip->count()];

  for (int i = 0; i < tabStrip->count(); ++i) {
    // Check to see if tab is closing.
    content::WebContents* webContents = tabStrip->GetWebContentsAt(i);
    if (webContents->IsBeingDestroyed()) {
      continue;
    }

    TabAppleScript* tab =
        [[TabAppleScript alloc] initWithWebContents:webContents];
    [tab setContainer:self property:AppleScript::kTabsProperty];
    [tabs addObject:tab];
  }
  return tabs;
}

- (void)insertInTabs:(TabAppleScript*)aTab {
  if (!_browser) {
    return;
  }

  // This method gets called when a new tab is created so
  // the container and property are set here.
  [aTab setContainer:self property:AppleScript::kTabsProperty];

  content::WebContents* contents = chrome::AddSelectedTabWithURL(
      _browser.get(), GURL(chrome::kChromeUINewTabURL),
      ui::PAGE_TRANSITION_TYPED);
  [aTab setWebContents:contents];
}

- (void)insertInTabs:(TabAppleScript*)aTab atIndex:(int)index {
  if (!_browser) {
    return;
  }

  // This method gets called when a new tab is created so
  // the container and property are set here.
  [aTab setContainer:self property:AppleScript::kTabsProperty];

  NavigateParams params(_browser.get(), GURL(chrome::kChromeUINewTabURL),
                        ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.tabstrip_index = index;
  Navigate(&params);

  [aTab setWebContents:params.navigated_or_inserted_contents];
}

- (void)removeFromTabsAtIndex:(int)index {
  if (!_browser) {
    return;
  }

  if (index < 0 || index >= _browser->GetTabStripModel()->count()) {
    return;
  }
  _browser->GetTabStripModel()->CloseWebContentsAt(
      index, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
}

- (NSNumber*)orderedIndex {
  return @(self.nativeHandle.orderedIndex);
}

- (void)setOrderedIndex:(NSNumber*)anIndex {
  int index = anIndex.intValue - 1;
  if (index < 0 ||
      index >=
          static_cast<int>(GlobalBrowserCollection::GetInstance()->GetSize())) {
    AppleScript::SetError(AppleScript::Error::kWrongIndex);
    return;
  }
  self.nativeHandle.orderedIndex = index;
}

// Get and set values from the associated NSWindow.
- (id)valueForUndefinedKey:(NSString*)key {
  return [self.nativeHandle valueForKey:key];
}

- (void)setValue:(id)value forUndefinedKey:(NSString*)key {
  [self.nativeHandle setValue:value forKey:key];
}

- (void)handlesCloseScriptCommand:(NSCloseCommand*)command {
  if (!_browser) {
    return;
  }

  // GetWindow() can return null during startup.
  if (_browser->GetWindow()) {
    _browser->GetWindow()->Close();
  }
}

@end

namespace AppleScript {

NSArray<WindowAppleScript*>* GetWindowsForContainer(
    std::optional<base::FilePath> profile_path) {
  std::map<NSWindow*, BrowserWindowInterface*> browsers;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (browser->capabilities()->IsAttemptingToCloseBrowser()) {
          return true;
        }

        if (profile_path.has_value() &&
            browser->GetProfile()->GetOriginalProfile()->GetPath() !=
                profile_path.value()) {
          return true;
        }

        browsers.emplace(
            browser->GetWindow()->GetNativeWindow().GetNativeNSWindow(),
            browser);
        return true;
      });

  NSMutableArray<WindowAppleScript*>* result = [NSMutableArray array];
  for (NSWindow* window in NSApp.orderedWindows) {
    const auto& browser_it = browsers.find(window);
    if (browser_it == browsers.end()) {
      continue;
    }

    WindowAppleScript* a_window =
        [[WindowAppleScript alloc] initWithBrowser:browser_it->second];
    [result addObject:a_window];
  }

  return result;
}

void InsertWindowInContainerAtIndex(
    WindowAppleScript* window,
    int index,
    std::optional<base::FilePath> profile_path) {
  if (!window || index < 0) {
    AppleScript::SetError(AppleScript::Error::kWrongIndex);
    return;
  }

  NSWindow* target_native_window = window.nativeHandle;
  NSArray<WindowAppleScript*>* container_windows =
      GetWindowsForContainer(profile_path);
  NSMutableArray<NSWindow*>* other_windows = [NSMutableArray array];
  for (WindowAppleScript* existing in container_windows) {
    NSWindow* native_window = existing.nativeHandle;
    if (native_window && native_window != target_native_window) {
      [other_windows addObject:native_window];
    }
  }

  if (index > static_cast<int>(other_windows.count)) {
    AppleScript::SetError(AppleScript::Error::kWrongIndex);
    return;
  }

  if (!target_native_window || other_windows.count == 0) {
    return;
  }

  if (index == 0) {
    NSInteger first_window_number = other_windows[0].windowNumber;
    [target_native_window orderWindow:NSWindowAbove
                           relativeTo:first_window_number];
  } else {
    NSInteger anchor_window_number = other_windows[index - 1].windowNumber;
    [target_native_window orderWindow:NSWindowBelow
                           relativeTo:anchor_window_number];
    // At this point, while -[NSApp orderedWindows] returns the new window
    // order, the order is not reflected on the screen. It seems that doing this
    // window order manipulation from within an AppleScript handler does not
    // work. One approach might be to post the window order manipulation to the
    // main thread for processing after the handler ends, but that would then
    // create a new issue for subsequent window manipulations from the same
    // AppleScript, where one window's positioning would not be reflected in the
    // next.
    //
    // Looking at -[NSWindow(NSScripting) setOrderedIndex:] which is used by the
    // stock AppleScript handlers, after calling -orderWindow:relativeTo:, they
    // then force the front window to be key. That seems to make the window
    // order take effect, but has the unfortunate side effect of activating and
    // ordering the front window to the global front whether or not Chromium is
    // active itself.
    //
    // Use that workaround for now; it matches the (unfortunate) built-in
    // behavior. Perhaps another, better, way can be discovered.
    [NSApp.orderedWindows.firstObject makeKeyWindow];
  }
}

}  // namespace AppleScript
