// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/webui/mojo_facade.h"

#import <Foundation/Foundation.h>
#import <stdint.h>

#import <tuple>
#import <utility>
#import <vector>

#import "base/base64.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/debug/crash_logging.h"
#import "base/debug/dump_without_crashing.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "base/task/sequenced_task_runner.h"
#import "base/values.h"
#import "ios/web/js_messaging/web_frame_internal.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/thread/web_thread.h"
#import "ios/web/public/web_state.h"
#import "ios/web/webui/web_ui_metrics.h"
#import "mojo/public/cpp/bindings/generic_pending_receiver.h"
#import "url/url_constants.h"

namespace web {
namespace {

// Sends the Mojo message `response` for `message_id` back to `weak_frame`.
void SendMojoMessageResponse(base::WeakPtr<WebFrame> weak_frame,
                             int message_id,
                             base::Value response) {
  if (!weak_frame) {
    return;
  }
  base::DictValue params;
  params.Set("messageId", message_id);
  params.Set("response", std::move(response));
  weak_frame->ExecuteAsyncJavaScript(
      u"Mojo.internal.messageReceived(messageId, response);", params,
      base::DoNothing());
}

}  // namespace

// Retrieves a numeric value as an integer even if it's stored as a double
// (common for JSON values parsed from JavaScript/TypeScript numbers).
std::optional<int> FindIntOrDoubleAsInt(const base::Value& value) {
  if (std::optional<int> i = value.GetIfInt()) {
    return *i;
  }
  if (std::optional<double> d = value.GetIfDouble()) {
    return static_cast<int>(*d);
  }
  return std::nullopt;
}

std::optional<int> FindIntOrDoubleAsInt(const base::DictValue& args,
                                        std::string_view key) {
  if (const base::Value* val = args.Find(key)) {
    return FindIntOrDoubleAsInt(*val);
  }
  return std::nullopt;
}

// static
bool MojoFacade::IsValidAllowedOrigin(const url::Origin& origin) {
  return !origin.opaque() && origin.scheme() != url::kFileScheme;
}

MojoFacade::MojoFacade(WebState* web_state, url::Origin allowed_origin)
    : web_state_(web_state), allowed_origin_(std::move(allowed_origin)) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  CHECK(web_state_, base::NotFatalUntil::M165);
  CHECK(IsValidAllowedOrigin(allowed_origin_), base::NotFatalUntil::M165);
  if (!web_state_) {
    return;
  }
  web_state_->AddObserver(this);
  web_state_->GetPageWorldWebFramesManager()->AddObserver(this);

  WebFrame* main_frame =
      web_state_->GetPageWorldWebFramesManager()->GetMainWebFrame();
  if (IsAllowedMainFrame(main_frame)) {
    main_frame_ = main_frame->AsWeakPtr();
  }
}

MojoFacade::~MojoFacade() {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  if (web_state_) {
    web_state_->GetPageWorldWebFramesManager()->RemoveObserver(this);
    web_state_->RemoveObserver(this);
  }
}

bool MojoFacade::HasActiveWebState() const {
  return web_state_ && !web_state_->IsBeingDestroyed();
}

web::WebFrame* MojoFacade::GetMainWebFrame() const {
  return main_frame_.get();
}

bool MojoFacade::IsAllowedMainFrame(const WebFrame* frame) const {
  if (!frame || !frame->IsMainFrame()) {
    return false;
  }

  const url::Origin origin = frame->GetSecurityOrigin();
  return IsValidAllowedOrigin(origin) &&
         origin.IsSameOriginWith(allowed_origin_);
}

