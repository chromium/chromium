// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/proxy_resolver_apple.h"

#include <CoreFoundation/CoreFoundation.h>

#include <memory>
#include <set>
#include <string>
#include <utility>

#include "base/apple/scoped_cftyperef.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/strings/sys_string_conversions.h"
#include "net/base/features.h"
#include "net/base/load_states.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/proxy_resolution/pac_file_data.h"
#include "net/proxy_resolution/proxy_info.h"
#include "net/proxy_resolution/proxy_list.h"
#include "net/proxy_resolution/proxy_resolver.h"
#include "net/proxy_resolution/proxy_resolver_apple_request.h"
#include "net/proxy_resolution/proxy_resolver_apple_request_internal.h"
#include "url/gurl.h"

namespace net {

class NetworkAnonymizationKey;

namespace {

// Populates `results` with `proxy_list` if non-empty, leaving `results` in its
// default state otherwise.
void PopulateProxyInfoFromProxyList(const ProxyList& proxy_list,
                                    ProxyInfo* results) {
  DCHECK(results);
  if (!proxy_list.IsEmpty()) {
    results->UseProxyList(proxy_list);
  }
}

class ProxyResolverApple : public ProxyResolver {
 public:
  explicit ProxyResolverApple(const scoped_refptr<PacFileData>& script_data);
  ~ProxyResolverApple() override;

  // ProxyResolver methods:
  int GetProxyForURL(const GURL& url,
                     const NetworkAnonymizationKey& network_anonymization_key,
                     ProxyInfo* results,
                     CompletionOnceCallback callback,
                     std::unique_ptr<Request>* request,
                     const NetLogWithSource& net_log) override;

 private:
  class RequestImpl;

  void AddActiveRequest(RequestImpl* request) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    active_requests_.insert(request);
  }

  void RemoveActiveRequest(RequestImpl* request) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    active_requests_.erase(request);
  }

  const scoped_refptr<PacFileData> script_data_;
  std::set<raw_ptr<RequestImpl>> active_requests_;
  SEQUENCE_CHECKER(sequence_checker_);
};

class ProxyResolverApple::RequestImpl : public ProxyResolver::Request {
 public:
  RequestImpl() = default;

  RequestImpl(const RequestImpl&) = delete;
  RequestImpl& operator=(const RequestImpl&) = delete;

  ~RequestImpl() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    Cancel();
  }

  LoadState GetLoadState() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return completed_or_cancelled_ ? LOAD_STATE_IDLE
                                   : LOAD_STATE_RESOLVING_PROXY_FOR_URL;
  }

  void Start(ProxyResolverApple* resolver,
             base::apple::ScopedCFTypeRef<CFURLRef> pac_url_ref,
             base::apple::ScopedCFTypeRef<CFURLRef> query_url_ref,
             ProxyInfo* results,
             CompletionOnceCallback callback) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    resolver_ = resolver;
    results_ = results;
    callback_ = std::move(callback);

    resolver_->AddActiveRequest(this);
    pac_request_ = std::make_unique<ProxyResolverAppleRequest>(
        pac_url_ref.get(), query_url_ref.get(),
        base::BindOnce(&RequestImpl::OnResult, weak_factory_.GetWeakPtr()));
  }

  void Cancel() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (completed_or_cancelled_) {
      return;
    }
    callback_.Reset();
    Teardown();
  }

 private:
  void Teardown() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    completed_or_cancelled_ = true;
    results_ = nullptr;
    if (resolver_) {
      resolver_->RemoveActiveRequest(this);
      resolver_ = nullptr;
    }
    weak_factory_.InvalidateWeakPtrs();
    pac_request_.reset();
  }

  void OnResult(int net_error,
                ProxyList proxy_list,
                base::apple::ScopedCFTypeRef<CFErrorRef> /*error*/) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (completed_or_cancelled_) {
      return;
    }

    if (net_error == OK) {
      PopulateProxyInfoFromProxyList(proxy_list, results_);
    }

    // Move `callback_` to a local and clear all pointers before invoking
    // `callback`, as `callback.Run()` may synchronously destroy `this`,
    // `results_`, or `resolver_`.
    CompletionOnceCallback callback = std::move(callback_);
    Teardown();

    std::move(callback).Run(net_error);
  }

  raw_ptr<ProxyResolverApple> resolver_ = nullptr;
  std::unique_ptr<ProxyResolverAppleRequest> pac_request_;
  raw_ptr<ProxyInfo> results_ = nullptr;
  CompletionOnceCallback callback_;
  bool completed_or_cancelled_ = false;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<RequestImpl> weak_factory_{this};
};

