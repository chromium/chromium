// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"

#import <Foundation/Foundation.h>

#include "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/path_service.h"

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
- (instancetype)initWithSDEFData:(NSData*)sdefData;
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

namespace AppleScript {

bool EnsureAppleScriptSuiteLoaded() {
  // A randomly-selected class from the Chromium .sdef file to verify that it
  // was correctly loaded.
  constexpr FourCharCode kTabClass = 'CrTb';

  // If this was already loaded, great!
  if ([NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClass]) {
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

  return [registry classDescriptionWithAppleEventCode:kTabClass] != nil;
}

}  // namespace AppleScript
