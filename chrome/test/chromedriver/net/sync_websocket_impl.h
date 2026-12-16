// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_IMPL_H_
#define CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_IMPL_H_

#include <list>
#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/sequenced_task_runner_helpers.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/test/chromedriver/net/cdp_session_demux.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"
#include "chrome/test/chromedriver/net/websocket.h"

namespace base {
class WaitableEvent;
}

namespace net {
class URLRequestContextGetter;
}

class GURL;

class SyncWebSocketImpl : public SyncWebSocket {
 public:
  explicit SyncWebSocketImpl(net::URLRequestContextGetter* context_getter);
  ~SyncWebSocketImpl() override;

  void SetId(const std::string& socket_id) override {}
  // Overridden from SyncWebSocket:
  bool IsConnected() override;
  bool Connect(const GURL& url) override;
  bool Send(const std::string& message) override;
  void PostMessage(std::string message) override;
  PostMessageCallback GetPostMessageCallback() override;
  StatusCode ReceiveNextMessage(std::string* message,
                                const Timeout& timeout) override;
  bool HasNextMessage() override;

  // Set the callback to be executed if there any messages available.
  // The callback is called in the thread where the socket was created.
  // Sporadic calls of the callback are permitted.
  void SetNotificationCallback(base::RepeatingClosure callback) override;

  void RegisterCdpSessionHandler(std::string cdp_session_id,
                                 MessageCallback callback) override;
  void UnregisterCdpSessionHandler(const std::string& cdp_session_id) override;
  base::RepeatingClosure GetAbortCallback() override;

  void SendNotification();

 private:
  struct CoreTraits;
  class Core : public WebSocketListener,
               public base::RefCountedThreadSafe<Core, CoreTraits> {
   public:
    explicit Core(net::URLRequestContextGetter* context_getter);

    bool IsConnected();
    bool Connect(const GURL& url);
    bool Send(const std::string& message);
    // Posts the write to the IO thread. Does not wait for the IO thread.
    void PostMessage(std::string message);
    // Returns a thread-safe callback that posts a write to the IO thread.
    SyncWebSocket::PostMessageCallback GetPostMessageCallback();
    SyncWebSocket::StatusCode ReceiveNextMessage(
        std::string* message,
        const Timeout& timeout);
    bool HasNextMessage();

    void RegisterCdpSessionHandler(std::string cdp_session_id,
                                   SyncWebSocket::MessageCallback callback);
    void UnregisterCdpSessionHandler(const std::string& cdp_session_id);
    void ClearCdpSessionHandlers();
    // Thread-safe.
    void Abort();

    // Overriden from WebSocketListener:
    void OnMessageReceived(std::string message) override;
    void OnClose() override;

    void SetNotificationCallback(base::RepeatingClosure callback);

   private:
    friend class base::RefCountedThreadSafe<Core, CoreTraits>;
    friend class base::DeleteHelper<Core>;
    friend struct CoreTraits;

    ~Core() override;

    void ConnectOnIO(const GURL& url,
                     bool* success,
                     base::WaitableEvent* event);
    void OnConnectCompletedOnIO(bool* connected,
                                base::WaitableEvent* event,
                                int error);
    void SendOnIO(const std::string& message,
                  bool* result,
                  base::WaitableEvent* event);
    // Writes a message that PostMessage() or the callback of
    // GetPostMessageCallback() posted.
    void PostedSendOnIO(std::string message);
    void CloseOnIO(base::WaitableEvent* event);

    // OnDestruct is meant to ensure deletion on the IO thread.
    void OnDestruct() const;

    scoped_refptr<net::URLRequestContextGetter> context_getter_;

    // Only accessed on IO thread.
    std::unique_ptr<WebSocket> socket_;

    base::Lock lock_;

    // Protected by |lock_|.
    bool is_connected_;

    // Protected by `lock_`.
    // Abort() sets this flag. The flag is never reset.
    bool aborted_ = false;

    // Routes the messages of the registered CDP sessions to their handlers.
    CdpSessionDemux demux_;

    // Protected by |lock_|.
    std::list<std::string> received_queue_;

    // Protected by |lock_|.
    // Signaled when the socket closes or a message is received.
    base::ConditionVariable on_update_event_;

    // Protected by |lock_|.
    // Notifies that the queue is not empty.
    base::RepeatingClosure notify_;

    // Sequence where the instance was created.
    // The notifications about new data are emitted in this sequence.
    scoped_refptr<base::SequencedTaskRunner> owning_sequence_;

    // Weak pointer for the posted writes. It is dereferenced and invalidated
    // only on the IO thread.
    base::WeakPtr<Core> io_weak_this_;
    base::WeakPtrFactory<Core> io_weak_factory_{this};
  };

  scoped_refptr<Core> core_;

  // Lets other threads abort ReceiveNextMessage() while this object exists.
  scoped_refptr<ReceiveAbortHandle> abort_handle_;

  // Notifies that the queue is not empty.
  // Always called in the owning sequence.
  base::RepeatingClosure notify_;

  // WeakPtrFactory must be the last member to be destroyed first.
  // Then all the messages dispatched from the IO thread will be ignored
  // after the instance end of life.
  base::WeakPtrFactory<SyncWebSocketImpl> weak_factory_{this};
};

struct SyncWebSocketImpl::CoreTraits {
  static void Destruct(const SyncWebSocketImpl::Core* core) {
    core->OnDestruct();
  }
};

#endif  // CHROME_TEST_CHROMEDRIVER_NET_SYNC_WEBSOCKET_IMPL_H_
