// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_TEST_FAKES_FAKE_WEB_FRAME_IMPL_H_
#define IOS_WEB_TEST_FAKES_FAKE_WEB_FRAME_IMPL_H_

#import <map>
#import <memory>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/values.h"
#import "ios/web/js_messaging/web_frame_internal.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace web {

class JavaScriptContentWorld;
class WebFrameTreeDetails;

class FakeWebFrameImpl : public FakeWebFrame, public WebFrameInternal {
 public:
  FakeWebFrameImpl(const std::string& frame_id,
                   bool is_main_frame,
                   url::Origin security_origin);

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
  bool ExecuteJavaScript(
      const std::u16string& script,
      base::OnceCallback<void(const base::Value*, NSError*)> callback) override;
  bool ExecuteAsyncJavaScript(
      const std::u16string& script,
      const base::DictValue& parameters,
      ExecuteJavaScriptCallbackWithError callback) override;
  bool CallAsyncJavaScriptFunction(
      const std::string& name,
      const base::DictValue& parameters,
      ExecuteJavaScriptCallbackWithError callback) override;
  base::WeakPtr<WebFrame> AsWeakPtr() override;

  // FakeWebFrame:
  std::u16string GetLastJavaScriptCall() const override;
  const std::vector<base::DictValue>& GetAsyncJavaScriptParametersHistory()
      const override;
  const std::vector<std::u16string>& GetJavaScriptCallHistory() override;
  void ClearJavaScriptCallHistory() override;
  void set_browser_state(BrowserState* browser_state) override;
  void set_url(GURL url) override;
  void AddJsResultForFunctionCall(base::Value* js_result,
                                  const std::string& function_name) override;
  void AddResultForExecutedJs(base::Value* js_result,
                              const std::u16string& executed_js) override;
  void set_force_timeout(bool force_timeout) override;
  void SetJavaScriptFunctionCallback(
      const std::string& java_script_feature_name,
      base::RepeatingClosure callback) override;

  // WebFrameInternal:
  WebFrameTreeDetails* GetFrameTreeDetails() override;
  // Sets the frame tree details for testing.
  void SetFrameTreeDetails(
      std::unique_ptr<WebFrameTreeDetails> frame_tree_details);
  // The JavaScript call which would be executed by a real WebFrame will be
  // added to `java_script_calls_`. Always returns true.
  bool CallJavaScriptFunctionInContentWorld(
      const std::string& name,
      const base::ListValue& parameters,
      JavaScriptContentWorld* content_world) override;
  // The JavaScript call which would be executed by a real WebFrame will be
  // added to `java_script_calls_`. Always returns true.
  // `callback` will be executed with the value passed in to
  // AddJsResultForFunctionCall() or null if no such result has been added.
  bool CallJavaScriptFunctionInContentWorld(
      const std::string& name,
      const base::ListValue& parameters,
      JavaScriptContentWorld* content_world,
      base::OnceCallback<void(const base::Value*)> callback,
      base::TimeDelta timeout) override;
  // The JavaScript call which would be executed by a real WebFrame will be
  // added to `java_script_calls_`.
  // `callback` will be executed with the value passed in to
  // AddResultForExecutedJs() or null if no such result has been added.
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

  ~FakeWebFrameImpl() override;

 private:
  // Map holding values to be passed in CallJavaScriptFunction() callback. Keyed
  // by JavaScript function `name` expected to be passed into
  // CallJavaScriptFunction().
  std::map<std::string, base::Value*> result_map_;
  // Map holding values to be passed in ExecuteJavaScript() callback. Keyed by
  // by JavaScript expected to be passed to ExecuteJavaScript().
  std::map<std::u16string, base::Value*> executed_js_result_map_;
  // The frame identifier which uniquely identifies this frame across the
  // application's lifetime.
  std::string frame_id_;
  // Whether or not the receiver represents the main frame.
  bool is_main_frame_ = false;
  // The security origin associated with this frame.
  url::Origin security_origin_;
  // The URL associated with this frame.
  GURL url_;
  // Frame tree details for this frame. Declared after `frame_id_` so its
  // destructor can safely call `GetFrameId()` while detaching from its parent.
  std::unique_ptr<WebFrameTreeDetails> frame_tree_details_;
  // Vector holding history of all javascript handler calls made in this frame.
  // The calls are sorted with the most recent appended at the end.
  std::vector<std::u16string> java_script_calls_;
  // Vector holding history of parameters passed to
  // `ExecuteAsyncJavaScriptInContentWorld()` calls made in this frame, sorted
  // with the most recent appended at the end.
  std::vector<base::DictValue> async_js_parameters_history_;
  // When set to true, will force calls to CallJavaScriptFunction to fail with
  // timeout.
  bool force_timeout_ = false;
  raw_ptr<BrowserState> browser_state_;

  std::map<std::string, base::RepeatingClosure>
      call_java_script_function_callback_;

  base::WeakPtrFactory<WebFrame> weak_ptr_factory_{this};
};

}  // namespace web

#endif  // IOS_WEB_TEST_FAKES_FAKE_WEB_FRAME_IMPL_H_
