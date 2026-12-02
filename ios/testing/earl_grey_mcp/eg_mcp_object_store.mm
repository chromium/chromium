// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/testing/earl_grey_mcp/eg_mcp_object_store.h"

namespace {

// Prefix and separator used for typed object handles (`handle:<TypeTag>:<id>`).
NSString* const kHandlePrefix = @"handle:";
NSString* const kHandleSeparator = @":";

// Standard type tags used in MCP tool JSON schemas.
NSString* const kMatcherTypeTag = @"GREYMatcher";
NSString* const kActionTypeTag = @"GREYAction";
NSString* const kInteractionTypeTag = @"GREYElementInteraction";
NSString* const kElementSelectorTypeTag = @"ElementSelector";
NSString* const kFakeSystemIdentityTypeTag = @"FakeSystemIdentity";
NSString* const kDefaultObjectTypeTag = @"NSObject";

// Infers a canonical MCP handle type tag for `object` using an optional
// `typeHint` or runtime selector/class inspection.
NSString* InferTypeTagForObject(id object, NSString* typeHint) {
  if (typeHint.length > 0) {
    if ([typeHint containsString:kMatcherTypeTag]) {
      return kMatcherTypeTag;
    }
    if ([typeHint containsString:kActionTypeTag]) {
      return kActionTypeTag;
    }
    if ([typeHint containsString:kInteractionTypeTag]) {
      return kInteractionTypeTag;
    }
    if ([typeHint containsString:kElementSelectorTypeTag]) {
      return kElementSelectorTypeTag;
    }
    if ([typeHint containsString:kFakeSystemIdentityTypeTag]) {
      return kFakeSystemIdentityTypeTag;
    }
  }

  NSString* className = NSStringFromClass([object class]) ?: @"";
  if ([className containsString:kInteractionTypeTag] ||
      ([object respondsToSelector:NSSelectorFromString(@"performAction:")] &&
       [object
           respondsToSelector:NSSelectorFromString(@"assertWithMatcher:")])) {
    return kInteractionTypeTag;
  }
  if ([className containsString:@"Matcher"] ||
      ([object respondsToSelector:NSSelectorFromString(@"matches:")] &&
       [object respondsToSelector:NSSelectorFromString(@"describeTo:")])) {
    return kMatcherTypeTag;
  }
  if ([className containsString:@"Action"] ||
      [object respondsToSelector:NSSelectorFromString(@"perform:error:")]) {
    return kActionTypeTag;
  }
  if ([className containsString:kElementSelectorTypeTag]) {
    return kElementSelectorTypeTag;
  }
  if ([className containsString:kFakeSystemIdentityTypeTag]) {
    return kFakeSystemIdentityTypeTag;
  }
  return className.length > 0 ? className : kDefaultObjectTypeTag;
}

}  // namespace

@implementation EGMCPObjectStore {
  NSMutableDictionary<NSString*, id>* _objectsByHandle;
  NSUInteger _nextIdentifier;
  NSLock* _lock;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _objectsByHandle = [NSMutableDictionary dictionary];
    _nextIdentifier = 1;
    _lock = [[NSLock alloc] init];
  }
  return self;
}

#pragma mark - Public

+ (instancetype)sharedInstance {
  static EGMCPObjectStore* instance = nil;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    instance = [[EGMCPObjectStore alloc] init];
  });
  return instance;
}

+ (BOOL)isHandleString:(NSString*)candidate {
  if (![candidate isKindOfClass:[NSString class]] ||
      ![candidate hasPrefix:kHandlePrefix]) {
    return NO;
  }
  NSArray<NSString*>* parts =
      [candidate componentsSeparatedByString:kHandleSeparator];
  return parts.count == 3 && parts[1].length > 0 && parts[2].length > 0;
}

- (NSUInteger)count {
  [_lock lock];
  NSUInteger currentCount = _objectsByHandle.count;
  [_lock unlock];
  return currentCount;
}

- (NSString*)storeObject:(id)object withTypeHint:(NSString*)typeHint {
  if (!object) {
    return nil;
  }
  NSString* typeTag = InferTypeTagForObject(object, typeHint);
  [_lock lock];
  NSUInteger identifier = _nextIdentifier++;
  NSString* handle =
      [NSString stringWithFormat:@"%@%@:%lu", kHandlePrefix, typeTag,
                                 static_cast<unsigned long>(identifier)];
  _objectsByHandle[handle] = object;
  [_lock unlock];
  return handle;
}

- (NSString*)storeObject:(id)object {
  return [self storeObject:object withTypeHint:nil];
}

- (id)objectForHandle:(NSString*)handle {
  if (!handle.length) {
    return nil;
  }
  [_lock lock];
  id object = _objectsByHandle[handle];
  [_lock unlock];
  return object;
}

- (BOOL)releaseHandle:(NSString*)handle {
  if (!handle.length) {
    return NO;
  }
  [_lock lock];
  BOOL existed = (_objectsByHandle[handle] != nil);
  [_objectsByHandle removeObjectForKey:handle];
  [_lock unlock];
  return existed;
}

- (void)releaseAllHandles {
  [_lock lock];
  [_objectsByHandle removeAllObjects];
  [_lock unlock];
}

@end
