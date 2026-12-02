// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_TESTING_EARL_GREY_MCP_EG_MCP_OBJECT_STORE_H_
#define IOS_TESTING_EARL_GREY_MCP_EG_MCP_OBJECT_STORE_H_

#import <Foundation/Foundation.h>

// Thread-safe handle store mapping opaque Objective-C objects (such as
// `id<GREYMatcher>`, `id<GREYAction>`, `GREYElementInteraction*`,
// `ElementSelector*`, and remote `EDOObject*` proxies) to typed string handles
// of the form `"handle:<TypeTag>:<id>"`.
@interface EGMCPObjectStore : NSObject

// The number of active handles currently retained in the store.
@property(nonatomic, readonly) NSUInteger count;

#pragma mark - Public

// Returns the shared process-wide `EGMCPObjectStore` instance.
+ (instancetype)sharedInstance;

// Returns YES if `candidate` matches the `"handle:<TypeTag>:<id>"` format.
+ (BOOL)isHandleString:(NSString*)candidate;

// Stores `object` with an inferred or explicit `typeHint` and returns its
// `"handle:<TypeTag>:<id>"` string. Returns `nil` if `object` is `nil`.
- (NSString*)storeObject:(id)object withTypeHint:(NSString*)typeHint;

// Stores `object` with an inferred type tag and returns its
// `"handle:<TypeTag>:<id>"` string. Returns `nil` if `object` is `nil`.
- (NSString*)storeObject:(id)object;

// Returns the retained Objective-C object associated with `handle`, or `nil`
// if `handle` is unknown or has been released.
- (id)objectForHandle:(NSString*)handle;

// Releases the object associated with `handle`. Returns YES if an object was
// found and removed.
- (BOOL)releaseHandle:(NSString*)handle;

// Releases all stored objects and resets the handle store.
- (void)releaseAllHandles;

@end

#endif  // IOS_TESTING_EARL_GREY_MCP_EG_MCP_OBJECT_STORE_H_
