// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_TESTING_EARL_GREY_MCP_EG_MCP_APP_INTROSPECTOR_H_
#define IOS_TESTING_EARL_GREY_MCP_EG_MCP_APP_INTROSPECTOR_H_

#import <Foundation/Foundation.h>

// Introspects Objective-C classes loaded in the current process
// (`*AppInterface`, `GREY*`, `ChromeEarlGrey*`, `ShellEarlGrey*`,
// `ElementSelector`, etc.) and returns JSON-serializable selector and
// type-encoding dictionaries.
@interface EGMCPAppIntrospector : NSObject

#pragma mark - Public

// Returns a dictionary mapping each discovered EarlGrey-related class name to
// a metadata dictionary containing:
// - `className` (`NSString*`)
// - `superclass` (`NSString*`, empty if none)
// - `classMethods` and `instanceMethods` (`NSDictionary*` mapping selector name
//   to a dictionary with `returnType` (`NSString*`) and `argTypes`
//   (`NSArray<NSString*>*`))
+ (NSDictionary<NSString*, NSDictionary<NSString*, id>*>*)
    introspectLoadedEarlGreyClasses;

// Sanitizes an Objective-C++ runtime method type encoding string `rawEncoding`
// by replacing pointer-to-C++-struct segments (`^{...}`) with `^v` so
// `NSMethodSignature` can parse methods taking `const GURL&` or
// `const std::string&`.
+ (NSString*)sanitizeMethodTypeEncoding:(NSString*)rawEncoding;

// Splits an Objective-C++ runtime method type encoding string `rawEncoding`
// into its individual raw type tokens (`[returnType, self, _cmd, arg0, ...]`).
+ (NSArray<NSString*>*)splitMethodTypeEncoding:(NSString*)rawEncoding;

@end

#endif  // IOS_TESTING_EARL_GREY_MCP_EG_MCP_APP_INTROSPECTOR_H_
