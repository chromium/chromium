// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/create_command.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <utility>

#import "base/apple/foundation_util.h"
#include "base/functional/bind.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"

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

}  // namespace

namespace AppleScript {

ProfileAppleScript* ProfileForCreateCommand(NSScriptCommand* command) {
  // For create commands of the type
  //
  //   make new window with properties { profile: p }
  //
  // the profile is specified using "with properties", which in the .sdef file
  // is given a key of "KeyDictionary". The .sdef specifies that the profile
  // property has the name "profile".

  NSDictionary* key_dictionary = base::apple::ObjCCast<NSDictionary>(
      command.evaluatedArguments[kKeyDictionaryArgument]);
  ProfileAppleScript* profile = base::apple::ObjCCast<ProfileAppleScript>(
      key_dictionary[kProfileProperty]);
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
  // Do NOT access `location.insertionContainer` here. Doing so will trigger
  // `-[NSPositionalSpecifier evaluate]` before things are set up, which will
  // yield an incorrect nil value. That value will then be cached with no way of
  // clearing it.
  //
  // Instead, read `location.objectSpecifier` (which is a pure getter and does
  // not trigger evaluation) and walk its `containerSpecifier` chain, only
  // evaluating specifiers whose `keyClassDescription` is ProfileAppleScript.
  // Filtering by `keyClassDescription` also avoids evaluating non-profile
  // sub-specifiers (such as `window 1` on an unloaded profile), which would
  // fail and poison NSScriptExecutionContext's error state.
  NSPositionalSpecifier* location =
      base::apple::ObjCCast<NSPositionalSpecifier>(
          command.evaluatedArguments[kLocationArgument]);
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

}  // namespace AppleScript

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

  if (ProfileAppleScript* specifiedProfile =
          AppleScript::ProfileForCreateCommand(self)) {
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
