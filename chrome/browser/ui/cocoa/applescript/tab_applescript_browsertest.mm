// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"

#import <AppKit/AppKit.h>
#include <Carbon/Carbon.h>
#include <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include <utility>

#import "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/mac/mac_util.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/chrome_browser_application_mac.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace AppleScript {

namespace {

class TabAppleScriptTest : public InProcessBrowserTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override { disabler_.SetUp(); }

  DevToolsDisabler disabler_;
};

// Calls the method that handles the "View Source" command and returns the
// script error number.
int ExecuteViewSourceCommand(TabAppleScript* tab_applescript) {
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  [tab_applescript handlesViewSourceScriptCommand:nil];
  return fake_script_command.scriptErrorNumber;
}

// Calls the method that handles the "Execute Javascript" command and returns
// the script error number.
int ExecuteJavascriptCommand(TabAppleScript* tab_applescript) {
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  [tab_applescript handlesExecuteJavascriptScriptCommand:nil];
  return fake_script_command.scriptErrorNumber;
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Creation) {
  TabAppleScript* tab_applescript =
      [[TabAppleScript alloc] initWithWebContents:nullptr];
  EXPECT_FALSE(tab_applescript);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  tab_applescript = [[TabAppleScript alloc] initWithWebContents:web_contents];
  EXPECT_TRUE(tab_applescript);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, ViewSource) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  TabAppleScript* tab_applescript =
      [[TabAppleScript alloc] initWithWebContents:web_contents];

  disabler_.DisableDevTools();
  EXPECT_EQ(std::to_underlying(Error::kDevToolsUnsupported),
            ExecuteViewSourceCommand(tab_applescript));
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, ExecuteJavascript) {
  Profile* profile = browser()->GetProfile();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  TabAppleScript* tab_applescript =
      [[TabAppleScript alloc] initWithWebContents:web_contents];

  PrefService* prefs = profile->GetPrefs();
  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, false);
  EXPECT_EQ(std::to_underlying(Error::kJavaScriptUnsupported),
            ExecuteJavascriptCommand(tab_applescript));

  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, true);
  EXPECT_EQ(0, ExecuteJavascriptCommand(tab_applescript));

  disabler_.DisableDevTools();
  EXPECT_EQ(std::to_underlying(Error::kDevToolsUnsupported),
            ExecuteJavascriptCommand(tab_applescript));
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Reload) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents, url));

  NSScriptSuiteRegistry* registry =
      NSScriptSuiteRegistry.sharedScriptSuiteRegistry;
  NSScriptCommandDescription* command_desc =
      [registry commandDescriptionWithAppleEventClass:'CrSu'
                                    andAppleEventCode:'Rlod'];
  ASSERT_TRUE(command_desc);
  EXPECT_EQ(FourCharCode{'IgCa'},
            [command_desc appleEventCodeForArgumentWithName:@"ignoringCache"]);
  EXPECT_TRUE([command_desc isOptionalArgumentWithName:@"ignoringCache"]);
  EXPECT_NSEQ(@"boolean",
              [command_desc typeForArgumentWithName:@"ignoringCache"]);

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  TabAppleScript* tab = windows[0].activeTab;
  ASSERT_TRUE(tab);

  auto execute_reload = [&](NSDictionary<NSString*, id>* arguments) {
    content::TestNavigationObserver nav_observer(web_contents, 1);
    content::NavigationHandleObserver handle_observer(web_contents, url);

    NSScriptCommand* command = [command_desc createCommandInstance];
    command.receiversSpecifier = tab.objectSpecifier;
    if (arguments) {
      command.arguments = arguments;
    }

    {
      ScopedCurrentScriptCommand scoped_current_command(command);
      [command executeCommand];
    }
    EXPECT_EQ(0, command.scriptErrorNumber);
    if (command.scriptErrorNumber != 0) {
      return content::ReloadType::NONE;
    }

    nav_observer.Wait();
    EXPECT_TRUE(handle_observer.has_committed());
    return handle_observer.reload_type();
  };

  // Default reload (no `ignoring cache` parameter) is a normal reload.
  EXPECT_EQ(content::ReloadType::NORMAL, execute_reload(nil));

  // Explicit `without ignoring cache` (`ignoring cache false`) is a normal
  // reload.
  EXPECT_EQ(content::ReloadType::NORMAL, execute_reload(
                                             @{@"ignoringCache" : @NO}));

  // Explicit `with ignoring cache` (`ignoring cache true`) bypasses the cache.
  EXPECT_EQ(content::ReloadType::BYPASSING_CACHE,
            execute_reload(
                @{@"ignoringCache" : @YES}));

  // Non-boolean (`missing value` / `NSNull`) falls back to a normal reload.
  EXPECT_EQ(content::ReloadType::NORMAL,
            execute_reload(@{@"ignoringCache" : NSNull.null}));
}

