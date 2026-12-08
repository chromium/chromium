// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/proxy_resolver_mac/mac_system_proxy_resolver_impl.h"

#include <CFNetwork/CFNetwork.h>
#include <CoreFoundation/CoreFoundation.h>

#include <utility>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "net/base/net_errors.h"
#include "net/proxy_resolution/mac/mac_proxy_resolution_status.h"
#include "net/proxy_resolution/proxy_chain_util_apple.h"
#include "net/proxy_resolution/proxy_list.h"

namespace proxy_resolver_mac {

// static
proxy_resolver::mojom::SystemProxyResolutionStatusPtr
MacSystemProxyResolverImpl::MakeStatus(net::MacProxyResolutionStatus mac_status,
                                       int os_error) {
  auto status = proxy_resolver::mojom::SystemProxyResolutionStatus::New();
  status->is_success = mac_status == net::MacProxyResolutionStatus::kOk;
  status->os_error = os_error;
  status->mac_proxy_status = mac_status;
  return status;
}

class MacSystemProxyResolverImpl::Request {
 public:
  using ResultCallback = base::OnceCallback<void(
      net::ProxyList,
      proxy_resolver::mojom::SystemProxyResolutionStatusPtr)>;

  Request(MacAPIWrapper& mac_api_wrapper,
          const GURL& url,
          base::apple::ScopedCFTypeRef<CFArrayRef> proxies,
          CFIndex next_proxy,
          net::ProxyList proxy_list)
      : origin_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
        mac_api_wrapper_(mac_api_wrapper),
        url_(url),
        proxies_(std::move(proxies)),
        next_proxy_(next_proxy),
        proxy_list_(std::move(proxy_list)) {}

  ~Request() { DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_); }

  void Start(ResultCallback callback) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    callback_ = std::move(callback);
    ResolveNext();
  }

 private:
  void Stop() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // A late callback must not be treated as a result for the next PAC entry.
    weak_factory_.InvalidateWeakPtrs();
    timeout_.Stop();
    pac_request_.reset();
  }

  void ResolveNext() {
    while (next_proxy_ < CFArrayGetCount(proxies_.get())) {
      auto dict = base::apple::CFCastStrict<CFDictionaryRef>(
          CFArrayGetValueAtIndex(proxies_.get(), next_proxy_++));
      if (!dict) {
        continue;
      }
      auto type = base::apple::GetValueFromDictionary<CFStringRef>(
          dict, kCFProxyTypeKey);
      if (!type) {
        continue;
      }
      bool is_pac_url = CFEqual(type, kCFProxyTypeAutoConfigurationURL);
      if (!is_pac_url &&
          !CFEqual(type, kCFProxyTypeAutoConfigurationJavaScript)) {
        proxy_list_.AddProxyChain(net::ProxyDictionaryToProxyChain(
            type, dict, kCFProxyHostNameKey, kCFProxyPortNumberKey));
        continue;
      }

      executing_script_ = !is_pac_url;
      auto callback =
          base::BindOnce(&Request::OnPacResult, weak_factory_.GetWeakPtr());
      if (is_pac_url) {
        auto pac_url = base::apple::GetValueFromDictionary<CFURLRef>(
            dict, kCFProxyAutoConfigurationURLKey);
        if (pac_url) {
          pac_request_ = mac_api_wrapper_->ExecutePacFromUrl(
              pac_url, url_, std::move(callback));
        }
      } else {
        auto script = base::apple::GetValueFromDictionary<CFStringRef>(
            dict, kCFProxyAutoConfigurationJavaScriptKey);
        if (script) {
          pac_request_ = mac_api_wrapper_->ExecutePacScript(
              script, url_, std::move(callback));
        }
      }
      if (!pac_request_) {
        last_status_ =
            net::MacProxyResolutionStatus::kCFNetworkExecutePacScriptFailed;
        os_error_ = 0;
        continue;
      }
      timeout_.Start(FROM_HERE, base::Seconds(30), this, &Request::OnTimeout);
      return;
    }
    Complete(proxy_list_.IsEmpty() ? last_status_
                                   : net::MacProxyResolutionStatus::kOk);
  }

  void OnPacResult(int net_error,
                   net::ProxyList proxy_list,
                   base::apple::ScopedCFTypeRef<CFErrorRef> error) {
    Stop();
    if (error) {
      os_error_ = CFErrorGetCode(error.get());
      CFStringRef domain = CFErrorGetDomain(error.get());
      last_status_ =
          executing_script_ ||
                  (domain && CFEqual(domain, kCFErrorDomainCFNetwork) &&
                   os_error_ == kCFErrorPACFileError)
              ? net::MacProxyResolutionStatus::kPacScriptExecutionFailed
              : net::MacProxyResolutionStatus::kPacScriptFetchFailed;
    } else if (net_error == net::OK) {
      for (const auto& chain : proxy_list.AllChains()) {
        proxy_list_.AddProxyChain(chain);
      }
    } else {
      last_status_ =
          net::MacProxyResolutionStatus::kCFNetworkExecutePacScriptFailed;
      os_error_ = 0;
    }
    ResolveNext();
  }

  void OnTimeout() {
    Stop();
    os_error_ = kCFURLErrorTimedOut;
    last_status_ =
        executing_script_
            ? net::MacProxyResolutionStatus::kPacScriptExecutionFailed
            : net::MacProxyResolutionStatus::kPacScriptFetchFailed;
    ResolveNext();
  }

  void Complete(net::MacProxyResolutionStatus status) {
    Stop();
    origin_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback_), std::move(proxy_list_),
            MakeStatus(status, status == net::MacProxyResolutionStatus::kOk
                                   ? 0
                                   : os_error_)));
  }

  const scoped_refptr<base::SequencedTaskRunner> origin_runner_;
  const raw_ref<MacAPIWrapper> mac_api_wrapper_;
  const GURL url_;
  const base::apple::ScopedCFTypeRef<CFArrayRef> proxies_;
  ResultCallback callback_;
  CFIndex next_proxy_;
  bool executing_script_ = false;
  std::unique_ptr<MacAPIWrapper::PacRequest> pac_request_;
  base::OneShotTimer timeout_;
  net::ProxyList proxy_list_;
  // Keep the most recent PAC failure even if a later entry runs successfully
  // but returns no proxy chains.
  net::MacProxyResolutionStatus last_status_ =
      net::MacProxyResolutionStatus::kEmptyProxyList;
  int os_error_ = 0;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<Request> weak_factory_{this};
};

