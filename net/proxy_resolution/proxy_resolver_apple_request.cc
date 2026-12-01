// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/proxy_resolver_apple_request.h"

#include <CFNetwork/CFProxySupport.h>
#include <CoreFoundation/CoreFoundation.h>

#include <atomic>
#include <limits>
#include <memory>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_policy.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/threading/thread.h"
#include "base/threading/thread_checker.h"
#include "net/base/net_errors.h"
#include "net/base/proxy_chain.h"
#include "net/proxy_resolution/proxy_chain_util_apple.h"
#include "net/proxy_resolution/proxy_list.h"
#include "net/proxy_resolution/proxy_resolver_apple_request_internal.h"

#if LEAK_SANITIZER
#include <sanitizer/lsan_interface.h>
#endif

namespace net {
namespace {

// Shared by the async executor and the legacy synchronous fallback. It
// serializes adding CFNetwork PAC run loop sources, handling their results,
// and removing them from their run loops.
base::Lock& GetCFNetworkPacRunloopLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}

// Work around <rdar://problem/5530166>. This dummy call to
// `CFNetworkCopyProxiesForURL` initializes some state within CFNetwork that is
// required by `CFNetworkExecuteProxyAutoConfigurationURL`.
void EnsureCFNetworkProxyStateInitialized(CFURLRef query_url_ref) {
  base::apple::ScopedCFTypeRef<CFDictionaryRef> empty_dictionary(
      CFDictionaryCreate(nullptr, nullptr, nullptr, 0, nullptr, nullptr));
  base::apple::ScopedCFTypeRef<CFArrayRef> dummy_result(
      CFNetworkCopyProxiesForURL(query_url_ref, empty_dictionary.get()));
}

// Converts the CFProxy dictionary array returned by CFNetwork PAC evaluation
// into a `ProxyList`.
ProxyList CFArrayToProxyList(CFArrayRef proxy_array_ref) {
  DCHECK(proxy_array_ref);

  ProxyList proxy_list;

  CFIndex proxy_array_count = CFArrayGetCount(proxy_array_ref);
  for (CFIndex i = 0; i < proxy_array_count; ++i) {
    CFDictionaryRef proxy_dictionary = base::apple::CFCast<CFDictionaryRef>(
        CFArrayGetValueAtIndex(proxy_array_ref, i));
    if (!proxy_dictionary) {
      continue;
    }

    // The dictionary may have the following keys:
    // - kCFProxyTypeKey : The type of the proxy
    // - kCFProxyHostNameKey
    // - kCFProxyPortNumberKey : The meat we're after.
    // - kCFProxyUsernameKey
    // - kCFProxyPasswordKey : Despite the existence of these keys in the
    //                         documentation, they're never populated. Even if a
    //                         username/password were to be set in the network
    //                         proxy system preferences, we'd need to fetch it
    //                         from the Keychain ourselves. CFProxy is such a
    //                         tease.
    // - kCFProxyAutoConfigurationURLKey : If the PAC file specifies another
    //                                     PAC file, I'm going home.

    CFStringRef proxy_type = base::apple::GetValueFromDictionary<CFStringRef>(
        proxy_dictionary, kCFProxyTypeKey);
    if (!proxy_type) {
      continue;
    }
    ProxyChain proxy_chain =
        ProxyDictionaryToProxyChain(proxy_type, proxy_dictionary,
                                    kCFProxyHostNameKey, kCFProxyPortNumberKey);

    // No need to check if `proxy_chain` is valid, as AddProxyChain() ignores
    // invalid proxy chains.
    proxy_list.AddProxyChain(proxy_chain);
  }

  return proxy_list;
}

// Forward declaration of the callback function used by the
// SynchronizedRunLoopObserver class.
void RunLoopObserverCallBackFunc(CFRunLoopObserverRef observer,
                                 CFRunLoopActivity activity,
                                 void* info);

// Synchronous callback for CFNetworkExecuteProxyAutoConfigurationURL. `client`
// is a pointer to a CFTypeRef. This stashes either `error` or `proxies` in
// that location and stops the private run loop.
void SyncResultCallback(void* client, CFArrayRef proxies, CFErrorRef error) {
  DCHECK((proxies != nullptr) == (error == nullptr));

  CFTypeRef* result_ptr = reinterpret_cast<CFTypeRef*>(client);
  DCHECK(result_ptr != nullptr);
  DCHECK(*result_ptr == nullptr);

  if (error != nullptr) {
    *result_ptr = CFRetain(error);
  } else {
    *result_ptr = CFRetain(proxies);
  }
  CFRunLoopStop(CFRunLoopGetCurrent());
}

// A run loop observer that guarantees that no two run loop sources protected
// by the same lock will be fired concurrently in different threads.
// The observer does not prevent the parallel execution of the sources but only
// synchronizes the run loop events associated with the sources. In the context
// of proxy resolver, the observer is used to synchronize the execution of the
// callbacks function that handles the result of
// CFNetworkExecuteProxyAutoConfigurationURL execution.
class SynchronizedRunLoopObserver final {
 public:
  // Creates the instance of an observer that will synchronize the sources
  // using a given `lock`.
  explicit SynchronizedRunLoopObserver(base::Lock& lock);

