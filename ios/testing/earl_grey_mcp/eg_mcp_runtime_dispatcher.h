// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_TESTING_EARL_GREY_MCP_EG_MCP_RUNTIME_DISPATCHER_H_
#define IOS_TESTING_EARL_GREY_MCP_EG_MCP_RUNTIME_DISPATCHER_H_

#import <Foundation/Foundation.h>

@class EGMCPObjectStore;

// Dynamically resolves target classes (both local XCUITest runner classes and
// remote app-side classes over `EDOClientService`) or stored object handles and
// invokes selectors via `NSInvocation` with Objective-C value and handle
// marshaling.
@interface EGMCPRuntimeDispatcher : NSObject

#pragma mark - Public

// Returns a dictionary containing both `runnerClasses` (local to the current
// process) and `appClasses` (loaded in the host app via `EGMCPAppIntrospector`
// over eDO when connected).
+ (NSDictionary<NSString*, id>*)introspectAllClasses;

// Executes an invocation described by `payload` (`target`, `selector`, `args`,
// optional `paramTypes`, and optional `returnType`) using `objectStore` for
// handle resolution and storage. Returns a JSON-serializable response
// dictionary with `"ok"` (`NSNumber*` boolean), `"result"`, and optional
// `"error"` (`NSString*`).
+ (NSDictionary<NSString*, id>*)
    executeInvocationPayload:(NSDictionary<NSString*, id>*)payload
                 objectStore:(EGMCPObjectStore*)objectStore;

@end

#endif  // IOS_TESTING_EARL_GREY_MCP_EG_MCP_RUNTIME_DISPATCHER_H_
