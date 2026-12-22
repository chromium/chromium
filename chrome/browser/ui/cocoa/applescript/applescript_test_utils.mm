// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#import "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/base_paths.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/path_service.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

// SPI to load a script suite from a raw .sdef file.
@interface NSScriptSuiteRegistry (SPI)
- (void)_loadSuitesFromSDEFData:(NSData*)data bundle:(NSBundle*)bundle;
@end

@interface NSBundle (TestSDEFInfoDictionary)
- (NSDictionary<NSString*, id>*)testSDEF_infoDictionary;
@end

@implementation NSBundle (TestSDEFInfoDictionary)

- (NSDictionary<NSString*, id>*)testSDEF_infoDictionary {
  NSDictionary<NSString*, id>* orig = [self testSDEF_infoDictionary];
  // Compare `bundleURL` rather than pointer equality or `-isEqual:` because
  // ScopedBundleSwizzlerMac wraps the real main bundle in an NSProxy (which
  // does not forward `-isEqual:`).
  if (![self.bundleURL isEqual:NSBundle.mainBundle.bundleURL]) {
    return orig;
  }
  NSMutableDictionary<NSString*, id>* modified =
      orig ? [orig mutableCopy] : [NSMutableDictionary dictionary];
  modified[@"OSAScriptingDefinition"] = @"scripting.sdef";
  return modified;
}

@end

// An NSScriptSuiteRegistry subclass that loads an .sdef directly in SDEF mode.
// -[NSScriptSuiteRegistry init] checks NSBundle.mainBundle.infoDictionary for
// "OSAScriptingDefinition" to decide whether to initialize in SDEF mode (which
// loads Intrinsics.sdef and batches suite registration) vs. legacy .scriptSuite
// mode. Without SDEF mode, loading .sdef data leaves relationship element types
// unresolved.
@interface TestSDEFRegistry : NSScriptSuiteRegistry
- (instancetype)initWithSDEFData:(NSData*)sdefData NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation TestSDEFRegistry {
  NSData* __strong _sdefData;
}

- (instancetype)initWithSDEFData:(NSData*)sdefData {
  // Note that this violates the convention of `if (self = [super init])`
  // initialization. There must be an active swizzler around the `[super init]`
  // call to catch initialization and return the specific Info.plist keys that
  // will make the registry switch into .sdef mode, and the data that the
  // swizzler relies on must be present.
  _sdefData = sdefData;
  base::apple::ScopedObjCClassSwizzler swizzler(
      [NSBundle class], @selector(infoDictionary),
      @selector(testSDEF_infoDictionary));
  return [super init];
}

- (void)loadSuitesFromBundle:(NSBundle*)bundle {
  if ([bundle.bundleURL isEqual:NSBundle.mainBundle.bundleURL]) {
    [self _loadSuitesFromSDEFData:_sdefData bundle:bundle];
  } else {
    [super loadSuitesFromBundle:bundle];
  }
}

@end

namespace {

bool g_has_last_profile_override = false;
Profile* g_last_profile_override = nullptr;

// Dispatches a raw Apple event to the current process and returns its reply
// descriptor, or nil if dispatch fails.
NSAppleEventDescriptor* DispatchAppleEvent(NSAppleEventDescriptor* event) {
  AppleEvent raw_reply = {typeNull, nullptr};
  OSErr create_err =
      AECreateAppleEvent(kCoreEventClass, kAEAnswer,
                         NSAppleEventDescriptor.currentProcessDescriptor.aeDesc,
                         kAutoGenerateReturnID, kAnyTransactionID, &raw_reply);
  EXPECT_EQ(noErr, create_err);
  if (create_err != noErr) {
    return nil;
  }

  // `handlerRefCon` is annotated nonnull in Foundation's headers, though the
  // built-in Cocoa Scripting dispatcher ignores it.
  int unused_refcon = 0;
  OSErr dispatch_err = [NSAppleEventManager.sharedAppleEventManager
      dispatchRawAppleEvent:event.aeDesc
               withRawReply:&raw_reply
              handlerRefCon:&unused_refcon];
  // Wrap `raw_reply` unconditionally so `NSAppleEventDescriptor` takes
  // ownership and disposes it on dealloc even if dispatch failed.
  NSAppleEventDescriptor* reply =
      [[NSAppleEventDescriptor alloc] initWithAEDescNoCopy:&raw_reply];
  EXPECT_EQ(noErr, dispatch_err);
  return dispatch_err == noErr ? reply : nil;
}

}  // namespace

@interface AppController (TestLastProfileOverride)
- (Profile*)testAppleScript_lastProfile;
@end

@implementation AppController (TestLastProfileOverride)

- (Profile*)testAppleScript_lastProfile {
  return g_last_profile_override;
}

@end