  SynchronizedRunLoopObserver(const SynchronizedRunLoopObserver&) = delete;
  SynchronizedRunLoopObserver& operator=(const SynchronizedRunLoopObserver&) =
      delete;

  // Destructor.
  ~SynchronizedRunLoopObserver();
  // Adds the observer to the current run loop for a given run loop mode.
  // This method should always be paired with `RemoveFromCurrentRunLoop`.
  void AddToCurrentRunLoop(const CFStringRef mode);
  // Removes the observer from the current run loop for a given run loop mode.
  // This method should always be paired with `AddToCurrentRunLoop`.
  void RemoveFromCurrentRunLoop(const CFStringRef mode);
  // Callback function that is called when an observable run loop event occurs.
  void RunLoopObserverCallBack(CFRunLoopObserverRef observer,
                               CFRunLoopActivity activity);

 private:
  // Lock to use to synchronize the run loop sources.
  const raw_ref<base::Lock> lock_;
  // Indicates whether the current observer holds the lock. It is used to
  // avoid double locking and releasing.
  bool lock_acquired_ = false;
  // The underlying CFRunLoopObserverRef structure wrapped by this instance.
  base::apple::ScopedCFTypeRef<CFRunLoopObserverRef> observer_;
  // Validates that all methods of this class are executed on the same thread.
  THREAD_CHECKER(thread_checker_);
};

SynchronizedRunLoopObserver::SynchronizedRunLoopObserver(base::Lock& lock)
    : lock_(lock) {
  CFRunLoopObserverContext observer_context = {0, this, nullptr, nullptr,
                                               nullptr};
  observer_.reset(CFRunLoopObserverCreate(
      kCFAllocatorDefault,
      kCFRunLoopBeforeSources | kCFRunLoopBeforeWaiting | kCFRunLoopExit, true,
      0, RunLoopObserverCallBackFunc, &observer_context));
}

SynchronizedRunLoopObserver::~SynchronizedRunLoopObserver() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  DCHECK(!lock_acquired_);
}

void SynchronizedRunLoopObserver::AddToCurrentRunLoop(const CFStringRef mode) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  CFRunLoopAddObserver(CFRunLoopGetCurrent(), observer_.get(), mode);
}

void SynchronizedRunLoopObserver::RemoveFromCurrentRunLoop(
    const CFStringRef mode) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  CFRunLoopRemoveObserver(CFRunLoopGetCurrent(), observer_.get(), mode);
}

