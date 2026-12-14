// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_view_js_utils.h"

#import <CoreFoundation/CoreFoundation.h>
#import <WebKit/WebKit.h>

#import <string>

#import "base/apple/foundation_util.h"
#import "base/debug/crash_logging.h"
#import "base/debug/dump_without_crashing.h"
#import "base/location.h"
#import "base/logging.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/trace_event/interned_args_helper.h"
#import "base/trace_event/trace_event.h"
#import "base/trace_event/trace_id_helper.h"
#import "base/values.h"

namespace {

// Converts result of WKWebView script evaluation to base::Value, parsing
// `wk_result` up to a depth of `max_depth`.
std::unique_ptr<base::Value> ValueResultFromWKResult(id wk_result,
                                                     int max_depth) {
  if (!wk_result) {
    return nullptr;
  }

  std::unique_ptr<base::Value> result;

  if (max_depth < 0) {
    DLOG(WARNING) << "JS maximum recursion depth exceeded.";
    return result;
  }

  CFTypeID result_type = CFGetTypeID((__bridge CFTypeRef)wk_result);
  if (result_type == CFStringGetTypeID()) {
    result.reset(new base::Value(base::SysNSStringToUTF16(wk_result)));
    DCHECK(result->is_string());
  } else if (result_type == CFNumberGetTypeID()) {
    result.reset(new base::Value([wk_result doubleValue]));
    DCHECK(result->is_double());
  } else if (result_type == CFBooleanGetTypeID()) {
    result.reset(new base::Value(static_cast<bool>([wk_result boolValue])));
    DCHECK(result->is_bool());
  } else if (result_type == CFNullGetTypeID()) {
    result = std::make_unique<base::Value>();
    DCHECK(result->is_none());
  } else if (result_type == CFDictionaryGetTypeID()) {
    base::DictValue dictionary;
    for (id key in wk_result) {
      NSString* obj_c_string = base::apple::ObjCCast<NSString>(key);
      if (!obj_c_string) {
        continue;
      }
      const std::string key_utf8 = base::SysNSStringToUTF8(obj_c_string);
      // `SysNSStringToUTF8` returns an empty string on conversion failure
      // (e.g., unpaired UTF-16 surrogates), so distinguish failure from a
      // genuine empty key via `obj_c_string.length`.
      if (obj_c_string.length > 0 && key_utf8.empty()) {
        continue;
      }
      SCOPED_CRASH_KEY_STRING32("ScriptMessage", "path", key_utf8);
      std::unique_ptr<base::Value> value =
          ValueResultFromWKResult(wk_result[obj_c_string], max_depth - 1);
      if (value) {
        // Insert keys literally rather than via `SetByDottedPath` so untrusted
        // JS keys with dots cannot create unbounded nesting past `max_depth`.
        dictionary.Set(key_utf8,
                       base::Value::FromUniquePtrValue(std::move(value)));
      }
    }
    result = std::make_unique<base::Value>(std::move(dictionary));
  } else if (result_type == CFArrayGetTypeID()) {
    base::ListValue list;
    for (id list_item in wk_result) {
      std::unique_ptr<base::Value> value =
          ValueResultFromWKResult(list_item, max_depth - 1);
      if (value) {
        list.Append(base::Value::FromUniquePtrValue(std::move(value)));
      }
    }
    result = std::make_unique<base::Value>(std::move(list));
  } else {
    SCOPED_CRASH_KEY_STRING64(
        "ScriptMessage", "class",
        base::SysNSStringToUTF8(NSStringFromClass([wk_result class])));
    base::debug::DumpWithoutCrashing();  // Convert other types as needed.
  }
  return result;
}

// Forward-declared for mutual recursion with `NSObjectFromValueResult`.
NSDictionary<NSString*, id>* NSDictionaryFromValue(const base::DictValue& dict,
                                                   int max_depth);

// Converts base::Value to an equivalent Foundation object, parsing,
// `value_result` up to a depth of `max_depth`.
id NSObjectFromValueResult(const base::Value* value_result, int max_depth) {
  if (!value_result) {
    return nil;
  }

  id result = nil;

  if (max_depth < 0) {
    DLOG(WARNING) << "JS maximum recursion depth exceeded.";
    return result;
  }

  if (value_result->is_string()) {
    result = base::SysUTF8ToNSString(value_result->GetString());
    DCHECK([result isKindOfClass:[NSString class]]);
  } else if (value_result->is_int()) {
    result = [NSNumber numberWithInt:value_result->GetInt()];
    DCHECK([result isKindOfClass:[NSNumber class]]);
  } else if (value_result->is_double()) {
    result = [NSNumber numberWithDouble:value_result->GetDouble()];
    DCHECK([result isKindOfClass:[NSNumber class]]);
  } else if (value_result->is_bool()) {
    result = [NSNumber numberWithBool:value_result->GetBool()];
    DCHECK([result isKindOfClass:[NSNumber class]]);
  } else if (value_result->is_none()) {
    result = [NSNull null];
    DCHECK([result isKindOfClass:[NSNull class]]);
  } else if (value_result->is_dict()) {
    result = NSDictionaryFromValue(value_result->GetDict(), max_depth);
  } else if (value_result->is_list()) {
    NSMutableArray* array = [[NSMutableArray alloc] init];
    for (const base::Value& value : value_result->GetList()) {
      id wk_result = NSObjectFromValueResult(&value, max_depth - 1);
      if (wk_result) {
        [array addObject:wk_result];
      }
    }
    result = [array copy];
  } else {
    NOTREACHED();  // Convert other types as needed.
  }
  return result;
}

// Converts `dict` to an equivalent `NSDictionary`, parsing up to a depth of
// `max_depth`.
NSDictionary<NSString*, id>* NSDictionaryFromValue(const base::DictValue& dict,
                                                   int max_depth) {
  if (max_depth < 0) {
    DLOG(WARNING) << "JS maximum recursion depth exceeded.";
    return nil;
  }

  NSMutableDictionary<NSString*, id>* dictionary =
      [[NSMutableDictionary alloc] initWithCapacity:dict.size()];
  for (const auto pair : dict) {
    NSString* key = base::SysUTF8ToNSString(pair.first);
    if (!key) {
      continue;
    }
    id wk_result = NSObjectFromValueResult(&pair.second, max_depth - 1);
    if (wk_result) {
      dictionary[key] = wk_result;
    }
  }
  return [dictionary copy];
}

// Runs completion_handler with an error representing that no web view currently
// exists so Javascript could not be executed.
void NotifyCompletionHandlerNullWebView(void (^completion_handler)(id,
                                                                   NSError*)) {
  dispatch_async(dispatch_get_main_queue(), ^{
    NSString* error_message =
        @"JS evaluation failed because there is no web view.";
    NSError* error = [[NSError alloc]
        initWithDomain:web::kJSEvaluationErrorDomain
                  code:web::JS_EVALUATION_ERROR_CODE_NO_WEB_VIEW
              userInfo:@{NSLocalizedDescriptionKey : error_message}];
    completion_handler(nil, error);
  });
}

}  // namespace