namespace AppleScript {

bool EnsureAppleScriptSuiteLoaded() {
  // Look up a class from the Chromium .sdef file to verify that it was
  // correctly loaded. If it was already loaded, great!
  if ([NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode]) {
    return true;
  }

  base::FilePath src_dir;
  if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &src_dir)) {
    return false;
  }
  base::FilePath sdef_path =
      src_dir.AppendASCII("chrome/browser/ui/cocoa/applescript/scripting.sdef");
  NSData* sdef_data =
      [NSData dataWithContentsOfURL:base::apple::FilePathToNSURL(sdef_path)];
  if (!sdef_data) {
    return false;
  }

  TestSDEFRegistry* registry =
      [[TestSDEFRegistry alloc] initWithSDEFData:sdef_data];
  [NSScriptSuiteRegistry setSharedScriptSuiteRegistry:registry];

  return [registry classDescriptionWithAppleEventCode:kTabClassCode] != nil;
}

NSScriptCommandDescription* GetCoreSuiteCommandDescription(AEEventID event_id) {
  return [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
      commandDescriptionWithAppleEventClass:kAECoreSuite
                          andAppleEventCode:event_id];
}

NSScriptClassDescription* GetClassDescription(FourCharCode apple_event_code) {
  return [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
      classDescriptionWithAppleEventCode:apple_event_code];
}

AppleEventResult DispatchAppleEventWithResult(NSAppleEventDescriptor* event) {
  AppleEventResult result;
  NSAppleEventDescriptor* reply = DispatchAppleEvent(event);
  if (!reply) {
    return result;
  }
  NSAppleEventDescriptor* err_desc =
      [reply paramDescriptorForKeyword:keyErrorNumber];
  result.error_number = err_desc ? err_desc.int32Value : 0;
  NSAppleEventDescriptor* err_str_desc =
      [reply paramDescriptorForKeyword:keyErrorString];
  result.error_string = err_str_desc ? err_str_desc.stringValue : nil;
  result.descriptor = [reply paramDescriptorForKeyword:keyDirectObject];
  return result;
}

NSAppleEventDescriptor* MakeCoreSuiteEvent(AEEventID event_id) {
  return [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                                  eventID:event_id
                                         targetDescriptor:nil
                                                 returnID:kAutoGenerateReturnID
                                            transactionID:kAnyTransactionID];
}

NSAppleEventDescriptor* MakeDescriptorList(
    NSArray<NSAppleEventDescriptor*>* descriptors) {
  NSAppleEventDescriptor* list = [NSAppleEventDescriptor listDescriptor];
  NSInteger index = 1;
  for (NSAppleEventDescriptor* desc in descriptors) {
    [list insertDescriptor:desc atIndex:index++];
  }
  return list;
}

NSAppleEventDescriptor* MakeRecordDescriptor(
    std::initializer_list<std::pair<AEKeyword, NSAppleEventDescriptor*>>
        entries) {
  NSAppleEventDescriptor* record = [NSAppleEventDescriptor recordDescriptor];
  for (const auto& [keyword, value] : entries) {
    [record setDescriptor:value forKeyword:keyword];
  }
  return record;
}

NSAppleEventDescriptor* MakeInsertionLocationDescriptor(
    NSScriptObjectSpecifier* object_specifier,
    OSType position) {
  return [MakeRecordDescriptor({
      {keyAEObject, object_specifier.descriptor},
      {keyAEPosition, [NSAppleEventDescriptor descriptorWithEnumCode:position]},
  }) coerceToDescriptorType:typeInsertionLoc];
}

TabAppleScript* ResolveTabFromObjectSpecifier(id object) {
  NSScriptObjectSpecifier* spec =
      base::apple::ObjCCast<NSScriptObjectSpecifier>(object);
  if (!spec) {
    return nil;
  }
  return base::apple::ObjCCast<TabAppleScript>(
      spec.objectsByEvaluatingSpecifier);
}

TabAppleScript* ResolveTabFromDescriptor(NSAppleEventDescriptor* desc) {
  if (!desc || desc.descriptorType != typeObjectSpecifier) {
    return nil;
  }
  return ResolveTabFromObjectSpecifier(
      [NSScriptObjectSpecifier objectSpecifierWithDescriptor:desc]);
}

NSArray<TabAppleScript*>* ResolveTabListFromDescriptor(
    NSAppleEventDescriptor* desc) {
  if (!desc || desc.descriptorType != typeAEList) {
    return nil;
  }
  NSMutableArray<TabAppleScript*>* tabs =
      [NSMutableArray arrayWithCapacity:desc.numberOfItems];
  for (NSInteger i = 1; i <= desc.numberOfItems; ++i) {
    TabAppleScript* tab = ResolveTabFromDescriptor([desc descriptorAtIndex:i]);
    if (!tab) {
      return nil;
    }
    [tabs addObject:tab];
  }
  return tabs;
}

NSPropertySpecifier* MakePropertySpecifier(
    NSScriptObjectSpecifier* container_spec,
    NSString* key) {
  return [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:container_spec.keyClassDescription
                     containerSpecifier:container_spec
                                    key:key];
}