void SynchronizedRunLoopObserver::RunLoopObserverCallBack(
    CFRunLoopObserverRef observer,
    CFRunLoopActivity activity) NO_THREAD_SAFETY_ANALYSIS {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  // Acquire the lock when a source has been signaled and going to be fired.
  // In the context of the proxy resolver that happens when the proxy for a
  // given URL has been resolved and the callback function that handles the
  // result is going to be fired.
  // Release the lock when all source events have been handled.
  //
  // NO_THREAD_SAFETY_ANALYSIS: Runtime dependent locking.
  switch (activity) {
    case kCFRunLoopBeforeSources:
      if (!lock_acquired_) {
        lock_->Acquire();
        lock_acquired_ = true;
      }
      break;
    case kCFRunLoopBeforeWaiting:
    case kCFRunLoopExit:
      if (lock_acquired_) {
        lock_acquired_ = false;
        lock_->Release();
      }
      break;
  }
}

void RunLoopObserverCallBackFunc(CFRunLoopObserverRef observer,
                                 CFRunLoopActivity activity,
                                 void* info) {
  // Forward the call to the instance of SynchronizedRunLoopObserver
  // that is associated with the current CF run loop observer.
  SynchronizedRunLoopObserver* observerInstance =
      (SynchronizedRunLoopObserver*)info;
  observerInstance->RunLoopObserverCallBack(observer, activity);
}

// Runs a single `CFRunLoop` shared by all async requests. Unlike the legacy
// path (one blocked worker thread per in-flight request), PAC downloads
// proceed concurrently while the loop waits, and requests can be cancelled
// with `CFRunLoopSourceInvalidate` without blocking the IO thread. Wrapped in
// `base::NoDestructor` so it is never joined on shutdown.
class PacCFRunLoopThread final : public base::Thread {
 public:
  PacCFRunLoopThread() : base::Thread("CFNetworkPACRunLoop") {
    CHECK(StartWithOptions(
        base::Thread::Options(base::MessagePumpType::NS_RUNLOOP, 0)));
  }

  PacCFRunLoopThread(const PacCFRunLoopThread&) = delete;
  PacCFRunLoopThread& operator=(const PacCFRunLoopThread&) = delete;

 protected:
  void Init() override {
    // `SynchronizedRunLoopObserver` is only needed for mutual exclusion with
    // the legacy synchronous path and can be removed when that fallback is
    // deleted.
    // TODO(crbug.com/570599719): Remove `SynchronizedRunLoopObserver` and
    // `GetCFNetworkPacRunloopLock()` once `kAsyncProxyResolverApple` launches.
    observer_ = std::make_unique<SynchronizedRunLoopObserver>(
        GetCFNetworkPacRunloopLock());
    observer_->AddToCurrentRunLoop(kCFRunLoopCommonModes);
  }

 private:
  std::unique_ptr<SynchronizedRunLoopObserver> observer_;
};

scoped_refptr<base::SingleThreadTaskRunner> GetPacRunLoopTaskRunner() {
  static base::NoDestructor<PacCFRunLoopThread> pac_runloop_thread;
  return pac_runloop_thread->task_runner();
}

}  // namespace

