// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/storage_access/storage_access_handle.h"

#include "base/byte_size.h"
#include "base/types/pass_key.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_storage_estimate.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_storage_usage_details.h"
#include "third_party/blink/renderer/core/fileapi/blob.h"
#include "third_party/blink/renderer/core/workers/shared_worker.h"
#include "third_party/blink/renderer/modules/broadcastchannel/broadcast_channel.h"
#include "third_party/blink/renderer/modules/file_system_access/storage_manager_file_system_access.h"
#include "third_party/blink/renderer/modules/storage_access/global_storage_access_handle.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"

namespace blink {

using PassKey = base::PassKey<StorageAccessHandle>;

// static
const char StorageAccessHandle::kSupplementName[] = "StorageAccessHandle";

// static
const char StorageAccessHandle::kSessionStorageNotRequested[] =
    "Session storage not requested when storage access handle was initialized.";

// static
const char StorageAccessHandle::kLocalStorageNotRequested[] =
    "Local storage not requested when storage access handle was initialized.";

// static
const char StorageAccessHandle::kIndexedDBNotRequested[] =
    "IndexedDB not requested when storage access handle was initialized.";

// static
const char StorageAccessHandle::kLocksNotRequested[] =
    "Web Locks not requested when storage access handle was initialized.";

// static
const char StorageAccessHandle::kCachesNotRequested[] =
    "Cache Storage not requested when storage access handle was initialized.";

// static
const char StorageAccessHandle::kGetDirectoryNotRequested[] =
    "Origin Private File System not requested when storage access handle was "
    "initialized.";

// static
const char StorageAccessHandle::kEstimateNotRequested[] =
    "The estimate function for Quota was not requested when storage access "
    "handle was initialized.";

// static
const char StorageAccessHandle::kCreateObjectURLNotRequested[] =
    "The createObjectURL function for Blob Stoage was not requested when "
    "storage access handle was initialized.";

// static
const char StorageAccessHandle::kRevokeObjectURLNotRequested[] =
    "The revokeObjectURL function for Blob Stoage was not requested when "
    "storage access handle was initialized.";

// static
const char StorageAccessHandle::kBroadcastChannelNotRequested[] =
    "Broadcast Channel was not requested when storage access handle was "
    "initialized.";

// static
const char StorageAccessHandle::kSharedWorkerNotRequested[] =
    "Shared Worker was not requested when storage access handle was "
    "initialized.";

// static
const char StorageAccessHandle::kStorageDisabledInIsolatedWorld[] =
    "Storage access is disabled in this isolated world.";

namespace {

void EstimateImplAfterRemoteEstimate(
    ScriptPromiseResolver<StorageEstimate>* resolver,
    base::ByteSize current_usage,
    base::ByteSize current_quota,
    bool success) {
  ScriptState* script_state = resolver->GetScriptState();
  if (!script_state->ContextIsValid()) {
    return;
  }
  ScriptState::Scope scope(script_state);

  if (!success) {
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kUnknownError,
        "Unknown error occurred while getting estimate."));
    return;
  }

  StorageEstimate* estimate = StorageEstimate::Create();
  estimate->setUsage(current_usage.InBytes());
  estimate->setQuota(current_quota.InBytes());
  estimate->setUsageDetails(StorageUsageDetails::Create());
  resolver->Resolve(estimate);
}

}  // namespace

