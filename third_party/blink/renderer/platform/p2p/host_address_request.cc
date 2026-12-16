// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/p2p/host_address_request.h"

#include <optional>
#include <utility>

#include "base/feature_list.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "components/webrtc/net_address_utils.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/address_family.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/platform/p2p/socket_dispatcher.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

P2PAsyncAddressResolver::P2PAsyncAddressResolver(
    scoped_refptr<P2PSocketDispatcher> dispatcher)
    : dispatcher_(std::move(dispatcher)), state_(kStateCreated) {}

P2PAsyncAddressResolver::~P2PAsyncAddressResolver() {
  DCHECK(state_ == kStateCreated || state_ == kStateFinished);
}

void P2PAsyncAddressResolver::Start(const webrtc::SocketAddress& host_name,
                                    std::optional<int> address_family,
                                    DoneCallback done_callback) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  DCHECK_EQ(kStateCreated, state_);
  DCHECK(dispatcher_);

  state_ = kStateSent;
  done_callback_ = std::move(done_callback);
  bool enable_mdns = base::FeatureList::IsEnabled(
      blink::features::kWebRtcHideLocalIpsWithMdns);

  std::optional<net::AddressFamily> family = std::nullopt;
  if (address_family.has_value()) {
    family = net::ToAddressFamily(*address_family);
  }

  auto socket_manager = dispatcher_->GetP2PSocketManager();
  dispatcher_.reset();
  if (!socket_manager) {
    // The context is gone. Report the failure asynchronously: callers do not
    // expect `done_callback` to run before this function returns.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, blink::BindOnce(&P2PAsyncAddressResolver::OnResponse,
                                   scoped_refptr<P2PAsyncAddressResolver>(this),
                                   Vector<net::IPAddress>()));
    return;
  }

  // If the P2PSocketManager is disconnected with the request in flight, e.g.
  // because the network service crashes, the reply callback is dropped without
  // being run. Treat that as a failed resolution rather than leaving the caller
  // waiting. Like a reply, a dropped reply callback is handed back to the
  // sequence that made the call by mojo::SharedRemote, so the failure is
  // reported on the sequence that `OnResponse()` expects.
  socket_manager->GetHostAddress(
      String(host_name.hostname()), family, enable_mdns,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          blink::BindOnce(&P2PAsyncAddressResolver::OnResponse,
                          scoped_refptr<P2PAsyncAddressResolver>(this)),
          Vector<net::IPAddress>()));
}

void P2PAsyncAddressResolver::Cancel() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

  if (state_ != kStateFinished)
    state_ = kStateFinished;

  done_callback_.Reset();
}

void P2PAsyncAddressResolver::OnResponse(
    const Vector<net::IPAddress>& addresses) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (state_ == kStateSent) {
    state_ = kStateFinished;
    std::move(done_callback_).Run(addresses);
  }
}

}  // namespace blink
