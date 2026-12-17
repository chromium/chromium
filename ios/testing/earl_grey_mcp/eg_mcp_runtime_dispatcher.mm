// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/testing/earl_grey_mcp/eg_mcp_runtime_dispatcher.h"

#import <cstdint>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "ios/testing/earl_grey_mcp/eg_mcp_app_introspector.h"
#import "ios/testing/earl_grey_mcp/eg_mcp_object_store.h"
#import "ios/testing/earl_grey_mcp/eg_mcp_value_marshaling.h"

@interface NSObject (EGMCPEDOValueObject)
- (id)returnByValue;
@end

namespace {

// Request and response dictionary keys.
NSString* const kTargetKey = @"target";
NSString* const kSelectorKey = @"selector";
NSString* const kArgsKey = @"args";
NSString* const kParamTypesKey = @"paramTypes";
NSString* const kReturnTypeKey = @"returnType";
NSString* const kOkKey = @"ok";
NSString* const kResultKey = @"result";
NSString* const kErrorKey = @"error";
NSString* const kOutErrorKey = @"outError";
NSString* const kRunnerClassesKey = @"runnerClasses";
NSString* const kAppClassesKey = @"appClasses";

// Synthetic file name passed to `+invokedFromFile:lineNumber:`.
NSString* const kDispatcherFileName = @"eg_mcp_runtime_dispatcher.mm";

// First method argument index in `NSMethodSignature` after `self` and `_cmd`.
constexpr NSUInteger kFirstMethodArgIndex = 2;

// Builds a standard failure dictionary with `message`.
NSDictionary<NSString*, id>* BuildErrorResponse(NSString* message) {
  return @{
    kOkKey : @NO,
    kErrorKey : message ?: @"Unknown invocation error",
  };
}

// Queries the active `hostPort` on `GREYTestApplicationDistantObject` if the
// EarlGrey test-runner library is loaded in the current process.
uint16_t GetActiveEarlGreyHostPort() {
  Class distant_object_class =
      NSClassFromString(@"GREYTestApplicationDistantObject");
  if (!distant_object_class) {
    return 0;
  }
  SEL shared_sel = NSSelectorFromString(@"sharedInstance");
  if (![distant_object_class respondsToSelector:shared_sel]) {
    return 0;
  }
  IMP shared_imp = [distant_object_class methodForSelector:shared_sel];
  id shared_instance = reinterpret_cast<id (*)(id, SEL)>(shared_imp)(
      distant_object_class, shared_sel);
  if (!shared_instance) {
    return 0;
  }
  // `hostPort` blocks up to 30 seconds when the host app hasn't launched, so
  // check the non-blocking readiness property first when available.
  SEL active_sel = NSSelectorFromString(@"hostActiveWithAppComponent");
  if ([shared_instance respondsToSelector:active_sel]) {
    IMP active_imp = [shared_instance methodForSelector:active_sel];
    if (!reinterpret_cast<BOOL (*)(id, SEL)>(active_imp)(shared_instance,
                                                         active_sel)) {
      return 0;
    }
  }
  SEL host_port_sel = NSSelectorFromString(@"hostPort");
  if (![shared_instance respondsToSelector:host_port_sel]) {
    return 0;
  }
  IMP host_port_imp = [shared_instance methodForSelector:host_port_sel];
  return reinterpret_cast<uint16_t (*)(id, SEL)>(host_port_imp)(shared_instance,
                                                                host_port_sel);
}

// Fetches a remote class proxy from the host app via `EDOClientService` if an
// eDO host port is active.
id ResolveRemoteClassProxy(NSString* class_name) {
  uint16_t host_port = GetActiveEarlGreyHostPort();
  if (host_port == 0) {
    return nil;
  }
  Class edo_client_class = NSClassFromString(@"EDOClientService");
  SEL class_object_sel = NSSelectorFromString(@"classObjectWithName:port:");
  if (!edo_client_class ||
      ![edo_client_class respondsToSelector:class_object_sel]) {
    return nil;
  }
  IMP class_object_imp = [edo_client_class methodForSelector:class_object_sel];
  return reinterpret_cast<id (*)(id, SEL, NSString*, uint16_t)>(
      class_object_imp)(edo_client_class, class_object_sel, class_name,
                        host_port);
}

// Resolves a helper singleton instance for a local class `cls` when `sel` is an
// instance method (e.g., `ChromeEarlGreyImpl`, `ShellEarlGreyImpl`,
// `EarlGreyImpl`, `AppLaunchManager`).
id ResolveSingletonInstanceForClass(Class cls) {
  SEL invoked_sel = NSSelectorFromString(@"invokedFromFile:lineNumber:");
  if ([cls respondsToSelector:invoked_sel]) {
    // `EarlGreyImpl` declares `lineNumber:` as `NSUInteger` while
    // `BaseEGTestHelperImpl` subclasses declare it as `int`, so match the
    // callee's ABI before invoking `IMP`.
    NSMethodSignature* signature = [cls methodSignatureForSelector:invoked_sel];
    if (signature && signature.numberOfArguments == 4) {
      std::string_view line_type =
          eg_mcp::StripEncodingQualifiers([signature getArgumentTypeAtIndex:3]);
      IMP invoked_imp = [cls methodForSelector:invoked_sel];
      if (!line_type.empty() && invoked_imp) {
        switch (line_type.front()) {
          case 'i':
            return reinterpret_cast<id (*)(id, SEL, NSString*, int)>(
                invoked_imp)(cls, invoked_sel, kDispatcherFileName, 1);
          case 'I':
            return reinterpret_cast<id (*)(id, SEL, NSString*, uint32_t)>(
                invoked_imp)(cls, invoked_sel, kDispatcherFileName, 1u);
          case 'l':
            return reinterpret_cast<id (*)(id, SEL, NSString*, int32_t)>(
                invoked_imp)(cls, invoked_sel, kDispatcherFileName, 1);
          case 'L':
            return reinterpret_cast<id (*)(id, SEL, NSString*, uint32_t)>(
                invoked_imp)(cls, invoked_sel, kDispatcherFileName, 1u);
          case 'q':
            return reinterpret_cast<id (*)(id, SEL, NSString*, int64_t)>(
                invoked_imp)(cls, invoked_sel, kDispatcherFileName, 1);
          case 'Q':
            return reinterpret_cast<id (*)(id, SEL, NSString*, uint64_t)>(
                invoked_imp)(cls, invoked_sel, kDispatcherFileName, 1u);
          default:
            break;
        }
      }
    }
  }
  SEL shared_instance_sel = NSSelectorFromString(@"sharedInstance");
  if ([cls respondsToSelector:shared_instance_sel]) {
    IMP shared_imp = [cls methodForSelector:shared_instance_sel];
    return reinterpret_cast<id (*)(id, SEL)>(shared_imp)(cls,
                                                         shared_instance_sel);
  }
  SEL shared_manager_sel = NSSelectorFromString(@"sharedManager");
  if ([cls respondsToSelector:shared_manager_sel]) {
    IMP manager_imp = [cls methodForSelector:shared_manager_sel];
    return reinterpret_cast<id (*)(id, SEL)>(manager_imp)(cls,
                                                          shared_manager_sel);
  }
  return nil;
}

// Resolves the invocation target object or class for `target_spec` and `sel`.
id ResolveInvocationTarget(NSString* target_spec,
                           SEL sel,
                           EGMCPObjectStore* object_store,
                           NSString** error_out) {
  if ([EGMCPObjectStore isHandleString:target_spec]) {
    id stored = [object_store objectForHandle:target_spec];
    if (!stored && error_out) {
      *error_out =
          [NSString stringWithFormat:@"Unknown or expired object handle '%@'",
                                     target_spec];
    }
    return stored;
  }

  Class local_class = NSClassFromString(target_spec);
  if (local_class) {
    if ([local_class respondsToSelector:sel]) {
      return local_class;
    }
    if ([local_class instancesRespondToSelector:sel]) {
      id singleton = ResolveSingletonInstanceForClass(local_class);
      if (singleton) {
        return singleton;
      }
    }
  }

  id remote_class_proxy = ResolveRemoteClassProxy(target_spec);
  if (remote_class_proxy) {
    return remote_class_proxy;
  }

  // Returning the class even though it did not respond lets the caller report
  // "does not respond to selector" instead of "is not loaded".
  if (local_class) {
    return local_class;
  }
  if (error_out) {
    *error_out = [NSString
        stringWithFormat:@"Target class '%@' is not loaded locally or on eDO",
                         target_spec];
  }
  return nil;
}

}  // namespace