StorageAccessHandle::StorageAccessHandle(
    LocalDOMWindow& window,
    const StorageAccessTypes* storage_access_types,
    const ScriptState* script_state)
    : Supplement<LocalDOMWindow>(window),
      storage_access_types_(storage_access_types) {
  // Skip request-time use counters and preemptive IPCs for storage-gated
  // capabilities when the requesting world cannot access storage; ungated
  // capabilities still record request-time counters and preempt IPCs normally.
  CHECK(script_state);
  const bool can_access_storage =
      !script_state->World().IsRestrictedIsolatedWorld();
  window.CountUse(
      WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies);
  if (storage_access_types_->all()) {
    window.CountUse(
        WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_all);
  }
  if (storage_access_types_->cookies()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_cookies);
  }
  if (can_access_storage && storage_access_types_->sessionStorage()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage);
  }
  if (can_access_storage && storage_access_types_->localStorage()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage);
  }
  if (can_access_storage && storage_access_types_->indexedDB()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB);
  }
  if (storage_access_types_->locks()) {
    window.CountUse(
        WebFeature::kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks);
  }
  if (can_access_storage && storage_access_types_->caches()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches);
  }
  if (can_access_storage && storage_access_types_->getDirectory()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory);
  }
  if (can_access_storage && storage_access_types_->estimate()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate);
  }
  if (storage_access_types_->createObjectURL()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_createObjectURL);
  }
  if (storage_access_types_->revokeObjectURL()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_revokeObjectURL);
  }
  if (storage_access_types_->broadcastChannel()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_BroadcastChannel);
  }
  if (can_access_storage && storage_access_types_->sharedWorker()) {
    window.CountUse(
        WebFeature::
            kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker);
  }
  // StorageAccessHandle is constructed in a promise, so while we are 'awaiting'
  // we should preempt the IPC we know we will need (and let local/session
  // storage have a chance to load from disk if needed) to ensure the latency of
  // synchronous methods stays low.
  if (can_access_storage && (storage_access_types_->all() ||
                             storage_access_types_->sessionStorage())) {
    GlobalStorageAccessHandle::From(window).GetSessionStorageArea();
  }
  if (can_access_storage &&
      (storage_access_types_->all() || storage_access_types_->localStorage())) {
    GlobalStorageAccessHandle::From(window).GetLocalStorageArea();
  }
  if (can_access_storage &&
      (storage_access_types_->all() || storage_access_types_->indexedDB())) {
    GlobalStorageAccessHandle::From(window).GetIDBFactory();
  }
  if (storage_access_types_->all() || storage_access_types_->locks()) {
    GlobalStorageAccessHandle::From(window).GetLockManager();
  }
  if (can_access_storage &&
      (storage_access_types_->all() || storage_access_types_->caches())) {
    GlobalStorageAccessHandle::From(window).GetCacheStorage();
  }
  if (can_access_storage &&
      (storage_access_types_->all() || storage_access_types_->getDirectory())) {
    GlobalStorageAccessHandle::From(window).GetRemote();
  }
  if (can_access_storage &&
      (storage_access_types_->all() || storage_access_types_->estimate())) {
    GlobalStorageAccessHandle::From(window).GetRemote();
  }
  if (storage_access_types_->all() ||
      storage_access_types_->createObjectURL() ||
      storage_access_types_->revokeObjectURL() ||
      (can_access_storage && storage_access_types_->sharedWorker())) {
    GlobalStorageAccessHandle::From(window).GetPublicURLManager();
  }
  if (storage_access_types_->all() ||
      storage_access_types_->broadcastChannel()) {
    GlobalStorageAccessHandle::From(window).GetBroadcastChannelProvider();
  }
  if (can_access_storage &&
      (storage_access_types_->all() || storage_access_types_->sharedWorker())) {
    GlobalStorageAccessHandle::From(window).GetSharedWorkerConnector();
  }
}

void StorageAccessHandle::Trace(Visitor* visitor) const {
  visitor->Trace(storage_access_types_);
  ScriptWrappable::Trace(visitor);
  Supplement<LocalDOMWindow>::Trace(visitor);
}

StorageArea* StorageAccessHandle::sessionStorage(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() &&
      !storage_access_types_->sessionStorage()) {
    exception_state.ThrowSecurityError(kSessionStorageNotRequested);
    return nullptr;
  }
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
    return nullptr;
  }
  LocalDOMWindow* window = GetSupplementable();
  window->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_sessionStorage_Use);
  StorageArea* session_storage_area =
      GlobalStorageAccessHandle::From(*window).GetSessionStorageArea();
  if (!session_storage_area) {
    return nullptr;
  }
  if (window->GetSecurityOrigin()->IsLocal()) {
    window->CountUse(WebFeature::kFileAccessedSessionStorage);
  }
  if (!session_storage_area->CanAccessStorage()) {
    exception_state.ThrowSecurityError(StorageArea::kAccessDeniedMessage);
    return nullptr;
  }
  return session_storage_area;
}