void MojoFacade::ResetMojoState() {
  pipes_.clear();
  watchers_.clear();
  last_watch_id_ = 0;
  is_awaiting_message_ = false;
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void MojoFacade::ResetFrameState() {
  main_frame_.reset();
  ResetMojoState();
}

void MojoFacade::AwaitNextMessage() {
  DCHECK_CURRENTLY_ON(WebThread::UI);

  if (is_awaiting_message_) {
    return;
  }

  WebFrame* main_frame = GetMainWebFrame();
  if (!main_frame) {
    return;
  }

  is_awaiting_message_ = true;
  std::string web_frame_id = main_frame->GetFrameId();

  auto callback = base::BindOnce(&MojoFacade::OnAwaitNextMessageCompleted,
                                 weak_ptr_factory_.GetWeakPtr(), web_frame_id);

  std::u16string fetch_next_message =
      u"return await Mojo.internal.fetchNextMessageFromJS();";

  main_frame->ExecuteAsyncJavaScript(fetch_next_message, base::DictValue(),
                                     std::move(callback));
}

void MojoFacade::OnAwaitNextMessageCompleted(const std::string& web_frame_id,
                                             const base::Value* value,
                                             NSError* error) {
  DCHECK_CURRENTLY_ON(WebThread::UI);

  is_awaiting_message_ = false;

  WebFrame* main_frame = GetMainWebFrame();
  bool is_same_frame = HasActiveWebState() && main_frame &&
                       main_frame->GetFrameId() == web_frame_id;

  if (error || !is_same_frame || !value) {
    if (error && is_same_frame) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&MojoFacade::AwaitNextMessage,
                                    weak_ptr_factory_.GetWeakPtr()));
    }
    return;
  }

  // `HandleMojoMessage()` can synchronously destroy `this` or invalidate weak
  // pointers via `ResetFrameState()` / `DidFinishNavigation()` (for example, if
  // a `BindInterface` callback removes or replaces the main frame). Guard
  // `AwaitNextMessage()` so polling does not re-arm in those cases.
  base::WeakPtr<MojoFacade> weak_facade = weak_ptr_factory_.GetWeakPtr();
  const base::DictValue* dict = value->GetIfDict();
  if (dict) {
    std::optional<int> message_id = FindIntOrDoubleAsInt(*dict, "message_id");
    const base::DictValue* message = dict->FindDict("message");

    if (message_id && message) {
      HandleMojoMessage(
          *message_id, message,
          base::BindOnce(&SendMojoMessageResponse, main_frame->AsWeakPtr()));
    }
  }
  if (weak_facade) {
    weak_facade->AwaitNextMessage();
  }
}

void MojoFacade::HandleMojoMessage(
    int message_id,
    const base::DictValue* message,
    base::OnceCallback<void(int, base::Value)> completion) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  if (!HasActiveWebState() || !GetMainWebFrame()) {
    return;
  }

  const std::string* name = message->FindString("name");
  const base::DictValue* args = message->FindDict("args");
  base::Value result;
  WebUIMojoActions action_outcome = WebUIMojoActions::kSuccess;

  if (!name || !args) {
    action_outcome = WebUIMojoActions::kFailure;
  } else if (*name == "Mojo.bindInterface") {
    result = HandleMojoBindInterface(*args);
    if (result.GetInt() != MOJO_RESULT_OK) {
      action_outcome = WebUIMojoActions::kFailure;
    }
  } else if (*name == "MojoHandle.close") {
    // HandleMojoHandleClose does not return a value.
    HandleMojoHandleClose(*args);
  } else if (*name == "Mojo.createMessagePipe") {
    result = HandleMojoCreateMessagePipe(*args);
    int create_pipe_result = *result.GetDict().FindInt("result");
    if (create_pipe_result != MOJO_RESULT_OK) {
      action_outcome = WebUIMojoActions::kFailure;
    }
  } else if (*name == "MojoHandle.writeMessage") {
    result = HandleMojoHandleWriteMessage(*args);
    if (result.GetInt() != MOJO_RESULT_OK) {
      action_outcome = WebUIMojoActions::kFailure;
    }
  } else if (*name == "MojoHandle.watch") {
    result = HandleMojoHandleWatch(*args);
    // HandleMojoHandleWatch returns a base::Value wrapping the watch_id
    // integer. A watch_id of 0 indicates that creating the watcher failed.
    if (result.GetInt() == 0) {
      action_outcome = WebUIMojoActions::kFailure;
    }
  } else if (*name == "MojoWatcher.cancel") {
    // HandleMojoWatcherCancel does not return a value.
    HandleMojoWatcherCancel(*args);
  } else {
    action_outcome = WebUIMojoActions::kFailure;
  }

  std::string action_name = "Mojo.Unknown";
  if (name) {
    action_name = *name;
  }
  RecordWebUIMojoActionOutcome(action_name, action_outcome);

  if (completion.is_null()) {
    return;
  }

  std::move(completion).Run(message_id, std::move(result));
}