// Waits for `WebContents::IsCurrentlyAudible()` to match a target state.
class AudioStateWaiter : public content::WebContentsObserver {
 public:
  explicit AudioStateWaiter(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void WaitForAudibleState(bool expected_audible) {
    if (web_contents()->IsCurrentlyAudible() == expected_audible) {
      return;
    }
    expected_audible_ = expected_audible;
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  // content::WebContentsObserver:
  void OnAudioStateChanged(bool audible) override {
    if (quit_closure_ && audible == expected_audible_) {
      std::move(quit_closure_).Run();
    }
  }

 private:
  bool expected_audible_ = false;
  base::OnceClosure quit_closure_;
};

// Dispatches a raw Apple event and returns its reply descriptor.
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

// Dispatches an AppleScript `get` Apple event for `key` on `tab` and returns
// the resulting `NSAppleEventDescriptor` (or nil on error).
NSAppleEventDescriptor* ExecuteGetPropertyEvent(TabAppleScript* tab,
                                                NSString* key,
                                                int* error_number = nullptr) {
  NSScriptObjectSpecifier* tab_spec = tab.objectSpecifier;
  NSPropertySpecifier* prop_spec = [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:tab_spec.keyClassDescription
                     containerSpecifier:tab_spec
                                    key:key];
  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                               eventID:kAEGetData
                                      targetDescriptor:nil
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  [event setParamDescriptor:prop_spec.descriptor forKeyword:keyDirectObject];

  NSAppleEventDescriptor* reply = DispatchAppleEvent(event);
  if (!reply) {
    if (error_number) {
      *error_number = -1;
    }
    return nil;
  }
  if (error_number) {
    NSAppleEventDescriptor* err_desc =
        [reply paramDescriptorForKeyword:keyErrorNumber];
    *error_number = err_desc ? err_desc.int32Value : 0;
  }
  return [reply paramDescriptorForKeyword:keyDirectObject];
}

// Dispatches an AppleScript `set` Apple event for boolean property `key` on
// `tab` and returns the Apple event error number (0 on success).
int ExecuteSetBooleanPropertyEvent(TabAppleScript* tab,
                                   NSString* key,
                                   bool value) {
  NSScriptObjectSpecifier* tab_spec = tab.objectSpecifier;
  NSPropertySpecifier* prop_spec = [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:tab_spec.keyClassDescription
                     containerSpecifier:tab_spec
                                    key:key];
  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                               eventID:kAESetData
                                      targetDescriptor:nil
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  [event setParamDescriptor:prop_spec.descriptor forKeyword:keyDirectObject];
  [event setParamDescriptor:[NSAppleEventDescriptor descriptorWithBoolean:value]
                 forKeyword:keyAEData];

  NSAppleEventDescriptor* reply = DispatchAppleEvent(event);
  if (!reply) {
    return -1;
  }
  NSAppleEventDescriptor* err_desc =
      [reply paramDescriptorForKeyword:keyErrorNumber];
  return err_desc ? err_desc.int32Value : 0;
}

// Evaluates `every tab of <window> whose <key> is <value>`.
NSArray<TabAppleScript*>* EvaluateTabsWhosePropertyEquals(
    WindowAppleScript* window,
    NSScriptClassDescription* tab_class_desc,
    NSString* key,
    id value) {
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  NSPropertySpecifier* prop_spec = [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:tab_class_desc
                     containerSpecifier:nil
                                    key:key];
  prop_spec.containerIsObjectBeingTested = YES;
  NSSpecifierTest* test =
      [[NSSpecifierTest alloc] initWithObjectSpecifier:prop_spec
                                    comparisonOperator:NSEqualToComparison
                                            testObject:value];
  NSWhoseSpecifier* whose_spec = [[NSWhoseSpecifier alloc]
      initWithContainerClassDescription:window_spec.keyClassDescription
                     containerSpecifier:window_spec
                                    key:AppleScript::kTabsProperty
                                   test:test];
  return base::apple::ObjCCast<NSArray>(
      whose_spec.objectsByEvaluatingSpecifier);
}

// Verifies `value` is a non-nil boolean `NSNumber` equal to `expected`.
void ExpectBooleanNumber(NSNumber* value, bool expected) {
  ASSERT_TRUE(value);
  EXPECT_EQ(CFBooleanGetTypeID(), CFGetTypeID((__bridge CFTypeRef)value));
  EXPECT_NSEQ(@(expected), value);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, PlayingAudio) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  embedded_test_server()->ServeFilesFromSourceDirectory(
      base::FilePath(FILE_PATH_LITERAL("media/test/data")));
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `playing audio`.
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:'CrTb'];
  ASSERT_TRUE(tab_class_desc);
  EXPECT_EQ(FourCharCode{'CrAu'},
            [tab_class_desc appleEventCodeForKey:@"playingAudio"]);
  EXPECT_NSEQ(@"boolean", [tab_class_desc typeForKey:@"playingAudio"]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:@"playingAudio"]);
  EXPECT_FALSE([tab_class_desc hasWritablePropertyForKey:@"playingAudio"]);

  // An unattached tab has no WebContents and returns nil.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.playingAudio);

  // Add a second tab that will play audio, leaving the first tab silent.
  content::WebContents* audio_contents = chrome::AddSelectedTabWithURL(
      browser(), embedded_test_server()->GetURL("/webaudio_oscillator.html"),
      ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(audio_contents));

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  ASSERT_EQ(2u, window.tabs.count);
  TabAppleScript* silent_tab = window.tabs[0];
  TabAppleScript* audio_tab = window.tabs[1];

  // Neither tab is playing audio initially, and the returned NSNumber is a
  // boolean.
  ExpectBooleanNumber(silent_tab.playingAudio, false);
  ExpectBooleanNumber(audio_tab.playingAudio, false);

  int error_number = -1;
  NSAppleEventDescriptor* get_result =
      ExecuteGetPropertyEvent(audio_tab, @"playingAudio", &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeBoolean}, get_result.descriptorType);
  EXPECT_FALSE(get_result.booleanValue);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"playingAudio", @YES));

  // Start audio playback and verify `playing audio` becomes true.
  AudioStateWaiter waiter(audio_contents);
  EXPECT_EQ("OK", content::EvalJs(audio_contents, "StartOscillator();"));
  waiter.WaitForAudibleState(true);

  ExpectBooleanNumber(silent_tab.playingAudio, false);
  ExpectBooleanNumber(audio_tab.playingAudio, true);
  get_result =
      ExecuteGetPropertyEvent(audio_tab, @"playingAudio", &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeBoolean}, get_result.descriptorType);
  EXPECT_TRUE(get_result.booleanValue);

  // `every tab of window 1 whose playing audio is true` returns only the
  // playing tab.
  NSArray<TabAppleScript*>* playing_audio_tabs =
      EvaluateTabsWhosePropertyEquals(window, tab_class_desc, @"playingAudio",
                                      @YES);
  ASSERT_EQ(1u, playing_audio_tabs.count);
  EXPECT_NSEQ(audio_tab, playing_audio_tabs[0]);

  // `playing audio` is read-only: attempting to set it fails with
  // `errAENotModifiable`.
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(audio_tab, @"playingAudio", false));
  EXPECT_NSEQ(@YES, audio_tab.playingAudio);

  // Muting a playing tab keeps `playing audio` true while `muted` is true.
  audio_contents->SetAudioMuted(true);
  EXPECT_NSEQ(@YES, audio_tab.muted);
  EXPECT_NSEQ(@YES, audio_tab.playingAudio);
  audio_contents->SetAudioMuted(false);
  EXPECT_NSEQ(@NO, audio_tab.muted);

  // Navigate away to stop audio and verify `playing audio` returns to false.
  ASSERT_TRUE(content::NavigateToURL(audio_contents, GURL("about:blank")));
  waiter.WaitForAudibleState(false);

  EXPECT_NSEQ(@NO, audio_tab.playingAudio);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"playingAudio", @YES));

  // Closing the tab invalidates its WebContents weak pointer.
  [audio_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(audio_tab.playingAudio);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Muted) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `muted`.
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:'CrTb'];
  ASSERT_TRUE(tab_class_desc);
  EXPECT_EQ(FourCharCode{'CrMu'},
            [tab_class_desc appleEventCodeForKey:@"muted"]);
  EXPECT_NSEQ(@"boolean", [tab_class_desc typeForKey:@"muted"]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:@"muted"]);
  EXPECT_TRUE([tab_class_desc hasWritablePropertyForKey:@"muted"]);

  // An unattached tab has no WebContents and returns nil; non-boolean writes
  // are safely ignored.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.muted);
  unattached_tab.muted = nil;
  [unattached_tab setValue:NSNull.null forKey:@"muted"];
  EXPECT_FALSE(unattached_tab.muted);

  // Add a second tab so `whose` filtering can distinguish muted vs. unmuted
  // tabs.
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  content::WebContents* second_contents =
      chrome::AddSelectedTabWithURL(browser(), url, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(second_contents));

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  ASSERT_EQ(2u, window.tabs.count);
  TabAppleScript* first_tab = window.tabs[0];
  TabAppleScript* second_tab = window.tabs[1];

  // Both tabs start unmuted, and the returned NSNumber is a boolean.
  ExpectBooleanNumber(first_tab.muted, false);
  ExpectBooleanNumber(second_tab.muted, false);

  int error_number = -1;
  NSAppleEventDescriptor* get_result =
      ExecuteGetPropertyEvent(second_tab, @"muted", &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeBoolean}, get_result.descriptorType);
  EXPECT_FALSE(get_result.booleanValue);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"muted", @YES));

  // Muting via AppleScript `set` updates WebContents with
  // `TabMutedReason::kAppleScript` and is reflected by `get` and `whose`.
  EXPECT_EQ(0, ExecuteSetBooleanPropertyEvent(second_tab, @"muted", true));
  EXPECT_TRUE(second_contents->IsAudioMuted());
  EXPECT_EQ(TabMutedReason::kAppleScript,
            GetTabAudioMutedReason(second_contents));
  ExpectBooleanNumber(first_tab.muted, false);
  ExpectBooleanNumber(second_tab.muted, true);
  get_result = ExecuteGetPropertyEvent(second_tab, @"muted", &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeBoolean}, get_result.descriptorType);
  EXPECT_TRUE(get_result.booleanValue);

  NSArray<TabAppleScript*>* muted_tabs =
      EvaluateTabsWhosePropertyEquals(window, tab_class_desc, @"muted", @YES);
  ASSERT_EQ(1u, muted_tabs.count);
  EXPECT_NSEQ(second_tab, muted_tabs[0]);

  // Navigating to another URL preserves the AppleScript mute state.
  ASSERT_TRUE(content::NavigateToURL(second_contents, url2));
  EXPECT_TRUE(second_contents->IsAudioMuted());
  EXPECT_NSEQ(@YES, second_tab.muted);
  EXPECT_EQ(TabMutedReason::kAppleScript,
            GetTabAudioMutedReason(second_contents));

  // Non-NSNumber / nil writes via KVC are ignored without changing mute state.
  second_tab.muted = nil;
  [second_tab setValue:NSNull.null forKey:@"muted"];
  EXPECT_TRUE(second_contents->IsAudioMuted());
  EXPECT_NSEQ(@YES, second_tab.muted);

  // Unmuting via AppleScript `set` clears the mute state.
  EXPECT_EQ(0, ExecuteSetBooleanPropertyEvent(second_tab, @"muted", false));
  EXPECT_FALSE(second_contents->IsAudioMuted());
  EXPECT_EQ(TabMutedReason::kAppleScript,
            GetTabAudioMutedReason(second_contents));
  EXPECT_NSEQ(@NO, second_tab.muted);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"muted", @YES));

  // Site-level muting (via Chrome's "Mute site" command) is also reflected by
  // `muted`.
  TabStripModel* tab_strip = browser()->tab_strip_model();
  const int second_index = tab_strip->GetIndexOfWebContents(second_contents);
  ASSERT_NE(TabStripModel::kNoTab, second_index);
  tab_strip->ExecuteContextMenuCommand(second_index,
                                       TabStripModel::CommandToggleSiteMuted);
  EXPECT_NSEQ(@YES, second_tab.muted);
  get_result = ExecuteGetPropertyEvent(second_tab, @"muted", &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeBoolean}, get_result.descriptorType);
  EXPECT_TRUE(get_result.booleanValue);

  tab_strip->ExecuteContextMenuCommand(second_index,
                                       TabStripModel::CommandToggleSiteMuted);
  EXPECT_NSEQ(@NO, second_tab.muted);

  // `make new tab with properties {URL:..., muted:true}` applies muting before
  // navigation and persists it across the load.
  {
    NSScriptSuiteRegistry* registry =
        NSScriptSuiteRegistry.sharedScriptSuiteRegistry;
    NSScriptCommandDescription* command_desc =
        [registry commandDescriptionWithAppleEventClass:kAECoreSuite
                                      andAppleEventCode:kAECreateElement];
    NSScriptCommand* command = [command_desc createCommandInstance];
    NSPositionalSpecifier* end_of_window =
        [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                        objectSpecifier:window.objectSpecifier];
    command.arguments = @{
      @"Location" : end_of_window,
      @"ObjectClass" : @(FourCharCode{'CrTb'}),
      @"KeyDictionary" : @{
        @"URL" : base::SysUTF8ToNSString(url2.spec()),
        @"muted" : @YES,
      },
    };

    content::TestNavigationObserver nav_observer(url2);
    nav_observer.StartWatchingNewWebContents();

    id create_result;
    {
      ScopedCurrentScriptCommand scoped_current_command(command);
      create_result = [command executeCommand];
    }
    ASSERT_EQ(0, command.scriptErrorNumber);
    NSScriptObjectSpecifier* new_tab_spec =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(create_result);
    ASSERT_TRUE(new_tab_spec);
    TabAppleScript* new_tab = base::apple::ObjCCast<TabAppleScript>(
        new_tab_spec.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(new_tab);

    ASSERT_TRUE(new_tab.webContents);
    EXPECT_TRUE(new_tab.webContents->IsAudioMuted());
    EXPECT_EQ(TabMutedReason::kAppleScript,
              GetTabAudioMutedReason(new_tab.webContents));

    nav_observer.Wait();
    EXPECT_TRUE(new_tab.webContents->IsAudioMuted());
    ExpectBooleanNumber(new_tab.muted, true);
    EXPECT_EQ(TabMutedReason::kAppleScript,
              GetTabAudioMutedReason(new_tab.webContents));
  }

  // Closing the tab invalidates its WebContents weak pointer.
  [second_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(second_tab.muted);
  second_tab.muted = @YES;
  EXPECT_FALSE(second_tab.muted);
}

}  // namespace

}  // namespace AppleScript
