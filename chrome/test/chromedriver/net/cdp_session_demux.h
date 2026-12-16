// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_NET_CDP_SESSION_DEMUX_H_
#define CHROME_TEST_CHROMEDRIVER_NET_CDP_SESSION_DEMUX_H_

#include <map>
#include <string>

#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"

namespace internal {

// The data that DetermineRecipient() reads from a CDP message.
struct RecipientInfo {
  // False only if the message is a response to a command that a remote client
  // sent.
  bool send_to_chromedriver = true;
  // The value of "sessionId". Empty if the message has no "sessionId".
  std::string cdp_session_id;
};

// Reads "id" and "sessionId" from the CDP `message`.
RecipientInfo DetermineRecipient(const std::string& message);

}  // namespace internal

// Demultiplexes the incoming CDP messages by "sessionId". The transport reader
// thread calls Route() for each message. All methods are thread-safe.
class CdpSessionDemux {
 public:
  enum class Recipient {
    // The owning thread reads the message with ReceiveNextMessage().
    kChromeDriver,
    // A registered handler received the message.
    kCdpSessionHandler,
    // Nobody. The message is a response to a command of a remote client.
    kNone,
  };

  CdpSessionDemux();
  CdpSessionDemux(const CdpSessionDemux&) = delete;
  CdpSessionDemux& operator=(const CdpSessionDemux&) = delete;
  ~CdpSessionDemux();

  // Registers `callback` for `cdp_session_id`. `cdp_session_id` must not be
  // empty and `callback` must not be null. A second registration for the same
  // id replaces the first callback.
  void RegisterHandler(std::string cdp_session_id,
                       SyncWebSocket::MessageCallback callback);
  void UnregisterHandler(const std::string& cdp_session_id);
  // Removes all handlers. After this call Route() gives no message to a
  // handler, until a new registration. The method destroys the callbacks on
  // the calling thread, after the release of the lock.
  void ClearHandlers();

  // Determines the recipient of `message`. If a handler is registered for the
  // "sessionId" of the message, the method moves `message` into the handler
  // and returns kCdpSessionHandler.
  //
  // The method runs the handler without the lock. Thus, a call of the handler
  // can be in progress when UnregisterHandler() returns.
  Recipient Route(std::string& message);

 private:
  base::Lock lock_;
  std::map<std::string, SyncWebSocket::MessageCallback> handlers_
      GUARDED_BY(lock_);
};

#endif  // CHROME_TEST_CHROMEDRIVER_NET_CDP_SESSION_DEMUX_H_
