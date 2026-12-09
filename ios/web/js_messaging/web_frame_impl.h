// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_JS_MESSAGING_WEB_FRAME_IMPL_H_
#define IOS_WEB_JS_MESSAGING_WEB_FRAME_IMPL_H_

#import <map>
#import <optional>
#import <string>

#import "base/cancelable_callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/values.h"
#import "ios/web/js_messaging/web_frame_internal.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer.h"
#import "url/gurl.h"
#import "url/origin.h"

@class NSError;
@class NSString;
@class WKFrameInfo;

namespace web {

class JavaScriptContentWorld;
class WebFrameImpl;
class WebFrameTreeDetails;

// A structure to represent a JavaScript execution and its error, if any.
struct ScriptContext {
  ScriptContext(base::WeakPtr<web::WebState> web_state,
                base::WeakPtr<web::WebFrameImpl> web_frame,
                url::Origin security_origin,
                bool is_main_frame,
                NSString* script = nil,
                std::optional<std::string> api = std::nullopt);
  ScriptContext(const ScriptContext&);
  ScriptContext(ScriptContext&&);
  ScriptContext& operator=(const ScriptContext&);
  ScriptContext& operator=(ScriptContext&&);
  ~ScriptContext();

  base::WeakPtr<web::WebState> web_state;
  base::WeakPtr<web::WebFrameImpl> web_frame;
  url::Origin security_origin;
  bool is_main_frame;
  NSString* script = nil;
  std::optional<std::string> api = std::nullopt;
  NSError* error = nil;
};

class WebFrameImpl final : public WebFrame,
                           public WebFrameInternal,
                           public web::WebStateObserver {
 public:
  // Creates a new WebFrame.
  WebFrameImpl(WKFrameInfo* frame_info,
               const std::string& frame_id,
               bool is_main_frame,
               url::Origin security_origin,
               web::WebState* web_state,
               ContentWorld content_world);

  WebFrameImpl(const WebFrameImpl&) = delete;
  WebFrameImpl& operator=(const WebFrameImpl&) = delete;

  ~WebFrameImpl() override;

  // The associated web state.
  WebState* GetWebState();

  // Caches a JavaScript execution error for later logging if webframe is
  // confirmed to still exist. Used to ensure errors are not reported if they
  // were caused by a frame disappearing due to navigation.
  void CacheError(ScriptContext error);
  // Processes and clears all cached JavaScript execution errors.
  void ProcessCachedErrors();

  // WebFrame:
  WebFrameInternal* GetWebFrameInternal() override;
  std::string GetFrameId() const override;
  bool IsMainFrame() const override;
  url::Origin GetSecurityOrigin() const override;
  GURL GetUrl() const override;
  BrowserState* GetBrowserState() override;
  WebFrame* GetChildFrameWithToken(const std::string& token) override;

  bool CallJavaScriptFunction(const std::string& name,
                              const base::ListValue& parameters) override;
  bool CallJavaScriptFunction(
      const std::string& name,
      const base::ListValue& parameters,
      base::OnceCallback<void(const base::Value*)> callback,
      base::TimeDelta timeout) override;

  bool ExecuteJavaScript(const std::u16string& script) override;
  bool ExecuteJavaScript(
      const std::u16string& script,
      base::OnceCallback<void(const base::Value*)> callback) override;
  bool ExecuteJavaScript(const std::u16string& script,
                         ExecuteJavaScriptCallbackWithError callback) override;
  bool ExecuteAsyncJavaScript(
      const std::u16string& script,
      const base::DictValue& parameters,
      ExecuteJavaScriptCallbackWithError callback) override;
  bool CallAsyncJavaScriptFunction(
      const std::string& name,
      const base::DictValue& parameters,
      ExecuteJavaScriptCallbackWithError callback) override;
  base::WeakPtr<WebFrame> AsWeakPtr() override;

  // WebFrameInternal:
  WebFrameTreeDetails* GetFrameTreeDetails() override;
  bool CallJavaScriptFunctionInContentWorld(
      const std::string& name,
      const base::ListValue& parameters,
      JavaScriptContentWorld* content_world) override;
  bool CallJavaScriptFunctionInContentWorld(
      const std::string& name,
      const base::ListValue& parameters,
      JavaScriptContentWorld* content_world,
      base::OnceCallback<void(const base::Value*)> callback,
      base::TimeDelta timeout) override;
  bool ExecuteJavaScriptInContentWorld(
      const std::u16string& script,
      JavaScriptContentWorld* content_world,
      ExecuteJavaScriptCallbackWithError callback) override;
  bool ExecuteAsyncJavaScriptInContentWorld(
      const std::u16string& script,
      const base::DictValue& parameters,
      JavaScriptContentWorld* content_world,
      ExecuteJavaScriptCallbackWithError callback) override;
  bool CallAsyncJavaScriptFunctionInContentWorld(
      const std::string& name,
      const base::DictValue& parameters,
      JavaScriptContentWorld* content_world,
      ExecuteJavaScriptCallbackWithError callback) override;

  // WebStateObserver:
  void WebStateDestroyed(web::WebState* web_state) override;

  // Sends the response `value` to the message with id `message_id`.
  void OnJSResultReceivedForMessageWithId(int message_id, id value);

 private:
  // Calls the JavaScript function `name` in the frame context in the same
  // manner as the inherited CallJavaScriptFunction functions. `content_world`
  // is optional, but if specified, the function will be executed within that
  // world. If `reply_with_result` is true, the return value of executing the
  // function will be sent back to the receiver with `CompleteRequest()`.
  bool CallJavaScriptFunctionInContentWorld(
      const std::string& name,
      const base::ListValue& parameters,
      JavaScriptContentWorld* content_world,
      bool reply_with_result);

  // Returns true if the owning `WebState` is being destroyed or has already
  // been destroyed.
  bool IsWebStateDestroyed() const;

  // Detaches the receiver from the associated  WebState.
  void DetachFromWebState();

  // A structure to store the callbacks associated with the
  // `CallJavaScriptFunction` requests.
  typedef base::CancelableOnceCallback<void(void)> TimeoutCallback;
  struct RequestCallbacks {
    RequestCallbacks(base::OnceCallback<void(const base::Value*)> completion,
                     std::unique_ptr<TimeoutCallback>);
    ~RequestCallbacks();
    base::OnceCallback<void(const base::Value*)> completion;
    std::unique_ptr<TimeoutCallback> timeout_callback;
  };

  // Calls the JavaScript function `name` in the web state. If `content_world`
  // is specified, the function will be executed within `content_world`. If
  // `reply_with_result` is true, the return value of executing the function
  // will be sent back to the receiver.
  bool ExecuteJavaScriptFunction(JavaScriptContentWorld* content_world,
                                 const std::string& name,
                                 const base::ListValue& parameters,
                                 int message_id,
                                 bool reply_with_result);

  // Converts the given callback into a `ExecuteJavaScriptCallbackWithError`
  // callback. This function improves code sharing by being a bridge
  // between the various ExecuteJavaScript() functions.
  ExecuteJavaScriptCallbackWithError ExecuteJavaScriptCallbackAdapter(
      base::OnceCallback<void(const base::Value*)> callback);

  // Runs the request associated with the message with id `message_id`. The
  // completion callback, if any, associated with `message_id` will be called
  // with `result`.
  void CompleteRequest(int message_id, const base::Value* result);
  // Calls the completion block of `request_callbacks` with `result` value and
  // removes the callbacks from `pending_requests`.
  void CompleteRequest(std::unique_ptr<RequestCallbacks> request_callbacks,
                       const base::Value* result);

  // Cancels the request associated with the message with id `message_id`. The
  // completion callback, if any, associated with `message_id` will be called
  // with a null result value. Note that the JavaScript will still run to
  // completion, but any future response will be ignored.
  void CancelRequest(int message_id);
  // Performs `CancelRequest` on all outstanding request callbacks in
  // `pending_requests_`.
  void CancelPendingRequests();

  // The JavaScript requests awating a reply.
  std::map<uint32_t, std::unique_ptr<struct RequestCallbacks>>
      pending_requests_;

  // The frame info instance associated with this web frame.
  WKFrameInfo* frame_info_;
  // The frame identifier which uniquely identifies this frame across the
  // application's lifetime.
  std::string frame_id_;
  // The message ID of the next JavaScript message to be sent.
  int next_message_id_ = 0;
  // Whether or not the receiver represents the main frame.
  bool is_main_frame_ = false;
  // The security origin associated with this frame.
  url::Origin security_origin_;
  // The associated web state.
  raw_ptr<web::WebState> web_state_ = nullptr;
  // The frame's content world.
  ContentWorld content_world_;

  // Tree hierarchy details for this frame, or nullptr if unsupported/disabled.
  // Declared after `frame_id_` so its destructor can safely call `GetFrameId()`
  // while detaching from its parent.
  std::unique_ptr<WebFrameTreeDetails> frame_tree_details_;

  // The list of cached JavaScript execution errors.
  std::vector<ScriptContext> cached_errors_;

  base::WeakPtrFactory<WebFrameImpl> weak_ptr_factory_{this};
};

}  // namespace web

#endif  // IOS_WEB_JS_MESSAGING_WEB_FRAME_IMPL_H_
