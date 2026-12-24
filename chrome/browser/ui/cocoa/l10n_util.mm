// Copyright 2010 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/l10n_util.h"

#include <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include "base/apple/scoped_cftyperef.h"
#include "base/i18n/rtl.h"

namespace cocoa_l10n_util {

NSString* TooltipForURLAndTitle(NSString* url, NSString* title) {
  if (title.length == 0) {
    return url;
  } else if (url.length == 0 || [url isEqualToString:title]) {
    return title;
  } else {
    return [NSString stringWithFormat:@"%@\n%@", title, url];
  }
}

void ApplyForcedRTL() {
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;

  const base::i18n::TextDirection forced_direction =
      base::i18n::GetForcedTextDirection();
  if (forced_direction == base::i18n::RIGHT_TO_LEFT ||
      forced_direction == base::i18n::LEFT_TO_RIGHT) {
    // -registerDefaults: won't do the trick here because these defaults exist
    // (in the global domain) to reflect the system locale. Setting them in the
    // in-process `NSArgumentDomain` volatile domain supersedes both the global
    // and application domains without persisting to disk.
    NSDictionary<NSString*, id>* current =
        [defaults volatileDomainForName:NSArgumentDomain];
    NSMutableDictionary<NSString*, id>* domain = [(current ?: @{}) mutableCopy];
    domain[@"AppleTextDirection"] = @YES;
    domain[@"NSForceRightToLeftWritingDirection"] =
        @(forced_direction == base::i18n::RIGHT_TO_LEFT);
    [defaults setVolatileDomain:domain forName:NSArgumentDomain];
    return;
  }

  // Clean up any values persisted by earlier versions of Chrome.
  // TODO(https://crbug.com/600195893): Remove this cleanup after M168 once
  // values persisted by earlier versions of Chrome have been cleared.
  base::apple::ScopedCFTypeRef<CFPropertyListRef> persisted_text_direction(
      CFPreferencesCopyValue(CFSTR("AppleTextDirection"),
                             kCFPreferencesCurrentApplication,
                             kCFPreferencesCurrentUser, kCFPreferencesAnyHost));
  base::apple::ScopedCFTypeRef<CFPropertyListRef> persisted_force_rtl(
      CFPreferencesCopyValue(CFSTR("NSForceRightToLeftWritingDirection"),
                             kCFPreferencesCurrentApplication,
                             kCFPreferencesCurrentUser, kCFPreferencesAnyHost));
  if (persisted_text_direction || persisted_force_rtl) {
    [defaults removeObjectForKey:@"AppleTextDirection"];
    [defaults removeObjectForKey:@"NSForceRightToLeftWritingDirection"];
  }
}

}  // namespace cocoa_l10n_util
