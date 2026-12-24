// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/l10n_util.h"

#include <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include "base/apple/bridging.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/command_line.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/test/scoped_command_line.h"
#import "base/test/scoped_ns_user_defaults_override_apple.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"

namespace cocoa_l10n_util {
namespace {

NSString* const kAppleTextDirectionKey = @"AppleTextDirection";
NSString* const kForceRightToLeftKey = @"NSForceRightToLeftWritingDirection";
NSString* const kSentinelKey = @"ChromiumL10nUtilTestSentinel";

bool HasPersistentAppDefault(NSString* key) {
  base::apple::ScopedCFTypeRef<CFPropertyListRef> value(CFPreferencesCopyValue(
      base::apple::NSToCFPtrCast(key), kCFPreferencesCurrentApplication,
      kCFPreferencesCurrentUser, kCFPreferencesAnyHost));
  return value.get() != nullptr;
}

TEST(L10nUtilTest, ApplyForcedRTLRightToLeftUsesVolatileDomain) {
  base::test::ScopedNSUserDefaultsOverride restore_defaults(kSentinelKey,
                                                            @"kept");
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kForceUIDirection, switches::kForceDirectionRTL);

  ApplyForcedRTL();

  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  NSDictionary<NSString*, id>* arg_domain =
      [defaults volatileDomainForName:NSArgumentDomain];
  EXPECT_NSEQ(@"kept", arg_domain[kSentinelKey]);
  EXPECT_NSEQ(@YES, arg_domain[kAppleTextDirectionKey]);
  EXPECT_NSEQ(@YES, arg_domain[kForceRightToLeftKey]);
  EXPECT_TRUE([defaults boolForKey:kAppleTextDirectionKey]);
  EXPECT_TRUE([defaults boolForKey:kForceRightToLeftKey]);

  EXPECT_FALSE(HasPersistentAppDefault(kAppleTextDirectionKey));
  EXPECT_FALSE(HasPersistentAppDefault(kForceRightToLeftKey));
}

TEST(L10nUtilTest, ApplyForcedRTLLeftToRightUsesVolatileDomain) {
  base::test::ScopedNSUserDefaultsOverride restore_defaults(kSentinelKey,
                                                            @"kept");
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kForceUIDirection, switches::kForceDirectionLTR);

  ApplyForcedRTL();

  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  NSDictionary<NSString*, id>* arg_domain =
      [defaults volatileDomainForName:NSArgumentDomain];
  EXPECT_NSEQ(@"kept", arg_domain[kSentinelKey]);
  EXPECT_NSEQ(@YES, arg_domain[kAppleTextDirectionKey]);
  EXPECT_NSEQ(@NO, arg_domain[kForceRightToLeftKey]);
  EXPECT_TRUE([defaults boolForKey:kAppleTextDirectionKey]);
  EXPECT_FALSE([defaults boolForKey:kForceRightToLeftKey]);

  EXPECT_FALSE(HasPersistentAppDefault(kAppleTextDirectionKey));
  EXPECT_FALSE(HasPersistentAppDefault(kForceRightToLeftKey));
}

TEST(L10nUtilTest, ApplyForcedRTLUnsetPreservesVolatileDomain) {
  base::test::ScopedNSUserDefaultsOverride restore_defaults(kSentinelKey,
                                                            @"kept");
  restore_defaults.Set(kAppleTextDirectionKey, nil);
  restore_defaults.Set(kForceRightToLeftKey, nil);

  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kForceUIDirection);

  ApplyForcedRTL();

  NSDictionary<NSString*, id>* arg_domain = [NSUserDefaults.standardUserDefaults
      volatileDomainForName:NSArgumentDomain];
  EXPECT_NSEQ(@"kept", arg_domain[kSentinelKey]);
  EXPECT_EQ(nil, arg_domain[kAppleTextDirectionKey]);
  EXPECT_EQ(nil, arg_domain[kForceRightToLeftKey]);
}

}  // namespace
}  // namespace cocoa_l10n_util