StorageArea* StorageAccessHandle::localStorage(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() && !storage_access_types_->localStorage()) {
    exception_state.ThrowSecurityError(kLocalStorageNotRequested);
    return nullptr;
  }
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
    return nullptr;
  }
  LocalDOMWindow* window = GetSupplementable();
  window->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_localStorage_Use);
  StorageArea* local_storage_area =
      GlobalStorageAccessHandle::From(*window).GetLocalStorageArea();
  if (!local_storage_area) {
    return nullptr;
  }
  if (window->GetSecurityOrigin()->IsLocal()) {
    window->CountUse(WebFeature::kFileAccessedLocalStorage);
  }
  if (!local_storage_area->CanAccessStorage()) {
    exception_state.ThrowSecurityError(StorageArea::kAccessDeniedMessage);
    return nullptr;
  }
  return local_storage_area;
}

IDBFactory* StorageAccessHandle::indexedDB(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() && !storage_access_types_->indexedDB()) {
    exception_state.ThrowSecurityError(kIndexedDBNotRequested);
    return nullptr;
  }
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
    return nullptr;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_indexedDB_Use);
  return GlobalStorageAccessHandle::From(*GetSupplementable()).GetIDBFactory();
}

LockManager* StorageAccessHandle::locks(ExceptionState& exception_state) const {
  if (!storage_access_types_->all() && !storage_access_types_->locks()) {
    exception_state.ThrowSecurityError(kLocksNotRequested);
    return nullptr;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_locks_Use);
  return GlobalStorageAccessHandle::From(*GetSupplementable()).GetLockManager();
}

CacheStorage* StorageAccessHandle::caches(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() && !storage_access_types_->caches()) {
    exception_state.ThrowSecurityError(kCachesNotRequested);
    return nullptr;
  }
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
    return nullptr;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_caches_Use);
  return GlobalStorageAccessHandle::From(*GetSupplementable())
      .GetCacheStorage();
}

ScriptPromise<FileSystemDirectoryHandle> StorageAccessHandle::getDirectory(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() && !storage_access_types_->getDirectory()) {
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<FileSystemDirectoryHandle>>(
            script_state, exception_state.GetContext());
    auto promise = resolver->Promise();
    resolver->RejectWithSecurityError(kGetDirectoryNotRequested,
                                      kGetDirectoryNotRequested);
    return promise;
  }
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    if (!script_state->ContextIsValid()) {
      exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
      return EmptyPromise();
    }
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<FileSystemDirectoryHandle>>(
            script_state, exception_state.GetContext());
    auto promise = resolver->Promise();
    resolver->RejectWithSecurityError(kStorageDisabledInIsolatedWorld,
                                      kStorageDisabledInIsolatedWorld);
    return promise;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_getDirectory_Use);
  return StorageManagerFileSystemAccess::CheckStorageAccessIsAllowed(
      script_state, exception_state,
      BindOnce(&StorageAccessHandle::GetDirectoryImpl,
               WrapWeakPersistent(this)));
}

void StorageAccessHandle::GetDirectoryImpl(
    ScriptPromiseResolver<FileSystemDirectoryHandle>* resolver) const {
  HeapMojoRemote<mojom::blink::StorageAccessHandle>& remote =
      GlobalStorageAccessHandle::From(*GetSupplementable()).GetRemote();
  if (!remote) {
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError));
    return;
  }
  remote->GetDirectory(
      BindOnce(&StorageManagerFileSystemAccess::DidGetSandboxedFileSystem,
               WrapPersistent(resolver)));
}

ScriptPromise<StorageEstimate> StorageAccessHandle::estimate(
    ScriptState* script_state,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() && !storage_access_types_->estimate()) {
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<StorageEstimate>>(
            script_state, exception_state.GetContext());
    auto promise = resolver->Promise();
    resolver->RejectWithSecurityError(kEstimateNotRequested,
                                      kEstimateNotRequested);
    return promise;
  }
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    if (!script_state->ContextIsValid()) {
      exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
      return EmptyPromise();
    }
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<StorageEstimate>>(
            script_state, exception_state.GetContext());
    auto promise = resolver->Promise();
    resolver->RejectWithSecurityError(kStorageDisabledInIsolatedWorld,
                                      kStorageDisabledInIsolatedWorld);
    return promise;
  }
  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<StorageEstimate>>(
      script_state, exception_state.GetContext());
  auto promise = resolver->Promise();
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_estimate_Use);
  HeapMojoRemote<mojom::blink::StorageAccessHandle>& remote =
      GlobalStorageAccessHandle::From(*GetSupplementable()).GetRemote();
  if (!remote) {
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError));
    return promise;
  }
  remote->Estimate(blink::BindOnce(&EstimateImplAfterRemoteEstimate,
                                   WrapPersistent(resolver)));
  return promise;
}

