// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_APPLESCRIPT_TEST_UTILS_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_APPLESCRIPT_TEST_UTILS_H_

#include <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>
#include <MacTypes.h>

#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/functional/function_ref.h"

class BrowserWindowInterface;
class GURL;
class Profile;
class ProfileManager;
@class TabAppleScript;
@class WindowAppleScript;

namespace content {
class WebContents;
}

namespace AppleScript {

// Unpacked reply from dispatching a raw Apple event via
// `DispatchAppleEventWithResult()`.
struct AppleEventResult {
  // The reply's direct object (`keyDirectObject`), or nil if absent or on
  // error.
  NSAppleEventDescriptor* descriptor = nil;
  // The reply's error number (`keyErrorNumber`), 0 (`noErr`) on success, or -1
  // if dispatching the event failed to produce a reply.
  int error_number = -1;
  // The reply's error message (`keyErrorString`), or nil if none was set.
  NSString* error_string = nil;
};

// Loads the Chromium script suite as defined by the .sdef so that test code can
// do end-to-end testing. Returns true iff the suite was successfully loaded.
bool EnsureAppleScriptSuiteLoaded();

// Returns the `NSScriptCommandDescription` for `event_id` in `kAECoreSuite`.
NSScriptCommandDescription* GetCoreSuiteCommandDescription(AEEventID event_id);

// Returns the `NSScriptClassDescription` for `apple_event_code` from the shared
// script suite registry.
NSScriptClassDescription* GetClassDescription(FourCharCode apple_event_code);

// Dispatches a raw Apple event to the current process and unpacks the reply's
// direct object descriptor and error details.
AppleEventResult DispatchAppleEventWithResult(NSAppleEventDescriptor* event);

// Builds an Apple event in `kAECoreSuite` with `event_id` and no explicit
// target descriptor, suitable for in-process dispatch in tests.
NSAppleEventDescriptor* MakeCoreSuiteEvent(AEEventID event_id);

// Builds a `typeAEList` descriptor containing `descriptors` in order.
NSAppleEventDescriptor* MakeDescriptorList(
    NSArray<NSAppleEventDescriptor*>* descriptors);

// Builds a `typeAERecord` descriptor populated with `entries`.
NSAppleEventDescriptor* MakeRecordDescriptor(
    std::initializer_list<std::pair<AEKeyword, NSAppleEventDescriptor*>>
        entries);

// Builds a `typeInsertionLoc` descriptor (e.g. `before`, `after`, `beginning`,
// `end` of `object_specifier`).
NSAppleEventDescriptor* MakeInsertionLocationDescriptor(
    NSScriptObjectSpecifier* object_specifier,
    OSType position);

// Evaluates an `NSScriptObjectSpecifier` (e.g. returned from an
// `NSScriptCommand`), returning nil if `object` is not a specifier evaluating
// to `TabAppleScript`.
TabAppleScript* ResolveTabFromObjectSpecifier(id object);

// Evaluates a single-tab object specifier descriptor, returning nil if it is
// not a `TabAppleScript` specifier.
TabAppleScript* ResolveTabFromDescriptor(NSAppleEventDescriptor* desc);

// Evaluates a `typeAEList` descriptor of tab object specifiers, returning nil
// if any element is not a `TabAppleScript`.
NSArray<TabAppleScript*>* ResolveTabListFromDescriptor(
    NSAppleEventDescriptor* desc);

// Creates an `NSPropertySpecifier` for `<key> of <container_spec>`.
NSPropertySpecifier* MakePropertySpecifier(
    NSScriptObjectSpecifier* container_spec,
    NSString* key);

// Creates an `NSPropertySpecifier` for `windows` (`every window`) on the
// application object.
NSPropertySpecifier* MakeAllWindowsSpecifier();

// Creates an `NSIndexSpecifier` for `window <index + 1>` on the application
// object.
NSIndexSpecifier* MakeWindowIndexSpecifier(NSInteger index);

// Creates an `NSIndexSpecifier` for `tab <index + 1> of <window>`.
NSIndexSpecifier* MakeTabIndexSpecifier(WindowAppleScript* window,
                                        NSInteger index);

// Creates an `NSPropertySpecifier` for `tabs of <window>`.
NSPropertySpecifier* MakeTabsPropertySpecifier(WindowAppleScript* window);

// Creates an `NSPropertySpecifier` for `active tab of <window>`.
NSPropertySpecifier* MakeActiveTabSpecifier(WindowAppleScript* window);

// Creates an `NSRangeSpecifier` for
// `tabs <start_index + 1> thru <end_index + 1> of <window>`.
NSRangeSpecifier* MakeTabRangeSpecifier(WindowAppleScript* window,
                                        NSInteger start_index,
                                        NSInteger end_index);

// Creates an `NSWhoseSpecifier` for
// `every tab of <container_spec> whose <key> is <value>`.
// `container_spec` must target a window or collection of windows (e.g.
// `window.objectSpecifier` or an `appleScriptWindows` property specifier).
NSWhoseSpecifier* MakeTabsWhosePropertyEqualsSpecifier(
    NSScriptObjectSpecifier* container_spec,
    NSString* key,
    id value);

// Returns the ordered list of `WebContents` currently in `browser`'s tab strip.
// `browser` must be non-null.
std::vector<content::WebContents*> GetTabWebContentsOrder(
    BrowserWindowInterface* browser);

// Adds a new selected tab navigated to `url` (or `about:blank` when omitted)
// in `browser` and waits for its load to finish. `browser` must be non-null.
content::WebContents* AddTabAndWait(BrowserWindowInterface* browser,
                                    const GURL& url);
content::WebContents* AddTabAndWait(BrowserWindowInterface* browser);

// Creates a new profile under a non-null `profile_manager` at the next
// generated directory path. If `name` is non-empty, sets its local profile name
// in `ProfileAttributesStorage`.
Profile& CreateTestProfile(ProfileManager* profile_manager,
                           std::u16string_view name = {});

// Runs `action` with a fresh `NSScriptCommand` installed as the current script
// command and returns its resulting `scriptErrorNumber` (0 on success).
NSInteger RunWithScriptCommand(base::FunctionRef<void()> action);

// Temporarily overrides `AppController.sharedController.lastProfile` to return
// `profile` (which may be null) for the lifetime of this object. Cannot be
// nested.
class ScopedLastProfileOverride {
 public:
  explicit ScopedLastProfileOverride(Profile* profile);
  ScopedLastProfileOverride(const ScopedLastProfileOverride&) = delete;
  ScopedLastProfileOverride& operator=(const ScopedLastProfileOverride&) =
      delete;
  ~ScopedLastProfileOverride();

 private:
  base::apple::ScopedObjCClassSwizzler swizzler_;
};

}  // namespace AppleScript

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_APPLESCRIPT_TEST_UTILS_H_
