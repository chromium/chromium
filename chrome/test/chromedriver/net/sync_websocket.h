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

  virtual ~SyncWebSocket() = default;

  virtual void SetId(const std::string& socket_id) {}

  // Return true if connected, otherwise return false.
  virtual bool IsConnected() = 0;

  // Connects to the WebSocket server. Returns true on success.
  virtual bool Connect(const GURL& url) = 0;

  // Sends message. Returns true on success.
  virtual bool Send(const std::string& message) = 0;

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
};

#endif  // CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_H_
