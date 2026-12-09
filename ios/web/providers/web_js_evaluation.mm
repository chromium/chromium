// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <WebKit/WebKit.h>

#import "ios/public/provider/web/js_evaluation_api.h"

namespace web::provider {

void EvaluateJavaScriptForWebView(WKWebView* web_view,
                                  NSString* script,
                                  WKFrameInfo* frame,
                                  WKContentWorld* content_world,
                                  void (^completion_handler)(id result,
                                                             NSError* error)) {
  [web_view evaluateJavaScript:script
                       inFrame:frame
                inContentWorld:content_world
             completionHandler:completion_handler];
}

void CallAsyncJavaScriptForWebView(WKWebView* web_view,
                                   NSString* script,
                                   NSDictionary<NSString*, id>* arguments,
                                   WKFrameInfo* frame,
                                   WKContentWorld* content_world,
                                   void (^completion_handler)(id result,
                                                              NSError* error)) {
  [web_view callAsyncJavaScript:script
                      arguments:arguments
                        inFrame:frame
                 inContentWorld:content_world
              completionHandler:completion_handler];
}

}  // namespace web::provider
