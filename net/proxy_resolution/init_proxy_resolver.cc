// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/init_proxy_resolver.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "net/base/completion_once_callback.h"
#include "net/base/load_states.h"
#include "net/base/net_errors.h"
#include "net/proxy_resolution/pac_file_decider.h"
#include "net/proxy_resolution/proxy_config_with_annotation.h"
#include "net/proxy_resolution/proxy_resolver.h"
#include "net/proxy_resolution/proxy_resolver_factory.h"

namespace net {

InitProxyResolver::InitProxyResolver() = default;

InitProxyResolver::~InitProxyResolver() = default;

int InitProxyResolver::Start(std::unique_ptr<ProxyResolver>* proxy_resolver,
                             ProxyResolverFactory* proxy_resolver_factory,
                             PacFileFetcher* pac_file_fetcher,
                             DhcpPacFileFetcher* dhcp_pac_file_fetcher,
                             NetLog* net_log,
                             const ProxyConfigWithAnnotation& config,
                             base::TimeDelta wait_delay,
                             CompletionOnceCallback callback) {
  DCHECK_EQ(State::kNone, next_state_);
  proxy_resolver_ = proxy_resolver;
  proxy_resolver_factory_ = proxy_resolver_factory;

  decider_ = std::make_unique<PacFileDecider>(pac_file_fetcher,
                                              dhcp_pac_file_fetcher, net_log);
  decider_->set_quick_check_enabled(quick_check_enabled_);
  config_ = config;
  wait_delay_ = wait_delay;
  callback_ = std::move(callback);

  next_state_ = State::kDecidePacFile;
  return DoLoop(OK);
}

int InitProxyResolver::StartSkipDecider(
    std::unique_ptr<ProxyResolver>* proxy_resolver,
    ProxyResolverFactory* proxy_resolver_factory,
    const ProxyConfigWithAnnotation& effective_config,
    int decider_result,
    const PacFileDataWithSource& script_data,
    CompletionOnceCallback callback) {
  DCHECK_EQ(State::kNone, next_state_);
  proxy_resolver_ = proxy_resolver;
  proxy_resolver_factory_ = proxy_resolver_factory;

  effective_config_ = effective_config;
  script_data_ = script_data;
  callback_ = std::move(callback);

  if (decider_result != OK) {
    return decider_result;
  }

  next_state_ = State::kCreateResolver;
  return DoLoop(OK);
}

const ProxyConfigWithAnnotation& InitProxyResolver::GetEffectiveConfig() const {
  DCHECK_EQ(State::kNone, next_state_);
  return effective_config_;
}

const PacFileDataWithSource& InitProxyResolver::GetScriptData() const {
  DCHECK_EQ(State::kNone, next_state_);
  return script_data_;
}

LoadState InitProxyResolver::GetLoadState() const {
  if (next_state_ == State::kDecidePacFileComplete) {
    // In addition to downloading, this state may also include the stall time
    // after network change events (kDelayAfterNetworkChangesMs).
    return LOAD_STATE_DOWNLOADING_PAC_FILE;
  }
  return LOAD_STATE_RESOLVING_PROXY_FOR_URL;
}

void InitProxyResolver::OnShutdown() {
  if (decider_) {
    decider_->OnShutdown();
  }
}

int InitProxyResolver::DoLoop(int result) {
  DCHECK_NE(next_state_, State::kNone);
  int rv = result;
  do {
    State state = next_state_;
    next_state_ = State::kNone;
    switch (state) {
      case State::kDecidePacFile:
        DCHECK_EQ(OK, rv);
        rv = DoDecidePacFile();
        break;
      case State::kDecidePacFileComplete:
        rv = DoDecidePacFileComplete(rv);
        break;
      case State::kCreateResolver:
        DCHECK_EQ(OK, rv);
        rv = DoCreateResolver();
        break;
      case State::kCreateResolverComplete:
        rv = DoCreateResolverComplete(rv);
        break;
      case State::kNone:
        NOTREACHED() << "bad state: " << static_cast<int>(state);
    }
  } while (rv != ERR_IO_PENDING && next_state_ != State::kNone);
  return rv;
}

int InitProxyResolver::DoDecidePacFile() {
  next_state_ = State::kDecidePacFileComplete;

  return decider_->Start(config_, wait_delay_,
                         proxy_resolver_factory_->expects_pac_bytes(),
                         base::BindOnce(&InitProxyResolver::OnIOCompletion,
                                        base::Unretained(this)));
}

int InitProxyResolver::DoDecidePacFileComplete(int result) {
  if (result != OK) {
    return result;
  }

  effective_config_ = decider_->effective_config();
  script_data_ = decider_->script_data();

  next_state_ = State::kCreateResolver;
  return OK;
}

int InitProxyResolver::DoCreateResolver() {
  DCHECK(script_data_.data);
  // TODO(eroman): Should log this latency to the NetLog.
  next_state_ = State::kCreateResolverComplete;
  return proxy_resolver_factory_->CreateProxyResolver(
      script_data_.data, proxy_resolver_,
      base::BindOnce(&InitProxyResolver::OnIOCompletion,
                     base::Unretained(this)),
      &create_resolver_request_);
}

int InitProxyResolver::DoCreateResolverComplete(int result) {
  if (result != OK) {
    proxy_resolver_->reset();
  }
  return result;
}

void InitProxyResolver::OnIOCompletion(int result) {
  DCHECK_NE(State::kNone, next_state_);
  int rv = DoLoop(result);
  if (rv != ERR_IO_PENDING) {
    std::move(callback_).Run(result);
  }
}

}  // namespace net
