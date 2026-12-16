// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_H_
#define CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_H_

#include <string>

#include "base/functional/callback.h"

class GURL;
class Timeout;

// Proxy for using a WebSocket running on a background thread synchronously.
class SyncWebSocket {
 public:
  enum class StatusCode { kOk = 0, kTimeout, kDisconnected };

  // Receives one raw CDP message. The transport runs the callback on its
  // reader thread. The callback must be thread-safe and must not block.
  using MessageCallback = base::RepeatingCallback<void(std::string)>;

  // Enqueues one message for writing. The callback is thread-safe. It does
  // nothing after the transport stops.
  using PostMessageCallback = base::RepeatingCallback<void(std::string)>;

  virtual ~SyncWebSocket() = default;

  virtual void SetId(const std::string& socket_id) {}

  // Return true if connected, otherwise return false.
  virtual bool IsConnected() = 0;

  // Connects to the WebSocket server. Returns true on success.
  virtual bool Connect(const GURL& url) = 0;

  // Sends message. Returns true on success.
  virtual bool Send(const std::string& message) = 0;

  // Enqueues `message` for writing on the transport thread. Does not wait for
  // the transport thread. Call this method on the thread that owns the socket,
  // after a successful Connect(). Before Connect() a transport can drop the
  // message.
  // Use GetPostMessageCallback() to write from a different thread.
  //
  // The default implementation does nothing.
  virtual void PostMessage(std::string message);

  // Returns a thread-safe callback that enqueues a message for writing. The
  // callback holds a weak reference to the writer, which the transport thread
  // checks. A write that arrives after the shutdown does nothing.
  //
  // Call this method on the thread that owns the socket, after a successful
  // Connect(). The pipe transports start their writer thread in Connect(). A
  // callback that they return before Connect() drops each message, also after
  // Connect().
  //
  // The default implementation returns a callback that does nothing.
  virtual PostMessageCallback GetPostMessageCallback();

  // Receives next message and modifies the message on success. Returns
  // StatusCode::kTimedout if no message is received within |timeout|.
  // Returns StatusCode::kDisconnected if the socket is closed.
  virtual StatusCode ReceiveNextMessage(
      std::string* message,
      const Timeout& timeout) = 0;

  // Returns whether there are any messages that have been received and not yet
  // handled by ReceiveNextMessage.
  virtual bool HasNextMessage() = 0;

  // Set the callback to be executed if there any messages available.
  // The callback is called in the thread where the socket was created.
  // Sporadic calls of the callback are permitted.
  virtual void SetNotificationCallback(base::RepeatingClosure callback) {}

  // Routes each incoming message with "sessionId" equal to `cdp_session_id` to
  // `callback`. ReceiveNextMessage() does not return these messages, and they
  // do not wake the owning thread.
  //
  // Call this method on the thread that owns the socket. `cdp_session_id` must
  // not be empty and `callback` must not be null. A second registration for
  // the same id replaces the first callback.
  //
  // The reader thread runs `callback` without a lock. After
  // UnregisterCdpSessionHandler() or the destructor of the socket returns,
  // the reader thread finds no handler for a new message. But a call of
  // `callback` for a message that the reader thread already examined can
  // still start or be in progress. Thus, the state that `callback` uses must
  // stay valid during such a call. For example, bind a ref-counted object, or
  // post a task to a WeakPtr.
  //
  // The default implementation does nothing.
  virtual void RegisterCdpSessionHandler(std::string cdp_session_id,
                                         MessageCallback callback);

  // Removes the handler that RegisterCdpSessionHandler() added. Call this
  // method on the thread that owns the socket. See RegisterCdpSessionHandler()
  // for the calls of the callback that are in progress.
  //
  // The default implementation does nothing.
  virtual void UnregisterCdpSessionHandler(const std::string& cdp_session_id);

  // Returns a thread-safe callback that aborts the socket. The abort sets the
  // closed flag and wakes the thread that waits in ReceiveNextMessage(). After
  // the abort, ReceiveNextMessage() returns StatusCode::kDisconnected, and
  // IsConnected() and HasNextMessage() return false. The messages that are in
  // the queue at that time are not available.
  //
  // The callback does nothing after the destruction of the socket. Call this
  // method on the thread that owns the socket. The socket has no direct abort
  // method: the thread that owns the socket is the thread that waits, so the
  // abort always comes from a different thread.
  //
  // The default implementation returns a callback that does nothing.
  virtual base::RepeatingClosure GetAbortCallback();
};

#endif  // CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_H_
