// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/base/winsock_util.h"

#include <winsock2.h>

#include <stddef.h>

#include <algorithm>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "base/metrics/field_trial_params.h"
#include "net/base/features.h"

namespace net {

namespace {

template <typename ConnectFn, typename GetLastErrorFn>
int ConnectWithRandomPortRetryImpl(bool retry_on_nobufs,
                                   ConnectFn connect_fn,
                                   GetLastErrorFn get_last_error) {
  size_t remaining_attempts =
      (retry_on_nobufs &&
       base::FeatureList::IsEnabled(features::kRetryRandomPortConnectWin))
          ? std::max<size_t>(
                1, features::kRetryRandomPortConnectWinMaxAttempts.Get())
          : 1;
  while (true) {
    int rv = connect_fn();
    --remaining_attempts;
    if (rv != 0 && remaining_attempts > 0 && get_last_error() == WSAENOBUFS) {
      continue;
    }
    return rv;
  }
}

}  // namespace

bool ResetEventIfSignaled(WSAEVENT hEvent) {
  DWORD wait_rv = WaitForSingleObject(hEvent, 0);
  if (wait_rv == WAIT_TIMEOUT)
    return false;  // The event object is not signaled.
  DCHECK_EQ(wait_rv, static_cast<DWORD>(WAIT_OBJECT_0));
  BOOL ok = WSAResetEvent(hEvent);
  DCHECK(ok);
  return true;
}

int ConnectWithRandomPortRetry(SOCKET socket,
                               const sockaddr* addr,
                               int addr_len,
                               bool retry_on_nobufs) {
  return ConnectWithRandomPortRetryImpl(
      retry_on_nobufs, [&] { return connect(socket, addr, addr_len); },
      [] { return WSAGetLastError(); });
}

int ConnectWithRandomPortRetryForTesting(
    bool retry_on_nobufs,
    base::FunctionRef<int()> connect_fn,
    base::FunctionRef<int()> get_last_error) {
  return ConnectWithRandomPortRetryImpl(retry_on_nobufs, connect_fn,
                                        get_last_error);
}

}  // namespace net
