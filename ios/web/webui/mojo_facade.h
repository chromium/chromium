// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_WEBUI_MOJO_FACADE_H_
#define IOS_WEB_WEBUI_MOJO_FACADE_H_

#import <Foundation/Foundation.h>

#include <limits>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "ios/web/public/js_messaging/web_frame.h"
#include "ios/web/public/js_messaging/web_frames_manager.h"
#include "ios/web/public/web_state_observer.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "url/origin.h"

namespace web {

class WebState;

// Facade class for main-frame Mojo communication. All inputs and outputs use
// structured JavaScript values. Must be created, used, and destroyed on the UI
// thread.
class MojoFacade : public web::WebStateObserver,
                   public web::WebFramesManager::Observer {
 public:
  // Returns true if `origin` is a valid allowed origin for `MojoFacade`
  // (non-opaque and not `file:`, since all local `file:///` URLs collapse to a
  // single shared `url::Origin`).
  static bool IsValidAllowedOrigin(const url::Origin& origin);

  // Constructs MojoFacade. The calling code must retain ownership of
  // `web_state`, which cannot be null. `allowed_origin` must satisfy
  // `IsValidAllowedOrigin()`.
  MojoFacade(WebState* web_state, url::Origin allowed_origin);
  ~MojoFacade() override;

  // Returns the single origin this facade is allowed to communicate with.
  const url::Origin& allowed_origin() const { return allowed_origin_; }

  // A listener that polls for messages from a content page to be processed by
  // Mojo.
  void AwaitNextMessage();

 private:
  friend class MojoFacadeTest;

  // Handles Mojo message received from the main frame and invokes `completion`
  // with `message_id` and the structured `base::Value` response (or a NONE
  // value if no response value is produced). Returns early without invoking
  // `completion` if no allowed main frame is attached or `web_state_` is being
  // destroyed. Every message must have "name" and "args" keys, where "name" is
  // a string representing the name of Mojo message and "args" is a dictionary
  // with arguments specific for each message name.
  // Supported message names with their handler methods in parenthesis:
  //   Mojo.bindInterface (HandleMojoBindInterface)
  //   MojoHandle.close (HandleMojoHandleClose)
  //   Mojo.createMessagePipe (HandleMojoCreateMessagePipe)
  //   MojoHandle.writeMessage (HandleMojoHandleWriteMessage)
  //   MojoHandle.watch (HandleMojoHandleWatch)
  //   MojoWatcher.cancel (HandleMojoWatcherCancel)
  void HandleMojoMessage(int message_id,
                         const base::DictValue* message,
                         base::OnceCallback<void(int, base::Value)> completion);

  // Callback for AwaitNextMessage completion.
  void OnAwaitNextMessageCompleted(const std::string& web_frame_id,
                                   const base::Value* value,
                                   NSError* error);

  // Connects to specified Mojo interface. Returns MojoResult as a number
  // (MOJO_RESULT_OK on success, MOJO_RESULT_INVALID_ARGUMENT on failure, or
  // MOJO_RESULT_FAILED_PRECONDITION if no main-frame `InterfaceBinder` is
  // active).
  // `args` is a dictionary with the following keys:
  //   - "interfaceName" (a string representing an interface name);
  //   - "requestHandle" (a number representing MojoHandle of the interface
  //     request).
  base::Value HandleMojoBindInterface(const base::DictValue& args);

  // Closes the given handle. `args` is a dictionary which may contain "handle"
  // key, which is a number representing a MojoHandle.
  void HandleMojoHandleClose(const base::DictValue& args);

  // Creates a Mojo message pipe. `args` is unused.
  // Returns a dictionary with the following keys:
  //   - "result" (a number representing MojoResult);
  //   - "handle0" and "handle1" (the numbers representing two endpoints of the
  //     message pipe).
  base::Value HandleMojoCreateMessagePipe(const base::DictValue& args);

  // Writes a message to the message pipe endpoint given by handle. `args` is a
  // dictionary which must contain the following keys:
  //   - "handle" (a number representing MojoHandle, the endpoint to write to);
  //   - "buffer" (a base-64 string representing the message data; may be
  //   empty);
  //   - "handles" (an array representing any handles to attach; handles are
  //     transferred and will no longer be valid; may be empty);
  // Returns MojoResult as a number.
  base::Value HandleMojoHandleWriteMessage(const base::DictValue& args);

  // Reads a message from the given pipe. Used by
  // OnWatcherCallback for pre-reading messages.
  base::Value ReadMessageFromPipe(int pipe_id);

  // Begins watching a handle for signals to be satisfied or unsatisfiable.
  // `args` is a dictionary which must contain the following keys:
  //   - "handle" (a number representing a MojoHandle);
  //   - "signals" (a number representing MojoHandleSignals to watch);
  //   - "callbackId" (a number representing the id which should be passed to
  //     Mojo.internal.signalWatch call).
  // Returns watch id as a positive number (note: 0 indicates failure to create
  // the watcher, distinct from MOJO_RESULT_OK).
  base::Value HandleMojoHandleWatch(const base::DictValue& args);

  // Cancels a handle watch initiated by "MojoHandle.watch". `args` is a
  // dictionary which must contain "watchId" key (a number representing id
  // returned from "MojoHandle.watch").
  void HandleMojoWatcherCancel(const base::DictValue& args);

  // Assigns an integer ID to the given message pipe handle and returns it.
  // Uses `custom_id` if provided, or generates a new unique ID otherwise.
  int AllocatePipeId(mojo::ScopedMessagePipeHandle pipe,
                     std::optional<int> custom_id = std::nullopt);

  // SimpleWatcher callback which notifies us when a handle's watched signals
  // are raised. `callback_id` identifies the JS-side callback registered for
  // this watcher, and `watch_id` identifies the JS-side MojoWatcher responsible
  // for the event. This ultimately invokes the JS-side callback and then
  // re-arms the watcher once the JS has run.
  void OnWatcherCallback(int callback_id,
                         int watch_id,
                         int pipe_id,
                         MojoResult result);

  // Calls ArmOrNotify() for matching watcher.
  void ArmOnNotifyWatcher(int watch_id);

  // Returns the pipe handle associated with `id` in JS, or an invalid handle if
  // no such association exists.
  mojo::MessagePipeHandle GetPipeFromId(int id);

  // Returns the pipe handle associated with `id` in JS, and removes that
  // association, effectively invalidating `id` and taking ownership of the
  // pipe. Returns an invalid pipe if `id` had no associated pipe.
  mojo::ScopedMessagePipeHandle TakePipeFromId(int id);

  // WebStateObserver:
  void DidFinishNavigation(WebState* web_state,
                           NavigationContext* navigation_context) override;
  void PageLoaded(WebState* web_state,
                  PageLoadCompletionStatus load_completion_status) override;
  void WebStateDestroyed(WebState* web_state) override;

  // WebFramesManager::Observer:
  void WebFrameBecameAvailable(WebFramesManager* web_frames_manager,
                               WebFrame* web_frame) override;
  void WebFrameBecameUnavailable(WebFramesManager* web_frames_manager,
                                 const std::string& frame_id,
                                 bool removing_all_frames) override;

  // Returns true if `web_state_` is non-null and not being destroyed.
  bool HasActiveWebState() const;

  // Returns the active main `WebFrame` matching `allowed_origin_`, or `nullptr`
  // if no allowed main frame is attached.
  web::WebFrame* GetMainWebFrame() const;

  // Returns true if `frame` is a main frame whose security origin is a
  // non-opaque, non-`file:` origin matching `allowed_origin_`.
  bool IsAllowedMainFrame(const WebFrame* frame) const;

  // Clears active pipes, watchers, polling state, and pending callbacks.
  void ResetMojoState();

  // Clears `main_frame_` and resets all active Mojo state.
  void ResetFrameState();

  // WebState backing this facade.
  raw_ptr<WebState> web_state_ = nullptr;

  // Allowed origin for this facade.
  const url::Origin allowed_origin_;

  // Weak pointer to the current main WebFrame, populated only when
  // `IsAllowedMainFrame()` succeeds.
  base::WeakPtr<WebFrame> main_frame_;

  // A mapping of integer handles used by JS, to actual pipe handles used with
  // Mojo APIs.
  std::unordered_map<int, mojo::ScopedMessagePipeHandle> pipes_;

  // Counter for generating unique pipe IDs for native-allocated handles,
  // starting at max int and decrementing to avoid collision with JS handle IDs.
  int next_pipe_id_ = std::numeric_limits<int>::max();

  // Id of the last created watch.
  int last_watch_id_ = 0;

  // Currently active watches created through this facade.
  std::map<int, std::unique_ptr<mojo::SimpleWatcher>> watchers_;

  // Indicates whether a message polling request is currently in-flight.
  bool is_awaiting_message_ = false;

  base::WeakPtrFactory<MojoFacade> weak_ptr_factory_{this};
};

}  // namespace web

#endif  // IOS_WEB_WEBUI_MOJO_FACADE_H_
