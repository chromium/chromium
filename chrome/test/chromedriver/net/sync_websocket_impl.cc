// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/sync_websocket_impl.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/test/chromedriver/net/cdp_session_demux.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "net/base/net_errors.h"
#include "net/url_request/url_request_context_getter.h"
#include "url/gurl.h"

SyncWebSocketImpl::SyncWebSocketImpl(
    net::URLRequestContextGetter* context_getter)
    : core_(new Core(context_getter)) {
  core_->SetNotificationCallback(base::BindRepeating(
      &SyncWebSocketImpl::SendNotification, weak_factory_.GetWeakPtr()));
  abort_handle_ = base::MakeRefCounted<ReceiveAbortHandle>(
      base::BindRepeating(&Core::Abort, core_));
}

SyncWebSocketImpl::~SyncWebSocketImpl() {
  // The IO thread deletes `core_` later, and the WebSocket can receive
  // messages until then. Remove the CDP session handlers now. Thus the IO
  // thread finds no handler for a new message, and the bound state of the
  // callbacks is destroyed on this thread.
  core_->ClearCdpSessionHandlers();
  // The abort callbacks that other threads hold do nothing from now on, and
  // they do not keep `core_` alive.
  abort_handle_->Detach();
}

bool SyncWebSocketImpl::IsConnected() {
  return core_->IsConnected();
}

bool SyncWebSocketImpl::Connect(const GURL& url) {
  return core_->Connect(url);
}

bool SyncWebSocketImpl::Send(const std::string& message) {
  return core_->Send(message);
}

void SyncWebSocketImpl::PostMessage(std::string message) {
  core_->PostMessage(std::move(message));
}

SyncWebSocket::PostMessageCallback SyncWebSocketImpl::GetPostMessageCallback() {
  return core_->GetPostMessageCallback();
}

SyncWebSocket::StatusCode SyncWebSocketImpl::ReceiveNextMessage(
    std::string* message, const Timeout& timeout) {
  return core_->ReceiveNextMessage(message, timeout);
}

bool SyncWebSocketImpl::HasNextMessage() {
  return core_->HasNextMessage();
}

void SyncWebSocketImpl::SetNotificationCallback(
    base::RepeatingClosure callback) {
  notify_ = std::move(callback);
}

void SyncWebSocketImpl::RegisterCdpSessionHandler(std::string cdp_session_id,
                                                  MessageCallback callback) {
  core_->RegisterCdpSessionHandler(std::move(cdp_session_id),
                                   std::move(callback));
}

void SyncWebSocketImpl::UnregisterCdpSessionHandler(
    const std::string& cdp_session_id) {
  core_->UnregisterCdpSessionHandler(cdp_session_id);
}

base::RepeatingClosure SyncWebSocketImpl::GetAbortCallback() {
  return abort_handle_->GetCallback();
}

void SyncWebSocketImpl::SendNotification() {
  if (notify_) {
    notify_.Run();
  }
}

SyncWebSocketImpl::Core::Core(net::URLRequestContextGetter* context_getter)
    : context_getter_(context_getter),
      is_connected_(false),
      on_update_event_(&lock_),
      owning_sequence_(base::SequencedTaskRunner::GetCurrentDefault()) {
  io_weak_this_ = io_weak_factory_.GetWeakPtr();
}

bool SyncWebSocketImpl::Core::IsConnected() {
  base::AutoLock lock(lock_);
  return is_connected_ && !aborted_;
}

bool SyncWebSocketImpl::Core::Connect(const GURL& url) {
  bool success = false;
  base::WaitableEvent event(base::WaitableEvent::ResetPolicy::AUTOMATIC,
                            base::WaitableEvent::InitialState::NOT_SIGNALED);
  // Connect with retries. The retry timeout starts at 4 seconds, with
  // exponential backoff, up to 16 seconds. The maximum total wait time is
  // about 30 seconds. (Normally, a successful connection takes only a few
  // milliseconds on Linux and Mac, but around 2 seconds for Windows 10.)
  // See https://crbug.com/chromedriver/3301 for Windows 10 startup times
  const int kMaxTimeout = 16;
  for (int timeout = 4; timeout <= kMaxTimeout; timeout *= 2) {
    context_getter_->GetNetworkTaskRunner()->PostTask(
        FROM_HERE, base::BindOnce(&SyncWebSocketImpl::Core::ConnectOnIO, this,
                                  url, &success, &event));
    if (event.TimedWait(base::Seconds(timeout)))
      break;
    LOG(WARNING) << "Timed out connecting to Chrome, "
                 << (timeout < kMaxTimeout ? "retrying..." : "giving up.");
  }
  if (!success) {
    // Make sure the underlying connection is closed before we return, otherwise
    // it might try to set event or success flag after they have already gone
    // out of scope.
    context_getter_->GetNetworkTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&SyncWebSocketImpl::Core::CloseOnIO, this, &event));
    event.Wait();
    return false;
  }
  return success;
}

bool SyncWebSocketImpl::Core::Send(const std::string& message) {
  bool success = false;
  base::WaitableEvent event(base::WaitableEvent::ResetPolicy::AUTOMATIC,
                            base::WaitableEvent::InitialState::NOT_SIGNALED);
  context_getter_->GetNetworkTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&SyncWebSocketImpl::Core::SendOnIO, this,
                                message, &success, &event));
  event.Wait();
  return success;
}

void SyncWebSocketImpl::Core::PostMessage(std::string message) {
  context_getter_->GetNetworkTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&SyncWebSocketImpl::Core::PostedSendOnIO,
                                io_weak_this_, std::move(message)));
}

