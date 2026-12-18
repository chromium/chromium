// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"

#import <AppKit/AppKit.h>
#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <memory>
#include <string>
#include <utility>

#import "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/mac/mac_util.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/chrome_browser_application_mac.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "media/mojo/mojom/display_media_information.mojom.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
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

// Dispatches an AppleScript `set` Apple event for property `key` on `tab` with
// `value` and returns the Apple event error number (0 on success).
int ExecuteSetPropertyEvent(TabAppleScript* tab,
                            NSString* key,
                            NSAppleEventDescriptor* value) {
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
  [event setParamDescriptor:value forKeyword:keyAEData];

  NSAppleEventDescriptor* reply = DispatchAppleEvent(event);
  if (!reply) {
    return -1;
  }
  NSAppleEventDescriptor* err_desc =
      [reply paramDescriptorForKeyword:keyErrorNumber];
  return err_desc ? err_desc.int32Value : 0;
}

// Dispatches an AppleScript `set` Apple event for boolean property `key` on
// `tab` and returns the Apple event error number (0 on success).
int ExecuteSetBooleanPropertyEvent(TabAppleScript* tab,
                                   NSString* key,
                                   bool value) {
  return ExecuteSetPropertyEvent(
      tab, key, [NSAppleEventDescriptor descriptorWithBoolean:value]);
}

// Executes `make new tab at <location> with properties <properties>` and
// returns the newly created `TabAppleScript`.
TabAppleScript* ExecuteCreateTabCommand(NSPositionalSpecifier* location,
                                        NSDictionary<NSString*, id>* properties,
                                        int* error_number = nullptr) {
  NSScriptSuiteRegistry* registry =
      NSScriptSuiteRegistry.sharedScriptSuiteRegistry;
  NSScriptCommandDescription* command_desc =
      [registry commandDescriptionWithAppleEventClass:kAECoreSuite
                                    andAppleEventCode:kAECreateElement];
  NSScriptCommand* command = [command_desc createCommandInstance];
  command.arguments = @{
    kLocationArgument : location,
    kObjectClassArgument : @(kTabClassCode),
    kKeyDictionaryArgument : properties,
  };

  id create_result;
  {
    ScopedCurrentScriptCommand scoped_current_command(command);
    create_result = [command executeCommand];
  }
  if (error_number) {
    *error_number = command.scriptErrorNumber;
  }
  if (command.scriptErrorNumber != 0) {
    return nil;
  }
  NSScriptObjectSpecifier* new_tab_spec =
      base::apple::ObjCCast<NSScriptObjectSpecifier>(create_result);
  if (!new_tab_spec) {
    return nil;
  }
  return base::apple::ObjCCast<TabAppleScript>(
      new_tab_spec.objectsByEvaluatingSpecifier);
}

// Dispatches a raw AppleScript `make new tab at end of <window> with
// properties {<property_code>:<value>}` Apple event and returns the Apple event
// error number (0 on success).
int ExecuteCreateTabWithPropertyEvent(WindowAppleScript* window,
                                      FourCharCode property_code,
                                      NSAppleEventDescriptor* value) {
  NSAppleEventDescriptor* location_record =
      [NSAppleEventDescriptor recordDescriptor];
  [location_record setDescriptor:window.objectSpecifier.descriptor
                      forKeyword:keyAEObject];
  [location_record
      setDescriptor:[NSAppleEventDescriptor descriptorWithEnumCode:kAEEnd]
         forKeyword:keyAEPosition];
  NSAppleEventDescriptor* location_desc =
      [location_record coerceToDescriptorType:typeInsertionLoc];

  NSAppleEventDescriptor* properties_record =
      [NSAppleEventDescriptor recordDescriptor];
  [properties_record setDescriptor:value forKeyword:property_code];

  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                               eventID:kAECreateElement
                                      targetDescriptor:nil
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  [event setParamDescriptor:[NSAppleEventDescriptor
                                descriptorWithTypeCode:kTabClassCode]
                 forKeyword:keyAEObjectClass];
  [event setParamDescriptor:location_desc forKeyword:keyAEInsertHere];
  [event setParamDescriptor:properties_record forKeyword:keyAEPropData];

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

// Verifies the SDEF metadata for a read-only boolean property on `tab`.
void ExpectReadOnlyBooleanPropertyMetadata(
    NSScriptClassDescription* tab_class_desc,
    NSString* key,
    FourCharCode expected_code) {
  EXPECT_EQ(expected_code, [tab_class_desc appleEventCodeForKey:key]);
  EXPECT_NSEQ(@"boolean", [tab_class_desc typeForKey:key]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:key]);
  EXPECT_FALSE([tab_class_desc hasWritablePropertyForKey:key]);
}

// Verifies that an AppleScript `get` event for `key` on `tab` succeeds and
// returns a `typeBoolean` descriptor equal to `expected`.
void ExpectGetBooleanPropertyEvent(TabAppleScript* tab,
                                   NSString* key,
                                   bool expected) {
  int error_number = -1;
  NSAppleEventDescriptor* get_result =
      ExecuteGetPropertyEvent(tab, key, &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeBoolean}, get_result.descriptorType);
  EXPECT_EQ(expected, static_cast<bool>(get_result.booleanValue));
}

// Verifies that an AppleScript `get` event for `key` on `tab` succeeds and
// returns a `typeSInt32` descriptor equal to `expected`.
void ExpectGetIntegerPropertyEvent(TabAppleScript* tab,
                                   NSString* key,
                                   int32_t expected) {
  int error_number = -1;
  NSAppleEventDescriptor* get_result =
      ExecuteGetPropertyEvent(tab, key, &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeSInt32}, get_result.descriptorType);
  EXPECT_EQ(expected, get_result.int32Value);
}

// Verifies that an AppleScript `get` event for `window` on `tab` succeeds and
// returns an object specifier resolving to `expected_window`.
void ExpectGetWindowPropertyEvent(TabAppleScript* tab,
                                  WindowAppleScript* expected_window) {
  int error_number = -1;
  NSAppleEventDescriptor* get_result =
      ExecuteGetPropertyEvent(tab, @"window", &error_number);
  EXPECT_EQ(0, error_number);
  ASSERT_TRUE(get_result);
  EXPECT_EQ(DescType{typeObjectSpecifier}, get_result.descriptorType);
  NSScriptObjectSpecifier* resolved_spec =
      [NSScriptObjectSpecifier objectSpecifierWithDescriptor:get_result];
  ASSERT_TRUE(resolved_spec);
  WindowAppleScript* resolved_window = base::apple::ObjCCast<WindowAppleScript>(
      resolved_spec.objectsByEvaluatingSpecifier);
  EXPECT_NSEQ(expected_window, resolved_window);
}