ProxyResolverApple::ProxyResolverApple(
    const scoped_refptr<PacFileData>& script_data)
    : script_data_(script_data) {
  // Under `MultiThreadedProxyResolver` (when `kAsyncProxyResolverApple` is
  // disabled), `ProxyResolverApple` is constructed and queried on a worker
  // thread, then destroyed on the origin (IO) thread after the worker thread is
  // joined. Detach in the constructor so `sequence_checker_` only binds when
  // `active_requests_` is accessed on the async path.
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

ProxyResolverApple::~ProxyResolverApple() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& request : std::exchange(active_requests_, {})) {
    request->Cancel();
  }
}

// Gets the proxy information for a query URL from a PAC. Implementation
// inspired by http://developer.apple.com/samplecode/CFProxySupportTool/
int ProxyResolverApple::GetProxyForURL(
    const GURL& query_url,
    const NetworkAnonymizationKey& network_anonymization_key,
    ProxyInfo* results,
    CompletionOnceCallback callback,
    std::unique_ptr<Request>* request,
    const NetLogWithSource& net_log) {
  // OS X's system resolver does not support WebSocket URLs in proxy.pac, as of
  // version 10.13.5. See https://crbug.com/862121.
  GURL mutable_query_url =
      query_url.SchemeIsWSOrWSS()
          ? net::ChangeWebSocketSchemeToHttpScheme(query_url)
          : query_url;

  base::apple::ScopedCFTypeRef<CFStringRef> query_ref(
      base::SysUTF8ToCFStringRef(mutable_query_url.spec()));
  base::apple::ScopedCFTypeRef<CFURLRef> query_url_ref(
      CFURLCreateWithString(kCFAllocatorDefault, query_ref.get(), nullptr));
  if (!query_url_ref.get()) {
    return ERR_FAILED;
  }
  base::apple::ScopedCFTypeRef<CFStringRef> pac_ref(base::SysUTF8ToCFStringRef(
      script_data_->type() == PacFileData::TYPE_AUTO_DETECT
          ? std::string()
          : script_data_->url().spec()));
  base::apple::ScopedCFTypeRef<CFURLRef> pac_url_ref(
      CFURLCreateWithString(kCFAllocatorDefault, pac_ref.get(), nullptr));
  if (!pac_url_ref.get()) {
    return ERR_FAILED;
  }

  if (base::FeatureList::IsEnabled(features::kAsyncProxyResolverApple)) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(callback);
    CHECK(request);
    auto req = std::make_unique<RequestImpl>();
    req->Start(this, std::move(pac_url_ref), std::move(query_url_ref), results,
               std::move(callback));
    *request = std::move(req);
    return ERR_IO_PENDING;
  }

  ProxyList proxy_list;
  const int rv = internal::ResolvePacUrlSynchronously(
      pac_url_ref.get(), query_url_ref.get(), proxy_list);
  if (rv == OK) {
    PopulateProxyInfoFromProxyList(proxy_list, results);
  }
  return rv;
}

}  // namespace

ProxyResolverFactoryApple::ProxyResolverFactoryApple()
    : ProxyResolverFactory(false /*expects_pac_bytes*/) {
}

int ProxyResolverFactoryApple::CreateProxyResolver(
    const scoped_refptr<PacFileData>& pac_script,
    std::unique_ptr<ProxyResolver>* resolver,
    CompletionOnceCallback callback,
    std::unique_ptr<Request>* request) {
  *resolver = std::make_unique<ProxyResolverApple>(pac_script);
  return OK;
}

}  // namespace net
