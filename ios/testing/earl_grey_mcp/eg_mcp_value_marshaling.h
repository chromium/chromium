// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_TESTING_EARL_GREY_MCP_EG_MCP_VALUE_MARSHALING_H_
#define IOS_TESTING_EARL_GREY_MCP_EG_MCP_VALUE_MARSHALING_H_

#import <Foundation/Foundation.h>

#import <string_view>

@class EGMCPObjectStore;

// Helpers that convert values between JSON and the native argument and return
// types of an `NSInvocation`, based on Objective-C runtime type encodings.
namespace eg_mcp {

// Strips leading type qualifiers (`r`, `n`, `N`, `o`, `O`, `R`, `V`) from an
// Objective-C runtime type encoding string.
std::string_view StripEncodingQualifiers(const char* raw_encoding);

// Binds a single JSON argument `json_arg` into `invocation` at `arg_index`,
// converting it to the type described by `raw_encoding`. `declared_type_hint`
// is the optional declared parameter type and handle strings are resolved
// through `object_store`. Returns false and sets `error_out` if the argument
// cannot be bound. `invocation` must already retain its arguments. May raise
// an `NSException` if a struct field in `json_arg` has the wrong JSON type.
bool BindInvocationArgument(NSInvocation* invocation,
                            NSUInteger arg_index,
                            const char* raw_encoding,
                            NSString* declared_type_hint,
                            id json_arg,
                            EGMCPObjectStore* object_store,
                            NSString** error_out);

// Extracts the return value from `invocation` into a JSON-compatible object,
// storing non-JSON objects in `object_store` as typed handles named after
// `return_type_hint`. Returns nil if the return type encoding is not supported
// or the value is not JSON-serializable (e.g. a non-finite number).
// `invocation` must already have been invoked. May raise an `NSException` when
// converting a remote eDO proxy.
id ExtractReturnValue(NSInvocation* invocation,
                      NSString* return_type_hint,
                      EGMCPObjectStore* object_store);

// Serializes `error` into a JSON-compatible dictionary.
NSDictionary<NSString*, id>* SerializeNSError(NSError* error);

}  // namespace eg_mcp

#endif  // IOS_TESTING_EARL_GREY_MCP_EG_MCP_VALUE_MARSHALING_H_