NSPropertySpecifier* MakeAllWindowsSpecifier() {
  return [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:GetClassDescription(cApplication)
                     containerSpecifier:nil
                                    key:AppleScript::kWindowsProperty];
}

NSIndexSpecifier* MakeWindowIndexSpecifier(NSInteger index) {
  return [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:GetClassDescription(cApplication)
                     containerSpecifier:nil
                                    key:AppleScript::kWindowsProperty
                                  index:index];
}

NSIndexSpecifier* MakeTabIndexSpecifier(WindowAppleScript* window,
                                        NSInteger index) {
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  return [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:window_spec.keyClassDescription
                     containerSpecifier:window_spec
                                    key:AppleScript::kTabsProperty
                                  index:index];
}

NSPropertySpecifier* MakeTabsPropertySpecifier(WindowAppleScript* window) {
  return MakePropertySpecifier(window.objectSpecifier,
                               AppleScript::kTabsProperty);
}

NSPropertySpecifier* MakeActiveTabSpecifier(WindowAppleScript* window) {
  return MakePropertySpecifier(window.objectSpecifier,
                               AppleScript::kActiveTabProperty);
}

NSRangeSpecifier* MakeTabRangeSpecifier(WindowAppleScript* window,
                                        NSInteger start_index,
                                        NSInteger end_index) {
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  NSScriptClassDescription* window_class_desc = window_spec.keyClassDescription;
  NSIndexSpecifier* start_spec = [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:window_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kTabsProperty
                                  index:start_index];
  start_spec.containerIsRangeContainerObject = YES;
  NSIndexSpecifier* end_spec = [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:window_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kTabsProperty
                                  index:end_index];
  end_spec.containerIsRangeContainerObject = YES;
  return [[NSRangeSpecifier alloc]
      initWithContainerClassDescription:window_class_desc
                     containerSpecifier:window_spec
                                    key:AppleScript::kTabsProperty
                         startSpecifier:start_spec
                           endSpecifier:end_spec];
}

NSWhoseSpecifier* MakeTabsWhosePropertyEqualsSpecifier(
    NSScriptObjectSpecifier* container_spec,
    NSString* key,
    id value) {
  NSScriptClassDescription* tab_class_desc = GetClassDescription(kTabClassCode);
  NSPropertySpecifier* prop_spec = [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:tab_class_desc
                     containerSpecifier:nil
                                    key:key];
  prop_spec.containerIsObjectBeingTested = YES;
  NSSpecifierTest* test =
      [[NSSpecifierTest alloc] initWithObjectSpecifier:prop_spec
                                    comparisonOperator:NSEqualToComparison
                                            testObject:value];
  return [[NSWhoseSpecifier alloc]
      initWithContainerClassDescription:container_spec.keyClassDescription
                     containerSpecifier:container_spec
                                    key:AppleScript::kTabsProperty
                                   test:test];
}

std::vector<content::WebContents*> GetTabWebContentsOrder(
    BrowserWindowInterface* browser) {
  TabStripModel* tab_strip = browser->GetTabStripModel();
  std::vector<content::WebContents*> contents;
  contents.reserve(tab_strip->count());
  for (int i = 0; i < tab_strip->count(); ++i) {
    contents.push_back(tab_strip->GetWebContentsAt(i));
  }
  return contents;
}

content::WebContents* AddTabAndWait(BrowserWindowInterface* browser,
                                    const GURL& url) {
  content::WebContents* contents =
      chrome::AddSelectedTabWithURL(browser, url, ui::PAGE_TRANSITION_TYPED);
  EXPECT_TRUE(content::WaitForLoadStop(contents));
  return contents;
}

content::WebContents* AddTabAndWait(BrowserWindowInterface* browser) {
  return AddTabAndWait(browser, GURL("about:blank"));
}

Profile& CreateTestProfile(ProfileManager* profile_manager,
                           std::u16string_view name) {
  Profile& profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  if (!name.empty()) {
    ProfileAttributesEntry* entry =
        profile_manager->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(profile.GetPath());
    EXPECT_TRUE(entry);
    if (entry) {
      entry->SetLocalProfileName(std::u16string(name),
                                 /*is_default_name=*/false);
    }
  }
  return profile;
}

NSInteger RunWithScriptCommand(base::FunctionRef<void()> action) {
  NSScriptCommand* command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_command(command);
  action();
  return command.scriptErrorNumber;
}

ScopedLastProfileOverride::ScopedLastProfileOverride(Profile* profile)
    : swizzler_([AppController class],
                @selector(lastProfile),
                @selector(testAppleScript_lastProfile)) {
  CHECK(!g_has_last_profile_override);
  g_has_last_profile_override = true;
  g_last_profile_override = profile;
}

ScopedLastProfileOverride::~ScopedLastProfileOverride() {
  g_last_profile_override = nullptr;
  g_has_last_profile_override = false;
}

}  // namespace AppleScript