// Registers and starts a media stream with `MediaStreamCaptureIndicator` for
// `web_contents`, returning the `MediaStreamUI` handle that stops the stream
// when destroyed.
std::unique_ptr<content::MediaStreamUI> StartMediaStream(
    content::WebContents* web_contents,
    const blink::mojom::StreamDevices& devices) {
  std::unique_ptr<content::MediaStreamUI> ui =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator()
          ->RegisterMediaStream(web_contents, devices);
  ui->OnStarted(base::DoNothing(), content::MediaStreamUI::SourceCallback(),
                /*label=*/std::string(), /*screen_capture_ids=*/{},
                content::MediaStreamUI::StateChangeCallback());
  return ui;
}

blink::MediaStreamDevice CreateDisplayMediaDevice(
    blink::mojom::MediaStreamType type,
    media::mojom::DisplayCaptureSurfaceType surface) {
  blink::MediaStreamDevice device(type, "fake_id", "fake_device");
  device.display_media_info = media::mojom::DisplayMediaInformation::New(
      surface, /*logical_surface=*/true, media::mojom::CursorCaptureType::NEVER,
      /*capture_handle=*/nullptr, /*initial_zoom_level=*/100);
  return device;
}
IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Loading) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  net::test_server::ControllableHttpResponse response(embedded_test_server(),
                                                      "/slow");
  ASSERT_TRUE(embedded_test_server()->Start());

  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  ExpectReadOnlyBooleanPropertyMetadata(tab_class_desc, @"loading", 'ldng');

  // An unattached tab has no WebContents and returns NO.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.loading);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  TabAppleScript* tab = window.activeTab;
  ASSERT_TRUE(tab);

  EXPECT_FALSE(tab.loading);
  ExpectGetBooleanPropertyEvent(tab, @"loading", false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"loading", @YES));
  EXPECT_NSEQ(@[ tab ], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                        @"loading", @NO));

  // Start a navigation whose response is held open so `loading` reports true.
  const GURL slow_url = embedded_test_server()->GetURL("/slow");
  web_contents->GetController().LoadURL(
      slow_url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  response.WaitForRequest();

  EXPECT_TRUE(tab.loading);
  ExpectGetBooleanPropertyEvent(tab, @"loading", true);
  EXPECT_NSEQ(@[ tab ], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                        @"loading", @YES));
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"loading", @NO));
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(tab, @"loading", false));

  // Complete the response and verify `loading` returns to false.
  response.Send(net::HTTP_OK, "text/html", "<html><body>done</body></html>");
  response.Done();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  EXPECT_FALSE(tab.loading);
  ExpectGetBooleanPropertyEvent(tab, @"loading", false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"loading", @YES));

  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(tab, @"loading", true));
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, PlayingAudio) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  embedded_test_server()->ServeFilesFromSourceDirectory(
      base::FilePath(FILE_PATH_LITERAL("media/test/data")));
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `playing audio`.
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  ExpectReadOnlyBooleanPropertyMetadata(tab_class_desc, @"playingAudio",
                                        'CrAu');

  // An unattached tab has no WebContents and returns NO.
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

  // Neither tab is playing audio initially.
  EXPECT_FALSE(silent_tab.playingAudio);
  EXPECT_FALSE(audio_tab.playingAudio);

  ExpectGetBooleanPropertyEvent(audio_tab, @"playingAudio", false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"playingAudio", @YES));

  // Start audio playback and verify `playing audio` becomes true.
  AudioStateWaiter waiter(audio_contents);
  EXPECT_EQ("OK", content::EvalJs(audio_contents, "StartOscillator();"));
  waiter.WaitForAudibleState(true);

  EXPECT_FALSE(silent_tab.playingAudio);
  EXPECT_TRUE(audio_tab.playingAudio);
  ExpectGetBooleanPropertyEvent(audio_tab, @"playingAudio", true);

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
  EXPECT_TRUE(audio_tab.playingAudio);

  // Muting a playing tab keeps `playing audio` true while `muted` is true.
  audio_contents->SetAudioMuted(true);
  EXPECT_TRUE(audio_tab.muted);
  EXPECT_TRUE(audio_tab.playingAudio);
  audio_contents->SetAudioMuted(false);
  EXPECT_FALSE(audio_tab.muted);

  // Navigate away to stop audio and verify `playing audio` returns to false.
  ASSERT_TRUE(content::NavigateToURL(audio_contents, GURL("about:blank")));
  waiter.WaitForAudibleState(false);

  EXPECT_FALSE(audio_tab.playingAudio);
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
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  EXPECT_EQ(FourCharCode{'CrMu'},
            [tab_class_desc appleEventCodeForKey:kMutedProperty]);
  EXPECT_NSEQ(@"boolean", [tab_class_desc typeForKey:kMutedProperty]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:kMutedProperty]);
  EXPECT_TRUE([tab_class_desc hasWritablePropertyForKey:kMutedProperty]);

  // An unattached tab has no WebContents and returns NO.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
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

  // Both tabs start unmuted.
  EXPECT_FALSE(first_tab.muted);
  EXPECT_FALSE(second_tab.muted);

  ExpectGetBooleanPropertyEvent(second_tab, kMutedProperty, false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   kMutedProperty, @YES));

  // Muting via AppleScript `set` updates WebContents with
  // `TabMutedReason::kAppleScript` and is reflected by `get` and `whose`.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(second_tab, kMutedProperty, true));
  EXPECT_TRUE(second_contents->IsAudioMuted());
  EXPECT_EQ(TabMutedReason::kAppleScript,
            GetTabAudioMutedReason(second_contents));
  EXPECT_FALSE(first_tab.muted);
  EXPECT_TRUE(second_tab.muted);
  ExpectGetBooleanPropertyEvent(second_tab, kMutedProperty, true);

  NSArray<TabAppleScript*>* muted_tabs = EvaluateTabsWhosePropertyEquals(
      window, tab_class_desc, kMutedProperty, @YES);
  ASSERT_EQ(1u, muted_tabs.count);
  EXPECT_NSEQ(second_tab, muted_tabs[0]);

  // Navigating to another URL preserves the AppleScript mute state.
  ASSERT_TRUE(content::NavigateToURL(second_contents, url2));
  EXPECT_TRUE(second_contents->IsAudioMuted());
  EXPECT_TRUE(second_tab.muted);
  EXPECT_EQ(TabMutedReason::kAppleScript,
            GetTabAudioMutedReason(second_contents));

  // Non-boolean (`missing value`) AppleScript writes and `make new tab`
  // properties fail coercion without changing mute state or creating a tab.
  EXPECT_EQ(errAECoercionFail,
            ExecuteSetPropertyEvent(
                second_tab, kMutedProperty,
                [NSAppleEventDescriptor descriptorWithTypeCode:cMissingValue]));
  EXPECT_TRUE(second_contents->IsAudioMuted());
  EXPECT_TRUE(second_tab.muted);
  EXPECT_EQ(errAECoercionFail,
            ExecuteCreateTabWithPropertyEvent(
                window, 'CrMu',
                [NSAppleEventDescriptor descriptorWithTypeCode:cMissingValue]));
  EXPECT_EQ(2, browser()->tab_strip_model()->count());

  // Unmuting via AppleScript `set` clears the mute state.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(second_tab, kMutedProperty, false));
  EXPECT_FALSE(second_contents->IsAudioMuted());
  EXPECT_EQ(TabMutedReason::kAppleScript,
            GetTabAudioMutedReason(second_contents));
  EXPECT_FALSE(second_tab.muted);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   kMutedProperty, @YES));

  // Site-level muting (via Chrome's "Mute site" command) is also reflected by
  // `muted`.
  TabStripModel* tab_strip = browser()->tab_strip_model();
  const int second_index = tab_strip->GetIndexOfWebContents(second_contents);
  ASSERT_NE(TabStripModel::kNoTab, second_index);
  tabs::TabInterface* second_tab_interface =
      tab_strip->GetTabAtIndex(second_index);
  tab_strip->ExecuteContextMenuCommand(second_tab_interface,
                                       TabStripModel::CommandToggleSiteMuted);
  EXPECT_TRUE(second_tab.muted);
  ExpectGetBooleanPropertyEvent(second_tab, kMutedProperty, true);

  tab_strip->ExecuteContextMenuCommand(second_tab_interface,
                                       TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(second_tab.muted);

  // `make new tab with properties {URL:..., muted:true}` applies muting before
  // navigation and persists it across the load.
  {
    NSPositionalSpecifier* end_of_window =
        [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                        objectSpecifier:window.objectSpecifier];
    content::TestNavigationObserver nav_observer(url2);
    nav_observer.StartWatchingNewWebContents();

    int create_error = -1;
    TabAppleScript* new_tab = ExecuteCreateTabCommand(
        end_of_window, @{
          kURLProperty : base::SysUTF8ToNSString(url2.spec()),
          kMutedProperty : @YES,
        },
        &create_error);
    ASSERT_EQ(0, create_error);
    ASSERT_TRUE(new_tab);

    ASSERT_TRUE(new_tab.webContents);
    EXPECT_TRUE(new_tab.webContents->IsAudioMuted());
    EXPECT_EQ(TabMutedReason::kAppleScript,
              GetTabAudioMutedReason(new_tab.webContents));

    nav_observer.Wait();
    EXPECT_TRUE(new_tab.webContents->IsAudioMuted());
    EXPECT_TRUE(new_tab.muted);
    EXPECT_EQ(TabMutedReason::kAppleScript,
              GetTabAudioMutedReason(new_tab.webContents));
  }

  // Closing the tab invalidates its WebContents weak pointer.
  [second_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(second_tab.muted);
  second_tab.muted = YES;
  EXPECT_FALSE(second_tab.muted);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Pinned) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `pinned`.
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  EXPECT_EQ(FourCharCode{'CrPn'},
            [tab_class_desc appleEventCodeForKey:kPinnedProperty]);
  EXPECT_NSEQ(@"boolean", [tab_class_desc typeForKey:kPinnedProperty]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:kPinnedProperty]);
  EXPECT_TRUE([tab_class_desc hasWritablePropertyForKey:kPinnedProperty]);

  // An unattached tab has no WebContents and returns NO; boolean writes update
  // `pendingPinned`.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.pinned);
  EXPECT_FALSE(unattached_tab.pendingPinned);
  unattached_tab.pinned = YES;
  EXPECT_FALSE(unattached_tab.pinned);
  EXPECT_TRUE(unattached_tab.pendingPinned);
  unattached_tab.pinned = NO;
  EXPECT_FALSE(unattached_tab.pinned);
  EXPECT_FALSE(unattached_tab.pendingPinned);

  // Add two more tabs so pinning/unpinning movement and `whose` filtering can
  // be verified across three tabs.
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  content::WebContents* second_contents =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(second_contents));
  content::WebContents* third_contents =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(third_contents));

  TabStripModel* tab_strip = browser()->GetTabStripModel();
  ASSERT_EQ(3, tab_strip->count());

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  ASSERT_EQ(3u, window.tabs.count);
  TabAppleScript* first_tab = window.tabs[0];
  TabAppleScript* second_tab = window.tabs[1];
  TabAppleScript* third_tab = window.tabs[2];

  // All tabs start unpinned.
  EXPECT_FALSE(first_tab.pinned);
  EXPECT_FALSE(second_tab.pinned);
  EXPECT_FALSE(third_tab.pinned);

  ExpectGetBooleanPropertyEvent(third_tab, kPinnedProperty, false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   kPinnedProperty, @YES));

  // Pinning the third tab via AppleScript `set` pins it and moves it to the
  // front of the tab strip.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(third_tab, kPinnedProperty, true));
  EXPECT_EQ(0, tab_strip->GetIndexOfWebContents(third_contents));
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_FALSE(tab_strip->IsTabPinned(1));
  EXPECT_FALSE(tab_strip->IsTabPinned(2));
  EXPECT_TRUE(third_tab.pinned);
  EXPECT_FALSE(first_tab.pinned);
  EXPECT_FALSE(second_tab.pinned);

  ExpectGetBooleanPropertyEvent(third_tab, kPinnedProperty, true);

  NSArray<TabAppleScript*>* pinned_tabs = EvaluateTabsWhosePropertyEquals(
      window, tab_class_desc, kPinnedProperty, @YES);
  ASSERT_EQ(1u, pinned_tabs.count);
  EXPECT_NSEQ(third_tab, pinned_tabs[0]);
  NSArray<TabAppleScript*>* unpinned_tabs = EvaluateTabsWhosePropertyEquals(
      window, tab_class_desc, kPinnedProperty, @NO);
  ASSERT_EQ(2u, unpinned_tabs.count);
  EXPECT_NSEQ(first_tab, unpinned_tabs[0]);
  EXPECT_NSEQ(second_tab, unpinned_tabs[1]);

  // Pinning a second tab places it after the existing pinned tab.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(second_tab, kPinnedProperty, true));
  EXPECT_EQ(0, tab_strip->GetIndexOfWebContents(third_contents));
  EXPECT_EQ(1, tab_strip->GetIndexOfWebContents(second_contents));
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_TRUE(tab_strip->IsTabPinned(1));
  EXPECT_FALSE(tab_strip->IsTabPinned(2));
  pinned_tabs = EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                kPinnedProperty, @YES);
  ASSERT_EQ(2u, pinned_tabs.count);
  EXPECT_NSEQ(third_tab, pinned_tabs[0]);
  EXPECT_NSEQ(second_tab, pinned_tabs[1]);

  // Setting `pinned` to its current state is a no-op and preserves tab order.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(third_tab, kPinnedProperty, true));
  EXPECT_EQ(0, tab_strip->GetIndexOfWebContents(third_contents));
  EXPECT_EQ(1, tab_strip->GetIndexOfWebContents(second_contents));

  // Navigating to another URL preserves the pinned state.
  ASSERT_TRUE(content::NavigateToURL(third_contents, url3));
  EXPECT_TRUE(
      tab_strip->IsTabPinned(tab_strip->GetIndexOfWebContents(third_contents)));
  EXPECT_TRUE(third_tab.pinned);

  // Non-boolean (`missing value`) AppleScript writes and `make new tab`
  // properties fail coercion without changing state or creating a tab.
  EXPECT_EQ(errAECoercionFail,
            ExecuteSetPropertyEvent(
                third_tab, kPinnedProperty,
                [NSAppleEventDescriptor descriptorWithTypeCode:cMissingValue]));
  EXPECT_TRUE(third_tab.pinned);
  EXPECT_EQ(errAECoercionFail,
            ExecuteCreateTabWithPropertyEvent(
                window, 'CrPn',
                [NSAppleEventDescriptor descriptorWithTypeCode:cMissingValue]));
  EXPECT_EQ(3, tab_strip->count());

  // Unpinning via AppleScript `set` moves the tab out of the pinned section.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(third_tab, kPinnedProperty, false));
  EXPECT_EQ(0, tab_strip->GetIndexOfWebContents(second_contents));
  EXPECT_EQ(1, tab_strip->GetIndexOfWebContents(third_contents));
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_FALSE(tab_strip->IsTabPinned(1));
  EXPECT_FALSE(third_tab.pinned);
  ExpectGetBooleanPropertyEvent(third_tab, kPinnedProperty, false);

  // Unpinning an already-unpinned tab is a no-op.
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(third_tab, kPinnedProperty, false));
  EXPECT_FALSE(
      tab_strip->IsTabPinned(tab_strip->GetIndexOfWebContents(third_contents)));

  // Pinning a tab in a tab group removes it from the group and pins it.
  const int third_index = tab_strip->GetIndexOfWebContents(third_contents);
  const tab_groups::TabGroupId group = tab_strip->AddToNewGroup({third_index});
  ASSERT_EQ(group, tab_strip->GetTabGroupForTab(
                       tab_strip->GetIndexOfWebContents(third_contents)));
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(third_tab, kPinnedProperty, true));
  const int pinned_third_index =
      tab_strip->GetIndexOfWebContents(third_contents);
  EXPECT_TRUE(tab_strip->IsTabPinned(pinned_third_index));
  EXPECT_FALSE(tab_strip->GetTabGroupForTab(pinned_third_index).has_value());
  EXPECT_TRUE(third_tab.pinned);

  // Direct `TabStripModel::SetTabPinned` updates are reflected by AppleScript.
  tab_strip->SetTabPinned(pinned_third_index, false);
  EXPECT_FALSE(third_tab.pinned);
  tab_strip->SetTabPinned(tab_strip->GetIndexOfWebContents(second_contents),
                          false);
  EXPECT_FALSE(second_tab.pinned);

  // Deferred `_tempPinned` is also applied if `setWebContents:` is called
  // directly without going through `WindowAppleScript`.
  TabAppleScript* deferred_tab = [[TabAppleScript alloc] init];
  deferred_tab.pinned = YES;
  ASSERT_TRUE(deferred_tab.pendingPinned);
  [deferred_tab setWebContents:second_contents];
  EXPECT_FALSE(deferred_tab.pendingPinned);
  EXPECT_TRUE(tab_strip->IsTabPinned(
      tab_strip->GetIndexOfWebContents(second_contents)));
  EXPECT_TRUE(deferred_tab.pinned);

  // Closing the tab invalidates its WebContents weak pointer.
  [third_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(third_tab.pinned);
  third_tab.pinned = YES;
  EXPECT_FALSE(third_tab.pinned);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, PinnedMakeNewTab) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  // Start with one pinned tab and one unpinned tab: [P0, U0].
  content::WebContents* unpinned_contents =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(unpinned_contents));
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tab_strip->SetTabPinned(0, true);
  ASSERT_EQ(2, tab_strip->count());
  ASSERT_TRUE(tab_strip->IsTabPinned(0));
  ASSERT_FALSE(tab_strip->IsTabPinned(1));

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];

  // `make new tab at end of window with properties {URL:..., pinned:true}`
  // creates a pinned tab at the end of the pinned section: [P0, P_new, U0].
  {
    NSPositionalSpecifier* end_of_window =
        [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                        objectSpecifier:window.objectSpecifier];
    content::TestNavigationObserver nav_observer(url2);
    nav_observer.StartWatchingNewWebContents();

    int error_number = -1;
    TabAppleScript* new_tab = ExecuteCreateTabCommand(
        end_of_window, @{
          kURLProperty : base::SysUTF8ToNSString(url2.spec()),
          kPinnedProperty : @YES,
        },
        &error_number);
    ASSERT_EQ(0, error_number);
    ASSERT_TRUE(new_tab);
    ASSERT_TRUE(new_tab.webContents);
    EXPECT_EQ(1, tab_strip->GetIndexOfWebContents(new_tab.webContents));
    EXPECT_TRUE(tab_strip->IsTabPinned(1));
    EXPECT_TRUE(new_tab.pinned);

    nav_observer.Wait();
    EXPECT_EQ(1, tab_strip->GetIndexOfWebContents(new_tab.webContents));
    EXPECT_TRUE(tab_strip->IsTabPinned(1));
    EXPECT_TRUE(new_tab.pinned);
  }

  // `make new tab at beginning of tabs with properties {URL:..., pinned:true}`
  // inserts at index 0 before existing pinned tabs: [P_first, P0, P_new, U0].
  {
    NSScriptObjectSpecifier* tabs_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:window.objectSpecifier
                                              .keyClassDescription
                       containerSpecifier:window.objectSpecifier
                                      key:AppleScript::kTabsProperty];
    NSPositionalSpecifier* start_of_tabs =
        [[NSPositionalSpecifier alloc] initWithPosition:NSPositionBeginning
                                        objectSpecifier:tabs_spec];
    content::TestNavigationObserver nav_observer(url3);
    nav_observer.StartWatchingNewWebContents();

    int error_number = -1;
    TabAppleScript* new_tab = ExecuteCreateTabCommand(
        start_of_tabs, @{
          kURLProperty : base::SysUTF8ToNSString(url3.spec()),
          kPinnedProperty : @YES,
        },
        &error_number);
    ASSERT_EQ(0, error_number);
    ASSERT_TRUE(new_tab);
    ASSERT_TRUE(new_tab.webContents);
    EXPECT_EQ(0, tab_strip->GetIndexOfWebContents(new_tab.webContents));
    EXPECT_TRUE(tab_strip->IsTabPinned(0));
    EXPECT_TRUE(new_tab.pinned);

    nav_observer.Wait();
    EXPECT_EQ(0, tab_strip->GetIndexOfWebContents(new_tab.webContents));
    EXPECT_TRUE(tab_strip->IsTabPinned(0));
    EXPECT_TRUE(new_tab.pinned);
  }

  // `make new tab at end of window with properties {URL:..., pinned:false}`
  // creates an unpinned tab at the end of the tab strip.
  {
    NSPositionalSpecifier* end_of_window =
        [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                        objectSpecifier:window.objectSpecifier];
    content::TestNavigationObserver nav_observer(url1);
    nav_observer.StartWatchingNewWebContents();

    int error_number = -1;
    TabAppleScript* new_tab = ExecuteCreateTabCommand(
        end_of_window, @{
          kURLProperty : base::SysUTF8ToNSString(url1.spec()),
          kPinnedProperty : @NO,
        },
        &error_number);
    ASSERT_EQ(0, error_number);
    ASSERT_TRUE(new_tab);
    ASSERT_TRUE(new_tab.webContents);
    EXPECT_EQ(4, tab_strip->GetIndexOfWebContents(new_tab.webContents));
    EXPECT_FALSE(tab_strip->IsTabPinned(4));
    EXPECT_FALSE(new_tab.pinned);

    nav_observer.Wait();
    EXPECT_FALSE(tab_strip->IsTabPinned(4));
    EXPECT_FALSE(new_tab.pinned);
  }
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, PinnedIgnoredWhenDisallowed) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  // Non-normal windows (such as popups) report `pinned` as false and ignore
  // attempts to pin their tab.
  BrowserWindowInterface* popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());
  ASSERT_TRUE(popup_browser);
  WindowAppleScript* popup_window =
      [[WindowAppleScript alloc] initWithBrowser:popup_browser];
  ASSERT_EQ(1u, popup_window.tabs.count);
  TabAppleScript* popup_tab = popup_window.tabs[0];
  EXPECT_FALSE(popup_tab.pinned);
  EXPECT_EQ(0,
            ExecuteSetBooleanPropertyEvent(popup_tab, kPinnedProperty, true));
  EXPECT_FALSE(popup_browser->GetTabStripModel()->IsTabPinned(0));
  EXPECT_FALSE(popup_tab.pinned);
  CloseBrowserSynchronously(popup_browser);

  // Mutations (both `set pinned` and `make new tab`) are ignored while any
  // tab strip in the same profile is not editable (for example, during a tab
  // drag session). First verify the cross-window guard by disabling editing on
  // a second window in the same profile.
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  ASSERT_EQ(1u, window.tabs.count);
  TabAppleScript* tab = window.tabs[0];
  NSPositionalSpecifier* end_of_window =
      [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                      objectSpecifier:window.objectSpecifier];

  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(other_browser);
  BrowserWindow::FromBrowser(other_browser)->DisableTabStripEditingForTesting();
  EXPECT_EQ(0, ExecuteSetBooleanPropertyEvent(tab, kPinnedProperty, true));
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabPinned(0));
  EXPECT_FALSE(tab.pinned);
  EXPECT_FALSE(ExecuteCreateTabCommand(
      end_of_window,
      @{kPinnedProperty : @YES}));
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  CloseBrowserSynchronously(other_browser);

  // Also verify disabling editing directly on the target window blocks both
  // pinning and pinned tab creation.
  BrowserWindow::FromBrowser(browser())->DisableTabStripEditingForTesting();
  EXPECT_EQ(0, ExecuteSetBooleanPropertyEvent(tab, kPinnedProperty, true));
  EXPECT_FALSE(browser()->GetTabStripModel()->IsTabPinned(0));
  EXPECT_FALSE(tab.pinned);
  EXPECT_FALSE(ExecuteCreateTabCommand(
      end_of_window,
      @{kPinnedProperty : @YES}));
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, SharingAudioAndVideo) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  ExpectReadOnlyBooleanPropertyMetadata(tab_class_desc, @"sharingAudio",
                                        'CrSA');
  ExpectReadOnlyBooleanPropertyMetadata(tab_class_desc, @"sharingVideo",
                                        'CrSV');

  // An unattached tab has no WebContents and returns NO.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.sharingAudio);
  EXPECT_FALSE(unattached_tab.sharingVideo);

  // Add a second tab so `whose` queries distinguish sharing vs. idle tabs.
  content::WebContents* second_contents = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(second_contents));

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  ASSERT_EQ(2u, window.tabs.count);
  TabAppleScript* first_tab = window.tabs[0];
  TabAppleScript* second_tab = window.tabs[1];

  // Neither tab is sharing audio or video initially.
  EXPECT_FALSE(first_tab.sharingAudio);
  EXPECT_FALSE(first_tab.sharingVideo);
  EXPECT_FALSE(second_tab.sharingAudio);
  EXPECT_FALSE(second_tab.sharingVideo);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingAudio", false);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingVideo", false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingAudio", @YES));
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingVideo", @YES));

  // Read-only: attempting to set either property fails with
  // `errAENotModifiable`.
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(second_tab, @"sharingAudio", true));
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(second_tab, @"sharingVideo", true));

  // Start microphone capture on the second tab.
  blink::mojom::StreamDevices audio_devices;
  audio_devices.audio_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "fake_mic",
      "Fake Mic");
  std::unique_ptr<content::MediaStreamUI> audio_ui =
      StartMediaStream(second_contents, audio_devices);

  EXPECT_FALSE(first_tab.sharingAudio);
  EXPECT_TRUE(second_tab.sharingAudio);
  EXPECT_FALSE(second_tab.sharingVideo);
  EXPECT_FALSE(second_tab.sharingScreen);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingAudio", true);
  EXPECT_NSEQ(@[ second_tab ],
              EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                              @"sharingAudio", @YES));
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingVideo", @YES));
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(second_tab, @"sharingAudio", false));
  EXPECT_TRUE(second_tab.sharingAudio);

  // Start camera capture simultaneously on the second tab.
  blink::mojom::StreamDevices video_devices;
  video_devices.video_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE, "fake_cam",
      "Fake Camera");
  std::unique_ptr<content::MediaStreamUI> video_ui =
      StartMediaStream(second_contents, video_devices);

  EXPECT_FALSE(first_tab.sharingVideo);
  EXPECT_TRUE(second_tab.sharingAudio);
  EXPECT_TRUE(second_tab.sharingVideo);
  EXPECT_FALSE(second_tab.sharingScreen);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingVideo", true);
  EXPECT_NSEQ(@[ second_tab ],
              EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                              @"sharingVideo", @YES));
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(second_tab, @"sharingVideo", false));
  EXPECT_TRUE(second_tab.sharingVideo);

  // Stopping microphone capture leaves camera capture active.
  audio_ui.reset();
  EXPECT_FALSE(second_tab.sharingAudio);
  EXPECT_TRUE(second_tab.sharingVideo);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingAudio", @YES));
  EXPECT_NSEQ(@[ second_tab ],
              EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                              @"sharingVideo", @YES));

  // Stopping camera capture clears `sharing video`.
  video_ui.reset();
  EXPECT_FALSE(second_tab.sharingVideo);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingVideo", @YES));

  // Closing the tab invalidates its WebContents weak pointer.
  [second_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(second_tab.sharingAudio);
  EXPECT_FALSE(second_tab.sharingVideo);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, SharingScreen) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  ExpectReadOnlyBooleanPropertyMetadata(tab_class_desc, @"sharingScreen",
                                        'CrSS');

  // An unattached tab has no WebContents and returns NO.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.sharingScreen);

  content::WebContents* first_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::WebContents* second_contents = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(second_contents));

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  ASSERT_EQ(2u, window.tabs.count);
  TabAppleScript* first_tab = window.tabs[0];
  TabAppleScript* second_tab = window.tabs[1];

  // Neither tab is sharing a screen initially.
  EXPECT_FALSE(first_tab.sharingScreen);
  EXPECT_FALSE(second_tab.sharingScreen);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingScreen", false);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingScreen", @YES));
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetBooleanPropertyEvent(second_tab, @"sharingScreen", true));

  // Display capture (including system/display audio) sets `sharing screen`
  // without setting `sharing audio` (microphone) or `sharing video` (camera).
  blink::mojom::StreamDevices display_devices;
  display_devices.video_device = CreateDisplayMediaDevice(
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE,
      media::mojom::DisplayCaptureSurfaceType::MONITOR);
  display_devices.audio_device = CreateDisplayMediaDevice(
      blink::mojom::MediaStreamType::DISPLAY_AUDIO_CAPTURE,
      media::mojom::DisplayCaptureSurfaceType::MONITOR);
  std::unique_ptr<content::MediaStreamUI> display_ui =
      StartMediaStream(second_contents, display_devices);

  EXPECT_FALSE(first_tab.sharingScreen);
  EXPECT_TRUE(second_tab.sharingScreen);
  EXPECT_FALSE(second_tab.sharingAudio);
  EXPECT_FALSE(second_tab.sharingVideo);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingScreen", true);
  EXPECT_NSEQ(@[ second_tab ],
              EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                              @"sharingScreen", @YES));
  EXPECT_EQ(errAENotModifiable, ExecuteSetBooleanPropertyEvent(
                                    second_tab, @"sharingScreen", false));
  EXPECT_TRUE(second_tab.sharingScreen);

  // Overlapping window capture keeps `sharing screen` true after display
  // capture stops, until window capture also stops.
  blink::mojom::StreamDevices window_devices;
  window_devices.video_device = CreateDisplayMediaDevice(
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE,
      media::mojom::DisplayCaptureSurfaceType::WINDOW);
  std::unique_ptr<content::MediaStreamUI> window_ui =
      StartMediaStream(second_contents, window_devices);

  display_ui.reset();
  EXPECT_TRUE(second_tab.sharingScreen);
  window_ui.reset();
  EXPECT_FALSE(second_tab.sharingScreen);
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                                   @"sharingScreen", @YES));

  // Capturing a browser tab sets `sharing screen` on the capturing tab, while
  // passive mirroring (`IsBeingMirrored`) of the captured tab does not set
  // `sharing screen` on that tab.
  blink::mojom::StreamDevices tab_capture_devices;
  tab_capture_devices.video_device = CreateDisplayMediaDevice(
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE,
      media::mojom::DisplayCaptureSurfaceType::BROWSER);
  std::unique_ptr<content::MediaStreamUI> tab_capture_ui =
      StartMediaStream(second_contents, tab_capture_devices);

  blink::mojom::StreamDevices mirror_devices;
  mirror_devices.video_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::GUM_TAB_VIDEO_CAPTURE, "fake_tab",
      "Fake Tab");
  std::unique_ptr<content::MediaStreamUI> mirror_ui =
      StartMediaStream(first_contents, mirror_devices);

  EXPECT_FALSE(first_tab.sharingScreen);
  EXPECT_TRUE(second_tab.sharingScreen);
  ExpectGetBooleanPropertyEvent(second_tab, @"sharingScreen", true);
  EXPECT_NSEQ(@[ second_tab ],
              EvaluateTabsWhosePropertyEquals(window, tab_class_desc,
                                              @"sharingScreen", @YES));

  // Compound `whose sharing audio is true or sharing video is true or
  // sharing screen is true` matches only the actively sharing tab.
  auto make_property_true_test = [&](NSString* key) {
    NSPropertySpecifier* prop_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab_class_desc
                       containerSpecifier:nil
                                      key:key];
    prop_spec.containerIsObjectBeingTested = YES;
    return [[NSSpecifierTest alloc] initWithObjectSpecifier:prop_spec
                                         comparisonOperator:NSEqualToComparison
                                                 testObject:@YES];
  };
  NSLogicalTest* any_sharing_test =
      [[NSLogicalTest alloc] initOrTestWithTests:@[
        make_property_true_test(@"sharingAudio"),
        make_property_true_test(@"sharingVideo"),
        make_property_true_test(@"sharingScreen"),
      ]];
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  NSWhoseSpecifier* whose_spec = [[NSWhoseSpecifier alloc]
      initWithContainerClassDescription:window_spec.keyClassDescription
                     containerSpecifier:window_spec
                                    key:AppleScript::kTabsProperty
                                   test:any_sharing_test];
  EXPECT_NSEQ(@[ second_tab ], whose_spec.objectsByEvaluatingSpecifier);

  tab_capture_ui.reset();
  mirror_ui.reset();
  EXPECT_FALSE(second_tab.sharingScreen);
  EXPECT_NSEQ(@[], whose_spec.objectsByEvaluatingSpecifier);

  // Closing the tab invalidates its WebContents weak pointer.
  [second_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(second_tab.sharingScreen);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Index) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  // Verify the SDEF metadata for `index`.
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  EXPECT_EQ(FourCharCode{pIndex},
            [tab_class_desc appleEventCodeForKey:@"index"]);
  EXPECT_NSEQ(@"integer", [tab_class_desc typeForKey:@"index"]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:@"index"]);
  EXPECT_FALSE([tab_class_desc hasWritablePropertyForKey:@"index"]);

  // An unattached tab has no WebContents and returns nil.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.index);

  // Add two more tabs so there are three tabs in the window.
  content::WebContents* first_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* second_contents = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(second_contents));
  content::WebContents* third_contents = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(third_contents));

  // A tab constructed directly from WebContents (without `setContainer:`)
  // still resolves its 1-based index.
  TabAppleScript* direct_tab =
      [[TabAppleScript alloc] initWithWebContents:first_contents];
  EXPECT_NSEQ(@1, direct_tab.index);

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  WindowAppleScript* window = windows[0];
  ASSERT_EQ(3u, window.tabs.count);
  TabAppleScript* first_tab = window.tabs[0];
  TabAppleScript* second_tab = window.tabs[1];
  TabAppleScript* third_tab = window.tabs[2];

  // Verify 1-based indices via ObjC property and raw AppleScript `get` events.
  EXPECT_NSEQ(@1, first_tab.index);
  EXPECT_NSEQ(@2, second_tab.index);
  EXPECT_NSEQ(@3, third_tab.index);
  ExpectGetIntegerPropertyEvent(first_tab, @"index", 1);
  ExpectGetIntegerPropertyEvent(second_tab, @"index", 2);
  ExpectGetIntegerPropertyEvent(third_tab, @"index", 3);
  EXPECT_NSEQ(window.activeTabIndex, third_tab.index);

  // Read-only: attempting to set `index` fails with `errAENotModifiable`.
  EXPECT_EQ(
      errAENotModifiable,
      ExecuteSetPropertyEvent(second_tab, @"index",
                              [NSAppleEventDescriptor descriptorWithInt32:1]));
  EXPECT_NSEQ(@2, second_tab.index);

  // `whose` queries on `index` (equality and ordering comparisons).
  EXPECT_NSEQ(@[ second_tab ], EvaluateTabsWhosePropertyEquals(
                                   window, tab_class_desc, @"index", @2));
  {
    NSPropertySpecifier* index_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab_class_desc
                       containerSpecifier:nil
                                      key:@"index"];
    index_spec.containerIsObjectBeingTested = YES;
    NSSpecifierTest* gt_one =
        [[NSSpecifierTest alloc] initWithObjectSpecifier:index_spec
                                      comparisonOperator:NSGreaterThanComparison
                                              testObject:@1];
    NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
    NSWhoseSpecifier* whose_spec = [[NSWhoseSpecifier alloc]
        initWithContainerClassDescription:window_spec.keyClassDescription
                       containerSpecifier:window_spec
                                      key:AppleScript::kTabsProperty
                                     test:gt_one];
    NSArray<TabAppleScript*>* matching_tabs = @[ second_tab, third_tab ];
    EXPECT_NSEQ(matching_tabs, whose_spec.objectsByEvaluatingSpecifier);
  }

  // Reordering tabs dynamically updates each tab's `index`.
  TabStripModel* tab_strip = browser()->GetTabStripModel();
  tab_strip->MoveWebContentsAt(2, 0, /*select_after_move=*/false);
  EXPECT_NSEQ(@1, third_tab.index);
  EXPECT_NSEQ(@2, first_tab.index);
  EXPECT_NSEQ(@3, second_tab.index);
  ExpectGetIntegerPropertyEvent(third_tab, @"index", 1);
  ExpectGetIntegerPropertyEvent(first_tab, @"index", 2);
  ExpectGetIntegerPropertyEvent(second_tab, @"index", 3);

  // Pinning a tab moves it to the front of the tab strip and updates indices.
  second_tab.pinned = YES;
  EXPECT_NSEQ(@1, second_tab.index);
  EXPECT_NSEQ(@2, third_tab.index);
  EXPECT_NSEQ(@3, first_tab.index);

  // Closing an earlier tab invalidates its index and shifts subsequent tabs.
  [second_tab handlesCloseScriptCommand:nil];
  EXPECT_FALSE(second_tab.index);
  EXPECT_NSEQ(@1, third_tab.index);
  EXPECT_NSEQ(@2, first_tab.index);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Window) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `window`.
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);
  EXPECT_EQ(FourCharCode{cWindow},
            [tab_class_desc appleEventCodeForKey:@"window"]);
  EXPECT_NSEQ(@"window", [tab_class_desc typeForKey:@"window"]);
  EXPECT_TRUE([tab_class_desc hasReadablePropertyForKey:@"window"]);
  EXPECT_FALSE([tab_class_desc hasWritablePropertyForKey:@"window"]);

  NSScriptClassDescription* window_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:cWindow];
  ASSERT_TRUE(window_class_desc);

  // An unattached tab has no WebContents and returns nil.
  TabAppleScript* unattached_tab = [[TabAppleScript alloc] init];
  EXPECT_FALSE(unattached_tab.window);

  // Set up two normal windows.
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  content::WebContents* win1_first_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(win1_first_contents, url1));
  content::WebContents* win1_second_contents = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(win1_second_contents));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* win2_second_contents = chrome::AddSelectedTabWithURL(
      second_browser, url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(win2_second_contents));

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  // A tab constructed directly from WebContents (without `setContainer:`)
  // resolves its containing window.
  TabAppleScript* direct_tab =
      [[TabAppleScript alloc] initWithWebContents:win1_first_contents];
  EXPECT_NSEQ(window1, direct_tab.window);

  ASSERT_EQ(2u, window1.tabs.count);
  ASSERT_EQ(2u, window2.tabs.count);
  TabAppleScript* win1_tab1 = window1.tabs[0];
  TabAppleScript* win1_tab2 = window1.tabs[1];
  TabAppleScript* win2_tab2 = window2.tabs[1];

  EXPECT_NSEQ(window1, win1_tab1.window);
  EXPECT_NSEQ(window1, win1_tab2.window);
  EXPECT_NSEQ(window2, win2_tab2.window);
  ExpectGetWindowPropertyEvent(win1_tab1, window1);
  ExpectGetWindowPropertyEvent(win2_tab2, window2);

  // Read-only: attempting to set `window` fails with `errAENotModifiable`.
  EXPECT_EQ(errAENotModifiable,
            ExecuteSetPropertyEvent(win1_tab1, @"window",
                                    window2.objectSpecifier.descriptor));
  EXPECT_NSEQ(window1, win1_tab1.window);

  // Chained AppleScript property access: `get id of (window of tab)` and
  // `set active tab of (window of tab) to tab`.
  {
    NSScriptObjectSpecifier* tab_spec = win1_tab1.objectSpecifier;
    NSPropertySpecifier* tab_window_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab_spec.keyClassDescription
                       containerSpecifier:tab_spec
                                      key:@"window"];

    // `get id of (window of win1_tab1)`.
    NSPropertySpecifier* window_id_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:tab_window_spec
                                      key:@"uniqueID"];
    NSAppleEventDescriptor* get_event =
        [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                                 eventID:kAEGetData
                                        targetDescriptor:nil
                                                returnID:kAutoGenerateReturnID
                                           transactionID:kAnyTransactionID];
    [get_event setParamDescriptor:window_id_spec.descriptor
                       forKeyword:keyDirectObject];
    NSAppleEventDescriptor* get_reply = DispatchAppleEvent(get_event);
    ASSERT_TRUE(get_reply);
    EXPECT_FALSE([get_reply paramDescriptorForKeyword:keyErrorNumber]);
    NSAppleEventDescriptor* id_result =
        [get_reply paramDescriptorForKeyword:keyDirectObject];
    ASSERT_TRUE(id_result);
    EXPECT_NSEQ(window1.uniqueID, id_result.stringValue);

    // `set active tab of (window of win1_tab1) to win1_tab1`.
    ASSERT_EQ(win1_second_contents,
              browser()->GetTabStripModel()->GetActiveWebContents());
    NSPropertySpecifier* active_tab_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:tab_window_spec
                                      key:kActiveTabProperty];
    NSAppleEventDescriptor* set_event =
        [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                                 eventID:kAESetData
                                        targetDescriptor:nil
                                                returnID:kAutoGenerateReturnID
                                           transactionID:kAnyTransactionID];
    [set_event setParamDescriptor:active_tab_spec.descriptor
                       forKeyword:keyDirectObject];
    [set_event setParamDescriptor:tab_spec.descriptor forKeyword:keyAEData];
    NSAppleEventDescriptor* set_reply = DispatchAppleEvent(set_event);
    ASSERT_TRUE(set_reply);
    EXPECT_FALSE([set_reply paramDescriptorForKeyword:keyErrorNumber]);
    EXPECT_EQ(win1_first_contents,
              browser()->GetTabStripModel()->GetActiveWebContents());
  }

  // `whose` queries on `window` and cross-window `whose` query resolving back
  // to each tab's `window` and `index`.
  EXPECT_NSEQ(window1.tabs, EvaluateTabsWhosePropertyEquals(
                                window1, tab_class_desc, @"window", window1));
  EXPECT_NSEQ(@[], EvaluateTabsWhosePropertyEquals(window1, tab_class_desc,
                                                   @"window", window2));
  {
    NSScriptClassDescription* app_class_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            classDescriptionWithAppleEventCode:cApplication];
    ASSERT_TRUE(app_class_desc);
    NSPropertySpecifier* all_windows_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kWindowsProperty];
    NSPropertySpecifier* url_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab_class_desc
                       containerSpecifier:nil
                                      key:kURLProperty];
    url_spec.containerIsObjectBeingTested = YES;
    NSSpecifierTest* url_matches = [[NSSpecifierTest alloc]
        initWithObjectSpecifier:url_spec
             comparisonOperator:NSEqualToComparison
                     testObject:base::SysUTF8ToNSString(url2.spec())];
    NSWhoseSpecifier* cross_window_whose = [[NSWhoseSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:all_windows_spec
                                      key:AppleScript::kTabsProperty
                                     test:url_matches];
    NSArray* per_window_results = base::apple::ObjCCast<NSArray>(
        cross_window_whose.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(per_window_results);

    NSMutableArray<TabAppleScript*>* flattened = [NSMutableArray array];
    for (id item in per_window_results) {
      if (NSArray* sub_array = base::apple::ObjCCast<NSArray>(item)) {
        [flattened addObjectsFromArray:sub_array];
      } else if (TabAppleScript* tab =
                     base::apple::ObjCCast<TabAppleScript>(item)) {
        [flattened addObject:tab];
      }
    }
    ASSERT_EQ(1u, flattened.count);
    EXPECT_NSEQ(win2_tab2, flattened[0]);
    EXPECT_NSEQ(window2, flattened[0].window);
    EXPECT_NSEQ(@2, flattened[0].index);
  }

  // Incognito, guest, and popup windows also resolve cleanly through `window`.
  {
    BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
    ASSERT_TRUE(incognito_browser);
    WindowAppleScript* incognito_window =
        [[WindowAppleScript alloc] initWithBrowser:incognito_browser];
    ASSERT_EQ(1u, incognito_window.tabs.count);
    TabAppleScript* incognito_tab = incognito_window.tabs[0];
    EXPECT_NSEQ(incognito_window, incognito_tab.window);
    ExpectGetWindowPropertyEvent(incognito_tab, incognito_window);
    CloseBrowserSynchronously(incognito_browser);
  }
  {
    BrowserWindowInterface* guest_browser = CreateGuestBrowser();
    ASSERT_TRUE(guest_browser);
    WindowAppleScript* guest_window =
        [[WindowAppleScript alloc] initWithBrowser:guest_browser];
    ASSERT_EQ(1u, guest_window.tabs.count);
    TabAppleScript* guest_tab = guest_window.tabs[0];
    EXPECT_NSEQ(guest_window, guest_tab.window);
    EXPECT_EQ(NSApp, guest_tab.window.container);
    ExpectGetWindowPropertyEvent(guest_tab, guest_window);
    CloseBrowserSynchronously(guest_browser);
  }
  {
    BrowserWindowInterface* popup_browser =
        CreateBrowserForPopup(browser()->GetProfile());
    ASSERT_TRUE(popup_browser);
    WindowAppleScript* popup_window =
        [[WindowAppleScript alloc] initWithBrowser:popup_browser];
    ASSERT_EQ(1u, popup_window.tabs.count);
    TabAppleScript* popup_tab = popup_window.tabs[0];
    EXPECT_NSEQ(popup_window, popup_tab.window);
    EXPECT_NSEQ(@1, popup_tab.index);
    ExpectGetWindowPropertyEvent(popup_tab, popup_window);
    CloseBrowserSynchronously(popup_browser);
  }

  // Moving a tab between windows dynamically updates `window` and `index` even
  // on a previously obtained `TabAppleScript` whose `container` was the old
  // window.
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(1);
  EXPECT_FALSE(win1_tab2.window);
  EXPECT_FALSE(win1_tab2.index);
  second_browser->GetTabStripModel()->InsertDetachedTabAt(
      0, std::move(detached_tab), AddTabTypes::ADD_NONE);
  EXPECT_NSEQ(window2, win1_tab2.window);
  EXPECT_NSEQ(@1, win1_tab2.index);
  EXPECT_NSEQ(@3, win2_tab2.index);

  // Closing the tab invalidates its WebContents weak pointer.
  [win1_tab2 handlesCloseScriptCommand:nil];
  EXPECT_FALSE(win1_tab2.window);
  EXPECT_FALSE(win1_tab2.index);

  CloseBrowserSynchronously(second_browser);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, SetURLValidation) {
  Profile* profile = browser()->GetProfile();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  TabAppleScript* tab =
      [[TabAppleScript alloc] initWithWebContents:web_contents];
  PrefService* prefs = profile->GetPrefs();

  {
    NSScriptCommand* command = [[NSScriptCommand alloc] init];
    ScopedCurrentScriptCommand scoped_command(command);
    tab.URL = @"invalid-url.org";
    EXPECT_EQ(std::to_underlying(Error::kInvalidURL),
              command.scriptErrorNumber);
  }

  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, false);
  {
    NSScriptCommand* command = [[NSScriptCommand alloc] init];
    ScopedCurrentScriptCommand scoped_command(command);
    tab.URL = @"javascript:void(0)";
    EXPECT_EQ(std::to_underlying(Error::kJavaScriptUnsupported),
              command.scriptErrorNumber);
  }

  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, true);
  {
    NSScriptCommand* command = [[NSScriptCommand alloc] init];
    ScopedCurrentScriptCommand scoped_command(command);
    tab.URL = @"javascript:void(0)";
    EXPECT_EQ(0, command.scriptErrorNumber);
  }
}

}  // namespace

}  // namespace AppleScript