namespace internal {

int ResolvePacUrlSynchronously(CFURLRef pac_url,
                               CFURLRef query_url,
                               ProxyList& proxy_list) {
  EnsureCFNetworkProxyStateInitialized(query_url);

  CFTypeRef result = nullptr;
  CFStreamClientContext context = {0, &result, nullptr, nullptr, nullptr};
  base::apple::ScopedCFTypeRef<CFRunLoopSourceRef> runloop_source(
      CFNetworkExecuteProxyAutoConfigurationURL(pac_url, query_url,
                                                SyncResultCallback, &context));
#if LEAK_SANITIZER
  // CFNetworkExecuteProxyAutoConfigurationURL leaks the returned
  // CFRunLoopSourceRef. Filed as FB12170226.
  __lsan_ignore_object(runloop_source.get());
#endif
  if (!runloop_source) {
    return ERR_FAILED;
  }

  const CFStringRef private_runloop_mode =
      CFSTR("org.chromium.ProxyResolverApple");

  // Add the run loop observer to synchronize events of
  // CFNetworkExecuteProxyAutoConfigurationURL sources.
  SynchronizedRunLoopObserver observer(GetCFNetworkPacRunloopLock());
  observer.AddToCurrentRunLoop(private_runloop_mode);

  // Make sure that no CFNetworkExecuteProxyAutoConfigurationURL sources
  // are added to the run loop concurrently.
  {
    base::AutoLock lock(GetCFNetworkPacRunloopLock());
    CFRunLoopAddSource(CFRunLoopGetCurrent(), runloop_source.get(),
                       private_runloop_mode);
  }

  CFRunLoopRunInMode(private_runloop_mode, std::numeric_limits<double>::max(),
                     false);

  // Make sure that no CFNetworkExecuteProxyAutoConfigurationURL sources
  // are removed from the run loop concurrently.
  {
    base::AutoLock lock(GetCFNetworkPacRunloopLock());
    CFRunLoopRemoveSource(CFRunLoopGetCurrent(), runloop_source.get(),
                          private_runloop_mode);
  }
  observer.RemoveFromCurrentRunLoop(private_runloop_mode);

  if (!result) {
    return ERR_FAILED;
  }

  base::apple::ScopedCFTypeRef<CFTypeRef> scoped_result(result);
  if (CFGetTypeID(scoped_result.get()) == CFErrorGetTypeID()) {
    return ERR_FAILED;
  }
  CFArrayRef proxy_array_ref =
      base::apple::CFCast<CFArrayRef>(scoped_result.get());
  if (!proxy_array_ref) {
    return ERR_FAILED;
  }
  proxy_list = CFArrayToProxyList(proxy_array_ref);
  return OK;
}

}  // namespace internal

// State shared between the caller and the PAC thread. Source creation,
// scheduling, and invalidation stay on the PAC thread so cancellation never
// waits for a stalled script.
class ProxyResolverAppleRequest::Context
    : public base::RefCountedThreadSafe<Context> {
 public:
  Context(base::WeakPtr<ProxyResolverAppleRequest> request,
          CFURLRef pac_url,
          CFStringRef script,
          CFURLRef query_url)
      : origin_task_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
        request_(std::move(request)),
        pac_url_ref_(pac_url, base::scoped_policy::RETAIN),
        // Take an immutable snapshot before posting to the PAC thread.
        script_(script ? CFStringCreateCopy(kCFAllocatorDefault, script)
                       : nullptr),
        query_url_ref_(query_url, base::scoped_policy::RETAIN) {
    CHECK(!script || script_);
    DETACH_FROM_SEQUENCE(pac_sequence_checker_);
  }

  void MarkCancelled() { cancelled_.store(true, std::memory_order_relaxed); }

  void StartOnPacThread() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(pac_sequence_checker_);
    if (cancelled_.load(std::memory_order_relaxed)) {
      return;
    }

    // The runloop observer may hold `GetCFNetworkPacRunloopLock()` while this
    // task runs. Never acquire it here.
    EnsureCFNetworkProxyStateInitialized(query_url_ref_.get());

    // The owner retains this context until cancellation invalidates the source
    // on this same thread. CFNetwork retaining it would leak on FB12170226.
    CFStreamClientContext client_context = {0, this, nullptr, nullptr, nullptr};
    if (script_) {
      runloop_source_.reset(CFNetworkExecuteProxyAutoConfigurationScript(
          script_.get(), query_url_ref_.get(),
          &Context::ResultCallbackOnPacThread, &client_context));
    } else {
      runloop_source_.reset(CFNetworkExecuteProxyAutoConfigurationURL(
          pac_url_ref_.get(), query_url_ref_.get(),
          &Context::ResultCallbackOnPacThread, &client_context));
    }
#if LEAK_SANITIZER
    // CFNetwork leaks the returned source. Filed as FB12170226.
    __lsan_ignore_object(runloop_source_.get());
#endif
    if (!runloop_source_) {
      origin_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&ProxyResolverAppleRequest::OnResult, request_,
                         ERR_FAILED, ProxyList(),
                         base::apple::ScopedCFTypeRef<CFErrorRef>()));
      return;
    }

    CFRunLoopAddSource(CFRunLoopGetCurrent(), runloop_source_.get(),
                       kCFRunLoopCommonModes);
  }

  void CancelOnPacThread() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(pac_sequence_checker_);
    if (runloop_source_) {
      CFRunLoopSourceInvalidate(runloop_source_.get());
      runloop_source_.reset();
    }
  }

 private:
  friend class base::RefCountedThreadSafe<Context>;
  ~Context() = default;

  static void ResultCallbackOnPacThread(void* client,
                                        CFArrayRef proxies,
                                        CFErrorRef error) {
    auto* self = static_cast<Context*>(client);
    if (!self) {
      return;
    }
    auto keep_alive = base::WrapRefCounted(self);
    DCHECK_CALLED_ON_VALID_SEQUENCE(self->pac_sequence_checker_);

    // Keep the error alive across source invalidation and callback delivery.
    base::apple::ScopedCFTypeRef<CFErrorRef> retained_error(
        error, base::scoped_policy::RETAIN);

    // Invalidation runs the source's cancel hook (FB12170226). CFRunLoop
    // retains the source across the callback, so it is safe to invalidate here.
    DCHECK(self->runloop_source_);
    self->CancelOnPacThread();
    if (self->cancelled_.load(std::memory_order_relaxed)) {
      return;
    }

    DCHECK((proxies != nullptr) == (error == nullptr));
    int net_error = ERR_FAILED;
    ProxyList proxy_list;
    if (!error) {
      if (CFArrayRef proxy_array = base::apple::CFCast<CFArrayRef>(proxies)) {
        proxy_list = CFArrayToProxyList(proxy_array);
        net_error = OK;
      }
    }

    self->origin_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&ProxyResolverAppleRequest::OnResult, self->request_,
                       net_error, std::move(proxy_list),
                       std::move(retained_error)));
  }

  const scoped_refptr<base::SequencedTaskRunner> origin_task_runner_;
  const base::WeakPtr<ProxyResolverAppleRequest> request_;
  const base::apple::ScopedCFTypeRef<CFURLRef> pac_url_ref_;
  const base::apple::ScopedCFTypeRef<CFStringRef> script_;
  const base::apple::ScopedCFTypeRef<CFURLRef> query_url_ref_;
  std::atomic<bool> cancelled_{false};
  base::apple::ScopedCFTypeRef<CFRunLoopSourceRef> runloop_source_;
  SEQUENCE_CHECKER(pac_sequence_checker_);
};