namespace web {

NSString* const kJSEvaluationErrorDomain = @"JSEvaluationError";
// Corresponds to the mojom recursion depth defined in
// mojo/public/cpp/bindings/lib/validation_context.h.
int const kMaximumParsingRecursionDepth = 200;

std::unique_ptr<base::Value> ValueResultFromWKResult(id wk_result) {
  return ::ValueResultFromWKResult(wk_result, kMaximumParsingRecursionDepth);
}

id NSObjectFromValueResult(const base::Value* value_result) {
  return ::NSObjectFromValueResult(value_result, kMaximumParsingRecursionDepth);
}

NSDictionary<NSString*, id>* NSDictionaryFromValue(
    const base::DictValue& dict) {
  return ::NSDictionaryFromValue(dict, kMaximumParsingRecursionDepth);
}

void ExecuteJavaScript(WKWebView* web_view,
                       NSString* script,
                       void (^completion_handler)(id, NSError*),
                       const base::Location& location) {
  DCHECK([script length] > 0);

  if (!web_view) {
    if (completion_handler) {
      NotifyCompletionHandlerNullWebView(completion_handler);
    }
    return;
  }

  uint64_t trace_id = base::trace_event::GetNextGlobalTraceId();

  void (^wrapped_handler)(id, NSError*) = ^(id result, NSError* error) {
    TRACE_EVENT_END("webkit",
                    perfetto::NamedTrack("Script Execution", trace_id));
    if (completion_handler) {
      TRACE_EVENT("webkit", "ExecuteJavaScript Completion Handler");
      completion_handler(result, error);
    }
  };
  TRACE_EVENT_BEGIN(
      "webkit", "ExecuteJavaScript",
      perfetto::NamedTrack("Script Execution", trace_id),
      [&](perfetto::EventContext ctx) {
        ctx.event()->set_source_location_iid(
            base::trace_event::InternedSourceLocation::Get(&ctx, location));
      });
  [web_view evaluateJavaScript:script completionHandler:wrapped_handler];
}

void ExecuteJavaScript(WKWebView* web_view,
                       WKContentWorld* content_world,
                       WKFrameInfo* frame_info,
                       NSString* script,
                       void (^completion_handler)(id, NSError*),
                       const base::Location& location) {
  DCHECK(content_world);
  // `frame_info` is required to ensure `script` is executed on the correct
  // webpage. This works because a `frame_info` instance is associated with a
  // particular loaded webpage/navigation and the script execution will only
  // happen in the web view if the current frame_info matches.
  DCHECK(frame_info);

  DCHECK([script length] > 0);

  if (!web_view) {
    if (completion_handler) {
      NotifyCompletionHandlerNullWebView(completion_handler);
    }
    return;
  }

  uint64_t trace_id = base::trace_event::GetNextGlobalTraceId();

  void (^wrapped_handler)(id, NSError*) = ^(id result, NSError* error) {
    TRACE_EVENT_END("webkit",
                    perfetto::NamedTrack("Script Execution", trace_id));
    if (completion_handler) {
      TRACE_EVENT("webkit", "ExecuteJavaScript completion_handler");
      completion_handler(result, error);
    }
  };
  TRACE_EVENT_BEGIN(
      "webkit", "ExecuteJavaScript",
      perfetto::NamedTrack("Script Execution", trace_id),
      [&](perfetto::EventContext ctx) {
        ctx.event()->set_source_location_iid(
            base::trace_event::InternedSourceLocation::Get(&ctx, location));
      });
  [web_view evaluateJavaScript:script
                       inFrame:frame_info
                inContentWorld:content_world
             completionHandler:wrapped_handler];
}

void ExecuteAsyncJavaScript(WKWebView* web_view,
                            WKContentWorld* content_world,
                            WKFrameInfo* frame_info,
                            NSString* script,
                            NSDictionary<NSString*, id>* arguments,
                            void (^completion_handler)(id, NSError*),
                            const base::Location& location) {
  DCHECK(content_world);
  // `frame_info` is required to ensure `script` is executed on the correct
  // webpage. This works because a `frame_info` instance is associated with a
  // particular loaded webpage/navigation and the script execution will only
  // happen in the web view if the current frame_info matches.
  DCHECK(frame_info);

  DCHECK([script length] > 0);

  if (!web_view) {
    if (completion_handler) {
      NotifyCompletionHandlerNullWebView(completion_handler);
    }
    return;
  }

  uint64_t trace_id = base::trace_event::GetNextGlobalTraceId();

  void (^wrapped_handler)(id, NSError*) = ^(id result, NSError* error) {
    TRACE_EVENT_END("webkit",
                    perfetto::NamedTrack("Script Execution", trace_id));
    if (completion_handler) {
      TRACE_EVENT("webkit", "ExecuteAsyncJavaScript completion_handler");
      completion_handler(result, error);
    }
  };
  TRACE_EVENT_BEGIN(
      "webkit", "ExecuteAsyncJavaScript",
      perfetto::NamedTrack("Script Execution", trace_id),
      [&](perfetto::EventContext ctx) {
        ctx.event()->set_source_location_iid(
            base::trace_event::InternedSourceLocation::Get(&ctx, location));
      });
  [web_view callAsyncJavaScript:script
                      arguments:arguments
                        inFrame:frame_info
                 inContentWorld:content_world
              completionHandler:wrapped_handler];
}

void RegisterExistingFrames(WKWebView* web_view,
                            WKContentWorld* content_world) {
  DCHECK(content_world);

  NSString* script = @"__gCrWeb.getExistingFrames();";

  [web_view evaluateJavaScript:script
                       inFrame:nil
                inContentWorld:content_world
             completionHandler:nil];
}

}  // namespace web