@implementation EGMCPRuntimeDispatcher

#pragma mark - Public

+ (NSDictionary<NSString*, id>*)introspectAllClasses {
  NSDictionary<NSString*, id>* runnerClasses =
      [EGMCPAppIntrospector introspectLoadedEarlGreyClasses] ?: @{};
  NSDictionary<NSString*, id>* appClasses = @{};

  @try {
    id remoteIntrospector = ResolveRemoteClassProxy(@"EGMCPAppIntrospector");
    if (remoteIntrospector) {
      id targetIntrospector = remoteIntrospector;
      if ([remoteIntrospector isProxy]) {
        targetIntrospector = [remoteIntrospector returnByValue];
      }
      NSDictionary<NSString*, id>* remoteResult =
          [targetIntrospector introspectLoadedEarlGreyClasses];
      if ([remoteResult isKindOfClass:[NSDictionary class]]) {
        appClasses = remoteResult;
      }
    }
  } @catch (NSException* exception) {
    appClasses = @{};
  }

  return @{
    kRunnerClassesKey : runnerClasses,
    kAppClassesKey : appClasses,
  };
}

+ (NSDictionary<NSString*, id>*)
    executeInvocationPayload:(NSDictionary<NSString*, id>*)payload
                 objectStore:(EGMCPObjectStore*)objectStore {
  if (![payload isKindOfClass:[NSDictionary class]]) {
    return BuildErrorResponse(@"Invocation payload must be a JSON object");
  }
  EGMCPObjectStore* store = objectStore ?: [EGMCPObjectStore sharedInstance];
  NSString* targetSpec = base::apple::ObjCCast<NSString>(payload[kTargetKey]);
  NSString* selectorName =
      base::apple::ObjCCast<NSString>(payload[kSelectorKey]);
  id rawArgs = payload[kArgsKey];
  if (rawArgs && rawArgs != [NSNull null] &&
      ![rawArgs isKindOfClass:[NSArray class]]) {
    return BuildErrorResponse(@"Invocation payload 'args' must be an array");
  }
  NSArray* args = base::apple::ObjCCast<NSArray>(rawArgs) ?: @[];
  NSArray<NSString*>* paramTypes =
      base::apple::ObjCCast<NSArray>(payload[kParamTypesKey]);
  NSString* returnTypeHint =
      base::apple::ObjCCast<NSString>(payload[kReturnTypeKey]);

  if (!targetSpec.length || !selectorName.length) {
    return BuildErrorResponse(
        @"Invocation payload requires string 'target' and 'selector'");
  }

  SEL sel = NSSelectorFromString(selectorName);
  NSString* targetError = nil;
  id target = nil;
  // Resolving an app-side class goes through eDO, which raises on failure.
  @try {
    target = ResolveInvocationTarget(targetSpec, sel, store, &targetError);
  } @catch (NSException* exception) {
    return BuildErrorResponse(
        [NSString stringWithFormat:@"Failed to resolve target '%@': %@",
                                   targetSpec, exception.reason]);
  }
  if (!target) {
    return BuildErrorResponse(targetError);
  }

  NSMethodSignature* signature = nil;
  @try {
    signature = [target methodSignatureForSelector:sel];
  } @catch (NSException* exception) {
    return BuildErrorResponse([NSString
        stringWithFormat:@"Failed to obtain method signature for -[%@ %@]: %@",
                         targetSpec, selectorName, exception.reason]);
  }
  if (!signature) {
    return BuildErrorResponse([NSString
        stringWithFormat:@"Target '%@' does not respond to selector '%@'",
                         targetSpec, selectorName]);
  }

  const NSUInteger numberOfArguments = signature.numberOfArguments;
  NSUInteger expectedArgCount = numberOfArguments - kFirstMethodArgIndex;
  const NSUInteger argsCount = args.count;
  const NSUInteger paramTypesCount = paramTypes.count;
  BOOL hasTrailingOutError = NO;
  if (argsCount + 1 == expectedArgCount && expectedArgCount > 0) {
    std::string_view lastType = eg_mcp::StripEncodingQualifiers(
        [signature getArgumentTypeAtIndex:numberOfArguments - 1]);
    BOOL hasErrorSuffix = [selectorName hasSuffix:@"error:"] ||
                          [selectorName hasSuffix:@"Error:"];
    NSString* lastParamHint = nil;
    if (paramTypesCount == expectedArgCount) {
      lastParamHint =
          base::apple::ObjCCast<NSString>(paramTypes[expectedArgCount - 1]);
    }
    if (lastType == "^@" &&
        (hasErrorSuffix ||
         (lastParamHint && [lastParamHint containsString:@"NSError"]))) {
      hasTrailingOutError = YES;
    }
  }

  if (argsCount != expectedArgCount && !hasTrailingOutError) {
    return BuildErrorResponse([NSString
        stringWithFormat:
            @"Selector '%@' expects %lu arguments, but %lu were provided",
            selectorName, static_cast<unsigned long>(expectedArgCount),
            static_cast<unsigned long>(argsCount)]);
  }

  NSInvocation* invocation =
      [NSInvocation invocationWithMethodSignature:signature];
  invocation.target = target;
  invocation.selector = sel;
  // Keeps objects created while binding (e.g. `NSURL`) alive until `invoke`.
  [invocation retainArguments];

  for (NSUInteger i = 0; i < argsCount; ++i) {
    NSUInteger sigIndex = i + kFirstMethodArgIndex;
    const char* argEncoding = [signature getArgumentTypeAtIndex:sigIndex];
    NSString* typeHint = nil;
    if (i < paramTypesCount) {
      typeHint = base::apple::ObjCCast<NSString>(paramTypes[i]);
    }
    NSString* bindError = nil;
    // Binding sends messages to JSON values, which raises on a type mismatch.
    @try {
      if (!eg_mcp::BindInvocationArgument(invocation, sigIndex, argEncoding,
                                          typeHint, args[i], store,
                                          &bindError)) {
        return BuildErrorResponse(bindError);
      }
    } @catch (NSException* exception) {
      return BuildErrorResponse(
          [NSString stringWithFormat:@"Failed to bind argument %lu of '%@': %@",
                                     static_cast<unsigned long>(i),
                                     selectorName, exception.reason]);
    }
  }

  NSError* __autoreleasing outError = nil;
  NSError* __autoreleasing* outErrorPtr = &outError;
  if (hasTrailingOutError) {
    [invocation setArgument:&outErrorPtr atIndex:numberOfArguments - 1];
  }

  // Reading the result stays inside `@try` because converting an eDO proxy can
  // raise as well.
  id convertedResult = nil;
  @try {
    [invocation invoke];
    convertedResult =
        eg_mcp::ExtractReturnValue(invocation, returnTypeHint, store);
  } @catch (NSException* exception) {
    return BuildErrorResponse([NSString
        stringWithFormat:@"Exception invoking -[%@ %@]: %@: %@", targetSpec,
                         selectorName, exception.name, exception.reason]);
  }
  // The trailing `^@` parameter is only assumed to be an `NSError**`, so check
  // its runtime class inside `@try` in case `outError` is a remote proxy. This
  // runs before the conversion check so a reported error is never masked.
  if (hasTrailingOutError && outError) {
    @try {
      if ([outError isKindOfClass:[NSError class]]) {
        NSString* errorMessage =
            outError.localizedDescription ?: [outError description];
        return @{
          kOkKey : @NO,
          kResultKey : convertedResult ?: [NSNull null],
          kErrorKey : errorMessage ?: @"Unknown error",
          kOutErrorKey : eg_mcp::SerializeNSError(outError),
        };
      }
    } @catch (NSException* exception) {
      return BuildErrorResponse(
          [NSString stringWithFormat:@"Failed to read outError for '%@': %@",
                                     selectorName, exception.reason]);
    }
  }
  if (!convertedResult) {
    return BuildErrorResponse([NSString
        stringWithFormat:@"Selector '%@' was invoked, but its return value "
                         @"could not be converted",
                         selectorName]);
  }

  return @{
    kOkKey : @YES,
    kResultKey : convertedResult ?: [NSNull null],
  };
}

@end