ProxyResolverAppleRequest::ProxyResolverAppleRequest(CFURLRef pac_url,
                                                     CFURLRef query_url,
                                                     ResultCallback callback)
    : ProxyResolverAppleRequest(pac_url,
                                nullptr,
                                query_url,
                                std::move(callback)) {}

ProxyResolverAppleRequest::ProxyResolverAppleRequest(CFStringRef script,
                                                     CFURLRef query_url,
                                                     ResultCallback callback)
    : ProxyResolverAppleRequest(nullptr,
                                script,
                                query_url,
                                std::move(callback)) {}

ProxyResolverAppleRequest::ProxyResolverAppleRequest(CFURLRef pac_url,
                                                     CFStringRef script,
                                                     CFURLRef query_url,
                                                     ResultCallback callback)
    : callback_(std::move(callback)) {
  CHECK(query_url);
  CHECK((pac_url != nullptr) != (script != nullptr));
  CHECK(callback_);
  context_ = base::MakeRefCounted<Context>(weak_factory_.GetWeakPtr(), pac_url,
                                           script, query_url);
  GetPacRunLoopTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&Context::StartOnPacThread, context_));
}

ProxyResolverAppleRequest::~ProxyResolverAppleRequest() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  context_->MarkCancelled();
  GetPacRunLoopTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&Context::CancelOnPacThread, std::move(context_)));
}

void ProxyResolverAppleRequest::OnResult(
    int net_error,
    ProxyList proxy_list,
    base::apple::ScopedCFTypeRef<CFErrorRef> error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!callback_) {
    return;
  }
  ResultCallback callback = std::move(callback_);
  std::move(callback).Run(net_error, std::move(proxy_list), std::move(error));
}

}  // namespace net