MacSystemProxyResolverImpl::MacSystemProxyResolverImpl(
    mojo::PendingReceiver<proxy_resolver::mojom::SystemProxyResolver> receiver)
    : MacSystemProxyResolverImpl(std::move(receiver), MacAPIWrapper::Create()) {
}

MacSystemProxyResolverImpl::MacSystemProxyResolverImpl(
    mojo::PendingReceiver<proxy_resolver::mojom::SystemProxyResolver> receiver,
    std::unique_ptr<MacAPIWrapper> mac_api_wrapper)
    : receiver_(this, std::move(receiver)),
      mac_api_wrapper_(std::move(mac_api_wrapper)) {}

MacSystemProxyResolverImpl::~MacSystemProxyResolverImpl() {
  // Close the pipe before destroying pending response callbacks.
  receiver_.reset();
}

void MacSystemProxyResolverImpl::GetProxyForUrl(
    const GURL& url,
    GetProxyForUrlCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Step 1: Get the system proxy configuration dictionary.
  auto proxy_settings = mac_api_wrapper_->CopyProxies();
  if (!proxy_settings) {
    std::move(callback).Run(
        net::ProxyList(),
        MakeStatus(net::MacProxyResolutionStatus::kSystemConfigurationError));
    return;
  }

  // Step 2: Resolve proxies for the given URL using the system configuration.
  auto proxy_array =
      mac_api_wrapper_->CopyProxiesForURL(url, proxy_settings.get());
  if (!proxy_array) {
    std::move(callback).Run(
        net::ProxyList(),
        MakeStatus(net::MacProxyResolutionStatus::kCFNetworkResolutionError));
    return;
  }

  // Step 3: Iterate the array of proxy dictionaries and build a ProxyList.
  net::ProxyList proxy_list;
  CFIndex proxy_array_count = CFArrayGetCount(proxy_array.get());
  for (CFIndex i = 0; i < proxy_array_count; ++i) {
    CFDictionaryRef proxy_dictionary =
        base::apple::CFCastStrict<CFDictionaryRef>(
            CFArrayGetValueAtIndex(proxy_array.get(), i));
    if (!proxy_dictionary) {
      continue;
    }

    CFStringRef proxy_type = base::apple::GetValueFromDictionary<CFStringRef>(
        proxy_dictionary, kCFProxyTypeKey);
    if (!proxy_type) {
      continue;
    }

    if (CFEqual(proxy_type, kCFProxyTypeAutoConfigurationURL) ||
        CFEqual(proxy_type, kCFProxyTypeAutoConfigurationJavaScript)) {
      auto request = std::make_unique<Request>(*mac_api_wrapper_, url,
                                               std::move(proxy_array), i,
                                               std::move(proxy_list));
      Request* request_ptr = request.get();
      requests_.insert(std::move(request));
      request_ptr->Start(
          base::BindOnce(&MacSystemProxyResolverImpl::OnResolutionComplete,
                         weak_factory_.GetWeakPtr(),
                         base::Unretained(request_ptr), std::move(callback)));
      return;
    }

    net::ProxyChain proxy_chain = net::ProxyDictionaryToProxyChain(
        proxy_type, proxy_dictionary, kCFProxyHostNameKey,
        kCFProxyPortNumberKey);
    proxy_list.AddProxyChain(proxy_chain);
  }

  if (proxy_list.IsEmpty()) {
    std::move(callback).Run(
        net::ProxyList(),
        MakeStatus(net::MacProxyResolutionStatus::kEmptyProxyList));
    return;
  }

  std::move(callback).Run(std::move(proxy_list),
                          MakeStatus(net::MacProxyResolutionStatus::kOk));
}

void MacSystemProxyResolverImpl::OnResolutionComplete(
    Request* request,
    GetProxyForUrlCallback callback,
    net::ProxyList proxy_list,
    proxy_resolver::mojom::SystemProxyResolutionStatusPtr status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = requests_.find(request);
  CHECK(it != requests_.end());
  requests_.erase(it);
  std::move(callback).Run(std::move(proxy_list), std::move(status));
}

}  // namespace proxy_resolver_mac
