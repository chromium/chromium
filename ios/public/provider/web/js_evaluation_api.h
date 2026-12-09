// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_PUBLIC_PROVIDER_WEB_JS_EVALUATION_API_H_
#define IOS_PUBLIC_PROVIDER_WEB_JS_EVALUATION_API_H_

#import <Foundation/Foundation.h>

@class WKContentWorld;
@class WKFrameInfo;
@class WKWebView;

namespace web::provider {

// Evaluates `script` in `frame` and `content_world` of `web_view` and calls
// `completion_handler` with the result, like
// `-[WKWebView evaluateJavaScript:inFrame:inContentWorld:completionHandler:]`.
void EvaluateJavaScriptForWebView(WKWebView* web_view,
                                  NSString* script,
                                  WKFrameInfo* frame,
                                  WKContentWorld* content_world,
                                  void (^completion_handler)(id result,
                                                             NSError* error));

// Evaluates `script` as an async function with `arguments` in `frame` and
// `content_world` of `web_view` and calls `completion_handler` with the
// result, like `-[WKWebView callAsyncJavaScript:arguments:inFrame:
// inContentWorld:completionHandler:]`.
void CallAsyncJavaScriptForWebView(WKWebView* web_view,
                                   NSString* script,
                                   NSDictionary<NSString*, id>* arguments,
                                   WKFrameInfo* frame,
                                   WKContentWorld* content_world,
                                   void (^completion_handler)(id result,
                                                              NSError* error));

}  // namespace web::provider

#endif  // IOS_PUBLIC_PROVIDER_WEB_JS_EVALUATION_API_H_