base::Value MojoFacade::HandleMojoBindInterface(const base::DictValue& args) {
  const std::string* interface_name = args.FindString("interfaceName");
  std::optional<int> pipe_id = FindIntOrDoubleAsInt(args, "requestHandle");

  mojo::ScopedMessagePipeHandle pipe;
  if (pipe_id.has_value()) {
    pipe = TakePipeFromId(*pipe_id);
  }

  if (!interface_name || !pipe_id.has_value() || !pipe.is_valid()) {
    SCOPED_CRASH_KEY_STRING32("MojoFacade", "interface",
                              interface_name ? *interface_name : "missing");
    SCOPED_CRASH_KEY_NUMBER("MojoFacade", "requestHandle",
                            pipe_id.value_or(-1));
    SCOPED_CRASH_KEY_BOOL("MojoFacade", "pipe_valid", pipe.is_valid());
    base::debug::DumpWithoutCrashing();
    return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
  }

  WebState::InterfaceBinder* interface_binder =
      web_state_->GetInterfaceBinderForMainFrame();
  if (!interface_binder) {
    return base::Value(static_cast<int>(MOJO_RESULT_FAILED_PRECONDITION));
  }

  interface_binder->BindInterface(
      mojo::GenericPendingReceiver(*interface_name, std::move(pipe)));
  return base::Value(static_cast<int>(MOJO_RESULT_OK));
}

void MojoFacade::HandleMojoHandleClose(const base::DictValue& args) {
  std::optional<int> pipe_id = FindIntOrDoubleAsInt(args, "handle");
  if (!pipe_id.has_value()) {
    return;
  }

  // Will close once out of scope.
  mojo::ScopedMessagePipeHandle pipe = TakePipeFromId(*pipe_id);
}

base::Value MojoFacade::HandleMojoCreateMessagePipe(
    const base::DictValue& args) {
  std::optional<int> pipe_0_id = FindIntOrDoubleAsInt(args, "handle0Id");
  std::optional<int> pipe_1_id = FindIntOrDoubleAsInt(args, "handle1Id");

  mojo::MessagePipe pipe;

  base::DictValue result;
  result.Set("result", static_cast<int>(MOJO_RESULT_OK));
  result.Set("handle0", AllocatePipeId(std::move(pipe.handle0), pipe_0_id));
  result.Set("handle1", AllocatePipeId(std::move(pipe.handle1), pipe_1_id));
  return base::Value(std::move(result));
}

base::Value MojoFacade::HandleMojoHandleWriteMessage(
    const base::DictValue& args) {
  std::optional<int> pipe_id = FindIntOrDoubleAsInt(args, "handle");
  const base::ListValue* handles_list = args.FindList("handles");
  const std::string* buffer = args.FindString("buffer");
  if (!pipe_id.has_value() || !handles_list || !buffer) {
    return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
  }

  mojo::MessagePipeHandle pipe = GetPipeFromId(*pipe_id);
  std::optional<std::vector<uint8_t>> bytes = base::Base64Decode(*buffer);
  if (!pipe.is_valid() || !bytes.has_value()) {
    return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
  }

  int flags = MOJO_WRITE_MESSAGE_FLAG_NONE;

  std::vector<mojo::ScopedMessagePipeHandle> handles;
  handles.reserve(handles_list->size());
  for (const base::Value& item : *handles_list) {
    std::optional<int> handle_id = FindIntOrDoubleAsInt(item);
    if (!handle_id.has_value()) {
      return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
    }
    handles.push_back(TakePipeFromId(*handle_id));
  }

  MojoResult result = mojo::WriteMessageRaw(
      pipe, bytes->data(), bytes->size(),
      reinterpret_cast<MojoHandle*>(handles.data()), handles.size(), flags);
  for (auto& handle : handles) {
    std::ignore = handle.release();
  }
  return base::Value(static_cast<int>(result));
}

