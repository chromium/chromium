// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/test_switches.h"

namespace test_switches {

// Uses the real SystemIdentityManager for EarlGrey tests.
const char kForceRealSystemIdentityManager[] =
    "force-real-system-identity-manager";

// Identities to add at startup.
const char kAddFakeIdentitiesAtStartup[] = "add-fake-identities";

// Simulate post device restore.
const char kSimulatePostDeviceRestore[] = "simulate-post-device-restore";

// Enables FakeTabGroupSyncService.
const char kEnableFakeTabGroupSyncService[] =
    "enable-fake-tab-group-sync-service";

// Enables FakeExtensionService.
const char kEnableFakeExtensionService[] = "enable-fake-extension-service";

// Enables FakeChromeLensViewFinderController.
const char kEnableFakeLensViewFinder[] = "enable-fake-lens-view-finder";

// Status of the Google Family fetch API call for the user.
const char kFamilyStatus[] = "family-status";

// Enables the provided IPH.
const char kEnableIPH[] = "enable-iph";

// Installs a mock ShoppingService.
const char kMockShoppingService[] = "mock-shopping-service";

// Indicates that the test will run with minimal UI.
const char kLoadMinimalAppUI[] = "load-minimal-app-ui";

const char kUseDefaultInfobarDuration[] = "use-default-infobar-duration";

const char kOverrideIgnoreEarlyTapsOnSuggestionsDurationMs[] =
    "override-ignore-early-taps-on-suggestions-duration-ms";

const char kPauseStartupAtBackgroundStage[] =
    "pause-startup-at-background-stage";

const char kTestOpenURLAtStartup[] = "test-open-url-at-startup";

const char kTestUserActivityTypeAtStartup[] =
    "test-user-activity-type-at-startup";

const char kTestUserActivityURLAtStartup[] =
    "test-user-activity-url-at-startup";

const char kTestShortcutItemAtStartup[] = "test-shortcut-item-at-startup";

}  // namespace test_switches