String StorageAccessHandle::createObjectURL(
    Blob* blob,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() &&
      !storage_access_types_->createObjectURL()) {
    exception_state.ThrowSecurityError(kCreateObjectURLNotRequested);
    return "";
  }
  PublicURLManager* public_url_manager =
      GlobalStorageAccessHandle::From(*GetSupplementable())
          .GetPublicURLManager();
  if (!public_url_manager) {
    return "";
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_createObjectURL_Use);
  GetSupplementable()->CountUse(WebFeature::kCreateObjectURLBlob);
  CHECK(blob);
  return public_url_manager->RegisterUrl(blob);
}

void StorageAccessHandle::revokeObjectURL(
    const String& url,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() &&
      !storage_access_types_->revokeObjectURL()) {
    exception_state.ThrowSecurityError(kRevokeObjectURLNotRequested);
    return;
  }
  PublicURLManager* public_url_manager =
      GlobalStorageAccessHandle::From(*GetSupplementable())
          .GetPublicURLManager();
  if (!public_url_manager) {
    return;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_revokeObjectURL_Use);
  KURL resolved_url(NullUrl(), url);
  GetSupplementable()->GetExecutionContext()->RemoveURLFromMemoryCache(
      resolved_url);
  public_url_manager->Revoke(resolved_url);
}

BroadcastChannel* StorageAccessHandle::BroadcastChannel(
    ExecutionContext* execution_context,
    const String& name,
    ExceptionState& exception_state) const {
  if (!storage_access_types_->all() &&
      !storage_access_types_->broadcastChannel()) {
    exception_state.ThrowSecurityError(kBroadcastChannelNotRequested);
    return nullptr;
  }
  HeapMojoAssociatedRemote<mojom::blink::BroadcastChannelProvider>&
      broadcast_channel_provider =
          GlobalStorageAccessHandle::From(*GetSupplementable())
              .GetBroadcastChannelProvider();
  if (!broadcast_channel_provider) {
    return nullptr;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_BroadcastChannel_Use);
  return MakeGarbageCollected<blink::BroadcastChannel>(
      PassKey(), execution_context, name, broadcast_channel_provider.get());
}

blink::SharedWorker* StorageAccessHandle::SharedWorker(
    ScriptState* script_state,
    const V8UnionTrustedScriptURLOrUSVString* url,
    const V8UnionSharedWorkerOptionsOrString* name_or_options,
    ExceptionState& exception_state) const {
  if (script_state->World().IsRestrictedIsolatedWorld()) {
    exception_state.ThrowSecurityError(kStorageDisabledInIsolatedWorld);
    return nullptr;
  }
  ExecutionContext* context = ExecutionContext::From(script_state);
  String compliant_url = TrustedTypesCheckForScriptURL(
      url, context, trusted_types_names::kStorageAccessHandle,
      trusted_types_names::kSharedWorker, exception_state);
  if (exception_state.HadException()) {
    return nullptr;
  }

  if (!storage_access_types_->all() && !storage_access_types_->sharedWorker()) {
    exception_state.ThrowSecurityError(kSharedWorkerNotRequested);
    return nullptr;
  }
  HeapMojoRemote<mojom::blink::SharedWorkerConnector>& shared_worker_connector =
      GlobalStorageAccessHandle::From(*GetSupplementable())
          .GetSharedWorkerConnector();
  if (!shared_worker_connector) {
    return nullptr;
  }
  PublicURLManager* public_url_manager =
      GlobalStorageAccessHandle::From(*GetSupplementable())
          .GetPublicURLManager();
  if (!public_url_manager) {
    return nullptr;
  }
  GetSupplementable()->CountUse(
      WebFeature::
          kStorageAccessAPI_requestStorageAccess_BeyondCookies_SharedWorker_Use);
  return SharedWorker::Create(PassKey(), script_state, compliant_url,
                              name_or_options, exception_state,
                              public_url_manager, &shared_worker_connector);
}

namespace bindings {

ExecutionContext* ExecutionContextFromV8Wrappable(
    const StorageAccessHandle* storage_access_handle) {
  return storage_access_handle->GetSupplementable();
}

}  // namespace bindings

}  // namespace blink