base::Value MojoFacade::ReadMessageFromPipe(int pipe_id) {
  mojo::MessagePipeHandle pipe = GetPipeFromId(pipe_id);
  WebUIMojoActions mojo_outcome = WebUIMojoActions::kFailure;
  if (!pipe.is_valid()) {
    RecordWebUIMojoActionOutcome("MojoHandle.readMessage", mojo_outcome);
    base::DictValue result;
    result.Set("result", static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
    return base::Value(std::move(result));
  }

  int flags = MOJO_READ_MESSAGE_FLAG_NONE;

  std::vector<uint8_t> bytes;
  std::vector<mojo::ScopedHandle> handles;
  MojoResult mojo_result = mojo::ReadMessageRaw(pipe, &bytes, &handles, flags);

  base::DictValue result;
  if (mojo_result == MOJO_RESULT_OK) {
    mojo_outcome = WebUIMojoActions::kSuccess;
    base::ListValue handles_list;
    for (uint32_t i = 0; i < handles.size(); i++) {
      handles_list.Append(AllocatePipeId(mojo::ScopedMessagePipeHandle(
          mojo::MessagePipeHandle(handles[i].release().value()))));
    }
    result.Set("handles", std::move(handles_list));

    base::ListValue buffer;
    for (uint32_t i = 0; i < bytes.size(); i++) {
      buffer.Append(bytes[i]);
    }
    result.Set("buffer", std::move(buffer));
  }
  result.Set("result", static_cast<int>(mojo_result));
  RecordWebUIMojoActionOutcome("MojoHandle.readMessage", mojo_outcome);
  return base::Value(std::move(result));
}

void MojoFacade::ArmOnNotifyWatcher(int watch_id) {
  auto watcher_it = watchers_.find(watch_id);
  if (watcher_it == watchers_.end()) {
    return;
  }
  watcher_it->second->ArmOrNotify();
}

void MojoFacade::OnWatcherCallback(int callback_id,
                                   int watch_id,
                                   int pipe_id,
                                   MojoResult result) {
  WebFrame* main_frame = GetMainWebFrame();
  if (!main_frame) {
    return;
  }

  base::DictValue params;
  params.Set("callbackId", callback_id);
  params.Set("result", static_cast<int>(result));

  std::u16string script;
  if (result == MOJO_RESULT_OK) {
    params.Set("pipeId", pipe_id);
    params.Set("readResult", ReadMessageFromPipe(pipe_id));
    script =
        u"Mojo.internal.fetchNextMessageFromNative(pipeId, readResult); "
        u"Mojo.internal.watchCallbacksHolder.callCallback(callbackId, result);";
  } else {
    script =
        u"Mojo.internal.watchCallbacksHolder.callCallback(callbackId, result);";
  }

  auto callback = base::BindOnce(
      [](base::WeakPtr<MojoFacade> facade, int watch_id, MojoResult mojo_res,
         const base::Value*, NSError*) {
        if (facade && mojo_res == MOJO_RESULT_OK) {
          facade->ArmOnNotifyWatcher(watch_id);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), watch_id, result);

  main_frame->ExecuteAsyncJavaScript(script, params, std::move(callback));
}

base::Value MojoFacade::HandleMojoHandleWatch(const base::DictValue& args) {
  std::optional<int> pipe_id = FindIntOrDoubleAsInt(args, "handle");
  std::optional<int> signals = FindIntOrDoubleAsInt(args, "signals");
  std::optional<int> callback_id = FindIntOrDoubleAsInt(args, "callbackId");
  if (!pipe_id.has_value() || !signals.has_value() ||
      !callback_id.has_value()) {
    return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
  }

  mojo::MessagePipeHandle pipe = GetPipeFromId(*pipe_id);
  if (!pipe.is_valid()) {
    return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
  }

  const int watch_id = ++last_watch_id_;

  // Note: base::Unretained() is safe because `this` owns all the watchers.
  auto callback = base::BindRepeating(&MojoFacade::OnWatcherCallback,
                                      base::Unretained(this), *callback_id,
                                      watch_id, *pipe_id);

  auto watcher = std::make_unique<mojo::SimpleWatcher>(
      FROM_HERE, mojo::SimpleWatcher::ArmingPolicy::MANUAL);

  if (watcher->Watch(pipe, *signals, callback) != MOJO_RESULT_OK) {
    return base::Value(static_cast<int>(MOJO_RESULT_INVALID_ARGUMENT));
  }

  watcher->ArmOrNotify();
  watchers_.insert(std::make_pair(watch_id, std::move(watcher)));
  return base::Value(watch_id);
}

void MojoFacade::HandleMojoWatcherCancel(const base::DictValue& args) {
  std::optional<int> watch_id = FindIntOrDoubleAsInt(args, "watchId");
  if (!watch_id.has_value()) {
    return;
  }
  watchers_.erase(*watch_id);
}

int MojoFacade::AllocatePipeId(mojo::ScopedMessagePipeHandle pipe,
                               std::optional<int> custom_id) {
  int pipe_id = custom_id.value_or(next_pipe_id_--);
  pipes_[pipe_id] = std::move(pipe);
  return pipe_id;
}

mojo::MessagePipeHandle MojoFacade::GetPipeFromId(int id) {
  auto it = pipes_.find(id);
  if (it == pipes_.end()) {
    return {};
  }
  return it->second.get();
}

mojo::ScopedMessagePipeHandle MojoFacade::TakePipeFromId(int id) {
  auto it = pipes_.find(id);
  if (it == pipes_.end()) {
    return {};
  }

  mojo::ScopedMessagePipeHandle pipe = std::move(it->second);
  pipes_.erase(it);
  return pipe;
}

void MojoFacade::WebFrameBecameAvailable(WebFramesManager* web_frames_manager,
                                         WebFrame* web_frame) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  if (!web_frame || !web_frame->IsMainFrame()) {
    return;
  }
  if (!IsAllowedMainFrame(web_frame)) {
    ResetFrameState();
    return;
  }
  if (main_frame_ && main_frame_.get() != web_frame) {
    ResetFrameState();
  }
  main_frame_ = web_frame->AsWeakPtr();
}

void MojoFacade::WebFrameBecameUnavailable(WebFramesManager* web_frames_manager,
                                           const std::string& frame_id,
                                           bool removing_all_frames) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  if (main_frame_ && main_frame_->GetFrameId() == frame_id) {
    ResetFrameState();
  }
}

void MojoFacade::DidFinishNavigation(WebState* web_state,
                                     NavigationContext* navigation_context) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  DCHECK_EQ(web_state_, web_state);
  if (!navigation_context->HasCommitted() ||
      navigation_context->IsSameDocument()) {
    return;
  }
  ResetMojoState();
}

void MojoFacade::PageLoaded(WebState* web_state,
                            PageLoadCompletionStatus load_completion_status) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  DCHECK_EQ(web_state_, web_state);
  if (load_completion_status != PageLoadCompletionStatus::SUCCESS ||
      !GetMainWebFrame()) {
    return;
  }

  WebState::InterfaceBinder* interface_binder =
      web_state_->GetInterfaceBinderForMainFrame();
  if (interface_binder && interface_binder->HasRegisteredInterfaces()) {
    AwaitNextMessage();
  }
}

void MojoFacade::WebStateDestroyed(WebState* web_state) {
  DCHECK_CURRENTLY_ON(WebThread::UI);
  DCHECK_EQ(web_state_, web_state);

  ResetFrameState();
  web_state_->GetPageWorldWebFramesManager()->RemoveObserver(this);
  web_state_->RemoveObserver(this);
  web_state_ = nullptr;
}
}  // namespace web