SyncWebSocket::PostMessageCallback
SyncWebSocketImpl::Core::GetPostMessageCallback() {
  // The IO thread checks the weak pointer. A write that the IO thread runs
  // after the destruction of this object does nothing.
  return base::BindPostTask(
      context_getter_->GetNetworkTaskRunner(),
      base::BindRepeating(&SyncWebSocketImpl::Core::PostedSendOnIO,
                          io_weak_this_));
}

SyncWebSocket::StatusCode SyncWebSocketImpl::Core::ReceiveNextMessage(
    std::string* message,
    const Timeout& timeout) {
  base::AutoLock lock(lock_);
  while (received_queue_.empty() && is_connected_ && !aborted_) {
    base::TimeDelta next_wait = timeout.GetRemainingTime();
    if (next_wait <= base::TimeDelta())
      return SyncWebSocket::StatusCode::kTimeout;
    on_update_event_.TimedWait(next_wait);
  }
  if (!is_connected_ || aborted_) {
    return SyncWebSocket::StatusCode::kDisconnected;
  }
  *message = received_queue_.front();
  received_queue_.pop_front();

  return SyncWebSocket::StatusCode::kOk;
}

bool SyncWebSocketImpl::Core::HasNextMessage() {
  base::AutoLock lock(lock_);
  return !aborted_ && !received_queue_.empty();
}

void SyncWebSocketImpl::Core::RegisterCdpSessionHandler(
    std::string cdp_session_id,
    SyncWebSocket::MessageCallback callback) {
  demux_.RegisterHandler(std::move(cdp_session_id), std::move(callback));
}

void SyncWebSocketImpl::Core::UnregisterCdpSessionHandler(
    const std::string& cdp_session_id) {
  demux_.UnregisterHandler(cdp_session_id);
}

void SyncWebSocketImpl::Core::ClearCdpSessionHandlers() {
  demux_.ClearHandlers();
}

void SyncWebSocketImpl::Core::Abort() {
  base::AutoLock lock(lock_);
  aborted_ = true;
  on_update_event_.Signal();
}

// TODO(johnchen) : Send messages with negative command ids to client.
// https://crrev.com/c/1745493 is a pending CL that does this
void SyncWebSocketImpl::Core::OnMessageReceived(std::string message) {
  // Parse the message before taking `lock_`, so that the owning thread does
  // not wait for the JSON parser.
  if (demux_.Route(message) != CdpSessionDemux::Recipient::kChromeDriver) {
    // Either a CDP session handler has the message now, or the message is a
    // response to a command of a remote client. Do not add the message to
    // `received_queue_` and do not wake the owning thread.
    return;
  }

  base::AutoLock lock(lock_);

  bool notification_is_needed = received_queue_.empty();
  received_queue_.push_back(std::move(message));
  on_update_event_.Signal();

  // The notification can be emitted sporadically but we explicitly allow this.
  if (notification_is_needed && notify_) {
    owning_sequence_->PostTask(FROM_HERE, notify_);
  }
}

void SyncWebSocketImpl::Core::OnClose() {
  base::AutoLock lock(lock_);
  is_connected_ = false;
  on_update_event_.Signal();
  if (notify_) {
    owning_sequence_->PostTask(FROM_HERE, notify_);
  }
}

void SyncWebSocketImpl::Core::SetNotificationCallback(
    base::RepeatingClosure callback) {
  base::AutoLock lock(lock_);
  notify_ = std::move(callback);
}

SyncWebSocketImpl::Core::~Core() = default;

void SyncWebSocketImpl::Core::ConnectOnIO(
    const GURL& url,
    bool* success,
    base::WaitableEvent* event) {
  {
    base::AutoLock lock(lock_);
    received_queue_.clear();
  }
  // If this is a retry to connect, there is a chance that the original attempt
  // to connect has succeeded after the retry was initiated, so double check if
  // we are already connected. The is_connected_ flag is only set on the I/O
  // thread, so no additional synchronization is needed to check it here.
  // Note: If is_connected_ is true, both |success| and |event| may point to
  // stale memory, so don't use either parameters before returning.
  if (socket_ && is_connected_)
    return;
  socket_ = std::make_unique<WebSocket>(url, this);
  socket_->Connect(base::BindOnce(
      &SyncWebSocketImpl::Core::OnConnectCompletedOnIO, this, success, event));
}

void SyncWebSocketImpl::Core::OnConnectCompletedOnIO(
    bool* success,
    base::WaitableEvent* event,
    int error) {
  *success = (error == net::OK);
  if (*success) {
    base::AutoLock lock(lock_);
    is_connected_ = true;
  }
  event->Signal();
}

void SyncWebSocketImpl::Core::SendOnIO(
    const std::string& message,
    bool* success,
    base::WaitableEvent* event) {
  *success = socket_->Send(message);
  event->Signal();
}

void SyncWebSocketImpl::Core::PostedSendOnIO(std::string message) {
  // Do not use IsConnected() here. A later CL adds a second condition to it,
  // and that condition must not stop the posted writes.
  bool is_connected = false;
  {
    base::AutoLock lock(lock_);
    is_connected = is_connected_;
  }
  if (!socket_ || !is_connected) {
    return;
  }
  if (!socket_->Send(message)) {
    LOG(WARNING) << "Unable to send the posted message";
  }
}

void SyncWebSocketImpl::Core::OnDestruct() const {
  scoped_refptr<base::SingleThreadTaskRunner> network_task_runner =
      context_getter_->GetNetworkTaskRunner();
  if (network_task_runner->BelongsToCurrentThread())
    delete this;
  else
    network_task_runner->DeleteSoon(FROM_HERE, this);
}

void SyncWebSocketImpl::Core::CloseOnIO(base::WaitableEvent* event) {
  socket_.reset();
  event->Signal();
}
