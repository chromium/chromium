// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/java/gin_java_bridge_dispatcher_host.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/browser/android/java/gin_java_bound_object_delegate.h"
#include "content/browser/android/java/java_bridge_thread.h"
#include "content/browser/renderer_host/agent_scheduling_group_host.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/android/gin_java_bridge_value.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#error "JavaBridge only supports OS_ANDROID"
#endif

namespace content {

class GinJavaBridgeDispatcherHost::DocumentHost
    : public DocumentUserData<GinJavaBridgeDispatcherHost::DocumentHost> {
 public:
  ~DocumentHost() override {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    if (!dispatcher_host_) {
      return;
    }
    auto& rfhi = static_cast<RenderFrameHostImpl&>(render_frame_host());
    bool is_replacing_initial_empty_document =
        rfhi.IsRenderFrameLive() && !rfhi.IsPendingDeletion() &&
        !rfhi.IsInBackForwardCache() && rfhi.is_initial_empty_document();
    if (is_replacing_initial_empty_document) {
      CHECK(preserved_tokens_.empty());
      if (primary_token_) {
        dispatcher_host_->OnInitialEmptyDocumentReplaced(
            rfhi.GetGlobalId(), *primary_token_, rfhi.GetLastCommittedOrigin(),
            was_initially_unowned_main_frame_);
      }
      return;
    }
    if (primary_token_) {
      dispatcher_host_->RemoveDocument(*primary_token_);
    }
    for (const auto& token : preserved_tokens_) {
      dispatcher_host_->RemoveDocument(token);
    }
  }

  const std::optional<blink::DocumentToken>& primary_token() const {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    return primary_token_;
  }

  void SetPrimaryToken(const blink::DocumentToken& token) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    CHECK_EQ(token, render_frame_host().GetDocumentToken());
    if (primary_token_) {
      preserved_tokens_.push_back(*primary_token_);
    }
    primary_token_ = token;
  }

  void AddPreservedToken(const blink::DocumentToken& token) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    preserved_tokens_.push_back(token);
  }

 private:
  friend class DocumentUserData<GinJavaBridgeDispatcherHost::DocumentHost>;

  DocumentHost(RenderFrameHost* rfh,
               base::WeakPtr<GinJavaBridgeDispatcherHost> dispatcher_host)
      : DocumentUserData(rfh),
        dispatcher_host_(std::move(dispatcher_host)),
        was_initially_unowned_main_frame_(
            !rfh->GetParentOrOuterDocument() && dispatcher_host_ &&
            dispatcher_host_->web_contents() &&
            !dispatcher_host_->web_contents()->HasOpener()) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
  }

  base::WeakPtr<GinJavaBridgeDispatcherHost> dispatcher_host_;
  // Captured at creation time for legacy SDK <= M WebViews
  // (`reuse_global_for_unowned_main_frame`), where Blink reuses an unowned
  // main frame's initial empty document DOMWindow across cross-origin first
  // navigations.
  const bool was_initially_unowned_main_frame_;
  // The token for the current document, if any.
  std::optional<blink::DocumentToken> primary_token_;
  // Any previous values of primary_token_ that have been associated with this
  // DocumentHost and replaced through same-origin navigations or on SDK <= M.
  // Captured so they can be removed from the dispatcher host on destruction.
  std::vector<blink::DocumentToken> preserved_tokens_;

  DOCUMENT_USER_DATA_KEY_DECL();
};

DOCUMENT_USER_DATA_KEY_IMPL(GinJavaBridgeDispatcherHost::DocumentHost);

GinJavaBridgeDispatcherHost::PendingInitialEmptyDocument::
    PendingInitialEmptyDocument(blink::DocumentToken document_token,
                                url::Origin previous_origin,
                                bool was_unowned_main_frame)
    : document_token(document_token),
      previous_origin(std::move(previous_origin)),
      was_unowned_main_frame(was_unowned_main_frame) {}

GinJavaBridgeDispatcherHost::PendingInitialEmptyDocument::
    PendingInitialEmptyDocument(PendingInitialEmptyDocument&&) = default;

GinJavaBridgeDispatcherHost::PendingInitialEmptyDocument&
GinJavaBridgeDispatcherHost::PendingInitialEmptyDocument::operator=(
    PendingInitialEmptyDocument&&) = default;

GinJavaBridgeDispatcherHost::PendingInitialEmptyDocument::
    ~PendingInitialEmptyDocument() = default;

GinJavaBridgeDispatcherHost::HostReceiverContext::HostReceiverContext(
    const blink::DocumentToken& document_token,
    url::Origin origin)
    : document_token(document_token), origin(std::move(origin)) {}

GinJavaBridgeDispatcherHost::HostReceiverContext::HostReceiverContext(
    HostReceiverContext&&) = default;

GinJavaBridgeDispatcherHost::HostReceiverContext&
GinJavaBridgeDispatcherHost::HostReceiverContext::operator=(
    HostReceiverContext&&) = default;

GinJavaBridgeDispatcherHost::HostReceiverContext::~HostReceiverContext() =
    default;

GinJavaBridgeDispatcherHost::ObjectReceiverContext::ObjectReceiverContext(
    const blink::DocumentToken& document_token,
    url::Origin origin,
    GinJavaBoundObject::ObjectID object_id)
    : document_token(document_token),
      origin(std::move(origin)),
      object_id(object_id) {}

GinJavaBridgeDispatcherHost::ObjectReceiverContext::ObjectReceiverContext(
    ObjectReceiverContext&&) = default;

GinJavaBridgeDispatcherHost::ObjectReceiverContext&
GinJavaBridgeDispatcherHost::ObjectReceiverContext::operator=(
    ObjectReceiverContext&&) = default;

GinJavaBridgeDispatcherHost::ObjectReceiverContext::~ObjectReceiverContext() =
    default;

GinJavaBridgeDispatcherHost::GinJavaBridgeDispatcherHost(
    WebContents* web_contents,
    const base::android::JavaRef<jobject>& retained_object_set)
    : RefCountedDeleteOnSequence<GinJavaBridgeDispatcherHost>(
          base::SequencedTaskRunner::GetCurrentDefault()),
      WebContentsObserver(web_contents),
      retained_object_set_(base::android::AttachCurrentThread(),
                           retained_object_set),
      mojo_skip_clear_on_main_document_(
          base::FeatureList::IsEnabled(
              features::
                  kGinJavaBridgeMojoSkipClearObjectsOnMainDocumentReady)) {
  CHECK(!retained_object_set.is_null(), base::NotFatalUntil::M159);
}

GinJavaBridgeDispatcherHost::~GinJavaBridgeDispatcherHost() = default;

GinJavaBridgeDispatcherHost::DocumentHost&
GinJavaBridgeDispatcherHost::GetOrCreateDocumentHost(
    RenderFrameHost* frame_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (auto* document_host = DocumentHost::GetForCurrentDocument(frame_host)) {
    return *document_host;
  }
  DocumentHost::CreateForCurrentDocument(frame_host,
                                         weak_factory_.GetWeakPtr());
  return *DocumentHost::GetForCurrentDocument(frame_host);
}

bool GinJavaBridgeDispatcherHost::HasAllowedNamedObjectForOrigin(
    const url::Origin& origin) const {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  return std::ranges::any_of(named_objects_, [&origin](const auto& entry) {
    return entry.second.matcher->data.Matches(origin);
  });
}
void GinJavaBridgeDispatcherHost::SendHostForDocument(
    RenderFrameHost* frame_host,
    const blink::DocumentToken& document_token,
    url::Origin origin) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  mojo::PendingRemote<mojom::GinJavaBridgeHost> host_remote;
  JavaBridgeThread::GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &GinJavaBridgeDispatcherHost::BindNewHostOnBackgroundThread,
          scoped_refptr<GinJavaBridgeDispatcherHost>(this), document_token,
          std::move(origin), host_remote.InitWithNewPipeAndPassReceiver()));
  GetJavaBridge(frame_host, /*should_create=*/true)
      ->SetHost(document_token, std::move(host_remote));
}

void GinJavaBridgeDispatcherHost::EnsureHostForCurrentDocument(
    RenderFrameHost* frame_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  auto* rfhi = static_cast<RenderFrameHostImpl*>(frame_host);
  // Speculative and pending-commit RenderFrameHosts do not have a committed
  // DocumentToken yet; they receive their host in ReadyToCommitNavigation().
  if (named_objects_.empty() || !frame_host->IsRenderFrameLive() ||
      rfhi->IsPendingDeletion() ||
      rfhi->lifecycle_state() ==
          RenderFrameHostImpl::LifecycleStateImpl::kSpeculative ||
      rfhi->lifecycle_state() ==
          RenderFrameHostImpl::LifecycleStateImpl::kPendingCommit) {
    return;
  }
  const url::Origin& origin = frame_host->GetLastCommittedOrigin();
  if (!HasAllowedNamedObjectForOrigin(origin)) {
    return;
  }
  DocumentHost& document_host = GetOrCreateDocumentHost(frame_host);
  if (!document_host.primary_token()) {
    document_host.SetPrimaryToken(frame_host->GetDocumentToken());
    SendHostForDocument(frame_host, *document_host.primary_token(), origin);
  }
}

void GinJavaBridgeDispatcherHost::RemoveDocument(
    const blink::DocumentToken& document_token) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  JavaBridgeThread::GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &GinJavaBridgeDispatcherHost::RemoveDocumentOnBackgroundThread,
          scoped_refptr<GinJavaBridgeDispatcherHost>(this), document_token));
}

void GinJavaBridgeDispatcherHost::OnInitialEmptyDocumentReplaced(
    GlobalRenderFrameHostId frame_id,
    const blink::DocumentToken& document_token,
    url::Origin previous_origin,
    bool was_unowned_main_frame) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  PendingInitialEmptyDocument pending_initial_document(
      document_token, std::move(previous_origin), was_unowned_main_frame);
  // Leaves pending_initial_document unmoved if inserted is false.
  auto [it, inserted] = pending_initial_empty_documents_.try_emplace(
      frame_id, std::move(pending_initial_document));
  if (!inserted) {
    RemoveDocument(it->second.document_token);
    it->second = std::move(pending_initial_document);
  }
}

void GinJavaBridgeDispatcherHost::BindNewHostOnBackgroundThread(
    const blink::DocumentToken& document_token,
    url::Origin origin,
    mojo::PendingReceiver<mojom::GinJavaBridgeHost> host) {
  CHECK(JavaBridgeThread::CurrentlyOn(), base::NotFatalUntil::M159);
  receivers_.Add(this, std::move(host),
                 HostReceiverContext(document_token, std::move(origin)));
}

void GinJavaBridgeDispatcherHost::UpdateDocumentOriginOnBackgroundThread(
    const blink::DocumentToken& document_token,
    url::Origin new_origin) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  // Only called for legacy SDK <= M WebViews
  // (`reuse_global_for_unowned_main_frame`), where Blink reuses an unowned
  // initial empty main frame's DOMWindow (initially a unique opaque origin
  // with no precursor) across its first navigation to `new_origin`.
  std::optional<url::Origin> previous_origin;
  for (const auto& [receiver_id, context] : receivers_.GetAllContexts()) {
    if (context->document_token == document_token) {
      CHECK(context->origin.opaque() &&
            !context->origin.GetTupleOrPrecursorTupleIfOpaque().IsValid());
      previous_origin = std::move(context->origin);
      context->origin = new_origin;
    }
  }
  for (const auto& [receiver_id, context] :
       object_receivers_.GetAllContexts()) {
    if (context->document_token == document_token) {
      CHECK(context->origin.opaque() &&
            !context->origin.GetTupleOrPrecursorTupleIfOpaque().IsValid());
      previous_origin = std::move(context->origin);
      context->origin = new_origin;
    }
  }
  if (previous_origin) {
    base::AutoLock locker(objects_lock_);
    for (const auto& [object_id, object] : objects_) {
      object->ReplaceTransientOrigin(*previous_origin, new_origin);
    }
  }
}

void GinJavaBridgeDispatcherHost::RemoveDocumentOnBackgroundThread(
    const blink::DocumentToken& document_token) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  for (const auto& [receiver_id, context] : receivers_.GetAllContexts()) {
    if (context->document_token == document_token) {
      receivers_.Remove(receiver_id);
    }
  }
  for (const auto& [receiver_id, context] :
       object_receivers_.GetAllContexts()) {
    if (context->document_token == document_token) {
      object_receivers_.Remove(receiver_id);
    }
  }
  base::AutoLock locker(objects_lock_);
  for (auto iter = objects_.begin(); iter != objects_.end();) {
    scoped_refptr<GinJavaBoundObject> object = iter->second;
    object->RemoveHolder(document_token);
    if (!object->IsNamed() && !object->HasHolders()) {
      RemoveFromRetainedObjectSetLocked(object->GetWeakRef());
      iter = objects_.erase(iter);
    } else {
      ++iter;
    }
  }
}

void GinJavaBridgeDispatcherHost::ClearAllReceivers() {
  CHECK(JavaBridgeThread::CurrentlyOn(), base::NotFatalUntil::M159);
  receivers_.set_disconnect_handler({});
  receivers_.Clear();
  object_receivers_.set_disconnect_handler({});
  object_receivers_.Clear();
}

mojom::GinJavaBridge* GinJavaBridgeDispatcherHost::GetJavaBridge(
    RenderFrameHost* frame_host,
    bool should_create) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  auto routing_id = frame_host->GetGlobalId();
  auto it = remotes_.find(routing_id);
  if (it == remotes_.end()) {
    if (!should_create) {
      return nullptr;
    }
    CHECK(frame_host->IsRenderFrameLive());
    auto& bound_remote = remotes_[routing_id];
    frame_host->GetRemoteAssociatedInterfaces()->GetInterface(
        bound_remote.BindNewEndpointAndPassReceiver());
    bound_remote.set_disconnect_handler(
        base::BindOnce(&GinJavaBridgeDispatcherHost::RemoteDisconnected,
                       base::Unretained(this), routing_id));

    // Initialize with all the current named objects.
    for (auto& object : named_objects_) {
      bound_remote->AddNamedObject(object.first, object.second.object_id,
                                   object.second.matcher->data);
    }

    return bound_remote.get();
  }
  return it->second.get();
}

void GinJavaBridgeDispatcherHost::RemoteDisconnected(
    const content::GlobalRenderFrameHostId& routing_id) {
  remotes_.erase(routing_id);
}

WebContentsImpl* GinJavaBridgeDispatcherHost::web_contents() const {
  return static_cast<WebContentsImpl*>(WebContentsObserver::web_contents());
}

void GinJavaBridgeDispatcherHost::RenderFrameCreated(
    RenderFrameHost* render_frame_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  if (named_objects_.empty()) {
    return;
  }

  GetJavaBridge(render_frame_host, /*should_create=*/true);
  EnsureHostForCurrentDocument(render_frame_host);
}

void GinJavaBridgeDispatcherHost::RenderFrameDeleted(
    RenderFrameHost* render_frame_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  const GlobalRenderFrameHostId frame_id = render_frame_host->GetGlobalId();
  remotes_.erase(frame_id);
  if (DocumentHost::GetForCurrentDocument(render_frame_host)) {
    // Clean up DocumentHost in case of a renderer crash
    DocumentHost::DeleteForCurrentDocument(render_frame_host);
  }
  auto it = pending_initial_empty_documents_.find(frame_id);
  if (it != pending_initial_empty_documents_.end()) {
    const blink::DocumentToken token = it->second.document_token;
    pending_initial_empty_documents_.erase(it);
    RemoveDocument(token);
  }
}

void GinJavaBridgeDispatcherHost::ReadyToCommitNavigation(
    NavigationHandle* navigation_handle) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  auto* navigation_request = NavigationRequest::From(navigation_handle);
  if (navigation_request->IsSameDocument() ||
      navigation_request->IsPageActivation()) {
    return;
  }
  RenderFrameHost* frame_host = navigation_request->GetRenderFrameHost();
  const url::Origin& origin_to_commit =
      navigation_request->commit_params().origin_to_commit;
  if (!HasAllowedNamedObjectForOrigin(origin_to_commit) ||
      !frame_host->IsRenderFrameLive()) {
    return;
  }
  const blink::DocumentToken document_token =
      navigation_request->GetDocumentToken();
  auto [it, inserted] = pending_commit_tokens_.emplace(
      navigation_request->GetNavigationId(), document_token);
  if (!inserted) {
    RemoveDocument(it->second);
    it->second = document_token;
  }
  SendHostForDocument(frame_host, document_token, origin_to_commit);
}

void GinJavaBridgeDispatcherHost::DidFinishNavigation(
    NavigationHandle* navigation_handle) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  std::optional<blink::DocumentToken> committed_token;
  if (auto it =
          pending_commit_tokens_.find(navigation_handle->GetNavigationId());
      it != pending_commit_tokens_.end()) {
    committed_token = it->second;
    pending_commit_tokens_.erase(it);
  }

  if (!navigation_handle->HasCommitted()) {
    if (committed_token) {
      RemoveDocument(*committed_token);
    }
    return;
  }
  if (navigation_handle->IsSameDocument() ||
      navigation_handle->IsPageActivation()) {
    CHECK(!committed_token);
    return;
  }

  RenderFrameHost* rfh = navigation_handle->GetRenderFrameHost();
  if (committed_token) {
    DocumentHost& document_host = GetOrCreateDocumentHost(rfh);
    if (document_host.primary_token()) {
      document_host.AddPreservedToken(*committed_token);
    } else {
      document_host.SetPrimaryToken(*committed_token);
    }
  }

  // When performing a same-origin navigation from an initial empty document
  // (or when `reuse_global_for_unowned_main_frame` is enabled for legacy
  // WebView apps targeting SDK <= M), Blink reuses the DOMWindow and script
  // context, so we must preserve any already-injected bindings until the next
  // navigation.
  auto it = pending_initial_empty_documents_.find(rfh->GetGlobalId());
  if (it == pending_initial_empty_documents_.end()) {
    return;
  }
  PendingInitialEmptyDocument pending_initial = std::move(it->second);
  pending_initial_empty_documents_.erase(it);

  const url::Origin& previous_origin = pending_initial.previous_origin;
  const url::Origin& new_origin = rfh->GetLastCommittedOrigin();
  const bool same_origin = (new_origin == previous_origin);
  // Legacy SDK <= M WebViews set `reuse_global_for_unowned_main_frame`, which
  // grants universal access to an unowned main frame's initial empty document
  // so Blink reuses its DOMWindow even across a cross-origin first navigation.
  const bool unowned_main_frame_window_reused =
      pending_initial.was_unowned_main_frame && previous_origin.opaque() &&
      !previous_origin.GetTupleOrPrecursorTupleIfOpaque().IsValid() &&
      web_contents() &&
      web_contents()
          ->GetOrCreateWebPreferences()
          .reuse_global_for_unowned_main_frame;
  if (same_origin || unowned_main_frame_window_reused) {
    if (!same_origin) {
      // Update the preserved receivers' origin on JavaBridgeThread from the
      // initial opaque origin to `new_origin` when the frame gets reused.
      JavaBridgeThread::GetTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(&GinJavaBridgeDispatcherHost::
                             UpdateDocumentOriginOnBackgroundThread,
                         scoped_refptr<GinJavaBridgeDispatcherHost>(this),
                         pending_initial.document_token, new_origin));
    }
    DocumentHost& document_host = GetOrCreateDocumentHost(rfh);
    document_host.AddPreservedToken(pending_initial.document_token);
  } else {
    // This is done by the DocumentHost destructor for all navigations that
    // are not from an initial empty document.
    RemoveDocument(pending_initial.document_token);
  }
}

void GinJavaBridgeDispatcherHost::WebContentsDestroyed() {
  pending_commit_tokens_.clear();
  pending_initial_empty_documents_.clear();
  JavaBridgeThread::GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&GinJavaBridgeDispatcherHost::ClearAllReceivers, this));
}

void GinJavaBridgeDispatcherHost::AddObjectToRetainedSetLocked(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& object) {
  base::android::ScopedJavaLocalRef<jobject> retained_object_set =
      retained_object_set_.get(env);
  if (!retained_object_set.is_null()) {
    jni_zero::CollectionAdd(env, retained_object_set, object);
  }
}

GinJavaBoundObject::ObjectID GinJavaBridgeDispatcherHost::FindOrAddNamedObject(
    const base::android::JavaRef<jobject>& object,
    const base::android::JavaRef<jclass>& safe_annotation_clazz,
    GinJavaBoundObject::OriginMatcherRef matcher) {
  JNIEnv* env = base::android::AttachCurrentThread();
  base::AutoLock locker(objects_lock_);
  auto iter = FindObjectLocked(env, object);
  if (iter != objects_.end()) {
    iter->second->AddName(std::move(matcher));
    return iter->first;
  }

  scoped_refptr<GinJavaBoundObject> new_object =
      GinJavaBoundObject::CreateNamed(JavaObjectWeakGlobalRef(env, object),
                                      safe_annotation_clazz,
                                      std::move(matcher));
  GinJavaBoundObject::ObjectID object_id = next_object_id_++;
  objects_.emplace(object_id, std::move(new_object));
  AddObjectToRetainedSetLocked(env, object);
  return object_id;
}

GinJavaBoundObject::ObjectID
GinJavaBridgeDispatcherHost::FindOrAddTransientObject(
    const base::android::JavaRef<jobject>& object,
    const base::android::JavaRef<jclass>& safe_annotation_clazz,
    const blink::DocumentToken& holder,
    const url::Origin& origin) {
  JNIEnv* env = base::android::AttachCurrentThread();
  base::AutoLock locker(objects_lock_);
  auto iter = FindObjectLocked(env, object);
  if (iter != objects_.end()) {
    iter->second->AddHolder(holder);
    iter->second->AddTransientOrigin(origin);
    return iter->first;
  }

  scoped_refptr<GinJavaBoundObject> new_object =
      GinJavaBoundObject::CreateTransient(JavaObjectWeakGlobalRef(env, object),
                                          safe_annotation_clazz, holder,
                                          origin);
  GinJavaBoundObject::ObjectID object_id = next_object_id_++;
  objects_.emplace(object_id, std::move(new_object));
  AddObjectToRetainedSetLocked(env, object);
  return object_id;
}

GinJavaBridgeDispatcherHost::ObjectMap::iterator
GinJavaBridgeDispatcherHost::FindObjectLocked(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& object) {
  objects_lock_.AssertAcquired();
  for (auto iter = objects_.begin(); iter != objects_.end(); ++iter) {
    if (object.IsSameObject(env, iter->second->GetLocalRef(env))) {
      return iter;
    }
  }
  return objects_.end();
}

JavaObjectWeakGlobalRef GinJavaBridgeDispatcherHost::GetObjectWeakRef(
    GinJavaBoundObject::ObjectID object_id) {
  base::AutoLock locker(objects_lock_);
  scoped_refptr<GinJavaBoundObject> object = FindObjectLocked(object_id);
  if (!object) {
    return JavaObjectWeakGlobalRef();
  }
  if (current_invocation_origin_ &&
      !object->IsAllowedForOrigin(*current_invocation_origin_,
                                  /*include_removed=*/true)) {
    // Removed origins are included here to prevent a renderer kill if the
    // message arrives after a navigation. We only want to mark the message as
    // bad if the renderer never had access to the object.
    current_invocation_had_unauthorized_arg_ = true;
    return JavaObjectWeakGlobalRef();
  }
  return object->GetWeakRef();
}

void GinJavaBridgeDispatcherHost::RemoveFromRetainedObjectSetLocked(
    const JavaObjectWeakGlobalRef& ref) {
  objects_lock_.AssertAcquired();
  JNIEnv* env = base::android::AttachCurrentThread();
  base::android::ScopedJavaLocalRef<jobject> retained_object_set =
      retained_object_set_.get(env);
  if (!retained_object_set.is_null()) {
    jni_zero::CollectionRemove(env, retained_object_set, ref.get(env));
  }
}

void GinJavaBridgeDispatcherHost::AddNamedObject(
    const std::string& name,
    const base::android::JavaRef<jobject>& object,
    const base::android::JavaRef<jclass>& safe_annotation_clazz,
    origin_matcher::OriginMatcher matcher) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  NamedObjectMap::iterator iter = named_objects_.find(name);
  if (iter != named_objects_.end()) {
    JNIEnv* env = base::android::AttachCurrentThread();
    base::AutoLock locker(objects_lock_);
    auto obj_iter = objects_.find(iter->second.object_id);
    if (obj_iter != objects_.end() &&
        object.IsSameObject(env, obj_iter->second->GetLocalRef(env)) &&
        iter->second.matcher->data == matcher) {
      // Nothing to do.
      return;
    }
  }

  if (iter != named_objects_.end()) {
    RemoveNamedObject(iter->first);
  }
  auto matcher_ref =
      base::MakeRefCounted<base::RefCountedData<origin_matcher::OriginMatcher>>(
          std::move(matcher));
  GinJavaBoundObject::ObjectID object_id =
      FindOrAddNamedObject(object, safe_annotation_clazz, matcher_ref);

  // We use the serialized string of the matcher and reconstruct it
  // in the render process. We pass this around like this because we can
  // then trust that all the rules being fed to the render process are well
  // formed rules.
  named_objects_[name] = {object_id, matcher_ref};

  web_contents()
      ->GetPrimaryMainFrame()
      ->ForEachRenderFrameHostImplIncludingSpeculative(
          [&name, object_id, &matcher_ref,
           this](RenderFrameHostImpl* render_frame_host) {
            if (!render_frame_host->IsRenderFrameLive()) {
              return;
            }

            GetJavaBridge(render_frame_host, /*should_create=*/true)
                ->AddNamedObject(name, object_id, matcher_ref->data);
            EnsureHostForCurrentDocument(render_frame_host);
          });
}

void GinJavaBridgeDispatcherHost::RemoveNamedObject(
    const std::string& name) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  NamedObjectMap::iterator iter = named_objects_.find(name);
  if (iter == named_objects_.end()) {
    return;
  }

  // |name| may come from |named_objects_|. Make a copy of name so that if
  // |name| is from |named_objects_| it'll be valid after the remove below.
  const std::string copied_name(name);

  {
    base::AutoLock locker(objects_lock_);
    auto obj_iter = objects_.find(iter->second.object_id);
    if (obj_iter != objects_.end()) {
      obj_iter->second->RemoveName(iter->second.matcher);
    }
  }
  named_objects_.erase(iter);

  web_contents()
      ->GetPrimaryMainFrame()
      ->ForEachRenderFrameHostImplIncludingSpeculative(
          [&copied_name, this](RenderFrameHostImpl* render_frame_host) {
            if (!render_frame_host->IsRenderFrameLive()) {
              return;
            }

            auto* bridge =
                GetJavaBridge(render_frame_host, /*should_create=*/false);
            if (!bridge) {
              return;
            }
            bridge->RemoveNamedObject(copied_name);
          });
}

void GinJavaBridgeDispatcherHost::SetAllowObjectContentsInspection(bool allow) {
  if (!JavaBridgeThread::CurrentlyOn()) {
    JavaBridgeThread::GetTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &GinJavaBridgeDispatcherHost::SetAllowObjectContentsInspection,
            this, allow));
    return;
  }
  allow_object_contents_inspection_ = allow;
}

void GinJavaBridgeDispatcherHost::PrimaryMainDocumentElementAvailable() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  // If we are skipping clearing on main document return early.
  if (mojo_skip_clear_on_main_document_) {
    return;
  }
  // Called when the window object has been cleared in the main frame.
  // That means, all sub-frames have also been cleared, so only named
  // objects survived.
  JNIEnv* env = base::android::AttachCurrentThread();
  base::AutoLock locker(objects_lock_);
  base::android::ScopedJavaLocalRef<jobject> retained_object_set =
      retained_object_set_.get(env);
  if (!retained_object_set.is_null()) {
    jni_zero::CollectionClear(env, retained_object_set);
  }
  auto iter = objects_.begin();
  while (iter != objects_.end()) {
    if (iter->second->IsNamed()) {
      if (!retained_object_set.is_null()) {
        jni_zero::CollectionAdd(env, retained_object_set,
                                iter->second->GetLocalRef(env));
      }
      ++iter;
    } else {
      iter = objects_.erase(iter);
    }
  }
}

scoped_refptr<GinJavaBoundObject> GinJavaBridgeDispatcherHost::FindObject(
    GinJavaBoundObject::ObjectID object_id) {
  // Can be called on any thread.
  base::AutoLock locker(objects_lock_);
  return FindObjectLocked(object_id);
}

scoped_refptr<GinJavaBoundObject> GinJavaBridgeDispatcherHost::FindObjectLocked(
    GinJavaBoundObject::ObjectID object_id) {
  objects_lock_.AssertAcquired();
  auto iter = objects_.find(object_id);
  if (iter != objects_.end()) {
    return iter->second;
  }
  LOG(ERROR) << "WebView: Unknown object: " << object_id;
  return nullptr;
}

bool GinJavaBridgeDispatcherHost::OnInvokeMethod(
    const blink::DocumentToken& document_token,
    const url::Origin& document_origin,
    GinJavaBoundObject::ObjectID object_id,
    const std::string& method_name,
    const base::ListValue& arguments,
    base::ListValue* wrapped_result,
    content::mojom::GinJavaBridgeError* error_code) {
  CHECK(JavaBridgeThread::CurrentlyOn(), base::NotFatalUntil::M159);
  scoped_refptr<GinJavaBoundObject> object = FindObject(object_id);
  if (!object.get()) {
    wrapped_result->Append(base::Value());
    *error_code = mojom::GinJavaBridgeError::kGinJavaBridgeUnknownObjectId;
    return true;
  }

  auto result = base::MakeRefCounted<GinJavaMethodInvocationHelper>(
      std::make_unique<GinJavaBoundObjectDelegate>(object), method_name,
      arguments);
  {
    base::AutoReset<raw_ptr<const url::Origin>> reset_origin(
        &current_invocation_origin_, &document_origin);
    base::AutoReset<bool> reset_unauthorized_arg(
        &current_invocation_had_unauthorized_arg_, false);
    result->Init(this);
    if (current_invocation_had_unauthorized_arg_) {
      return false;
    }
  }
  result->Invoke();
  *error_code = result->GetInvocationError();
  if (result->HoldsPrimitiveResult()) {
    *wrapped_result = result->GetPrimitiveResult().Clone();
  } else if (!result->GetObjectResult().is_null()) {
    GinJavaBoundObject::ObjectID returned_object_id = FindOrAddTransientObject(
        result->GetObjectResult(), result->GetSafeAnnotationClass(),
        document_token, document_origin);
    wrapped_result->Append(base::Value::FromUniquePtrValue(
        GinJavaBridgeValue::CreateObjectIDValue(returned_object_id)));
  } else {
    wrapped_result->Append(base::Value());
  }
  return true;
}

void GinJavaBridgeDispatcherHost::DeleteObjectForDocumentLocked(
    const blink::DocumentToken& document_token,
    GinJavaBoundObject::ObjectID object_id) {
  objects_lock_.AssertAcquired();
  auto iter = objects_.find(object_id);
  if (iter == objects_.end()) {
    return;
  }
  scoped_refptr<GinJavaBoundObject> object = iter->second;
  if (!object->IsNamed()) {
    object->RemoveHolder(document_token);
    if (!object->HasHolders()) {
      RemoveFromRetainedObjectSetLocked(object->GetWeakRef());
      objects_.erase(iter);
    }
  }
}

void GinJavaBridgeDispatcherHost::OnObjectWrapperDeleted(
    const blink::DocumentToken& document_token,
    GinJavaBoundObject::ObjectID object_id) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  base::AutoLock locker(objects_lock_);
  DeleteObjectForDocumentLocked(document_token, object_id);
}

void GinJavaBridgeDispatcherHost::GetObject(
    int32_t object_id,
    mojo::PendingReceiver<mojom::GinJavaBridgeRemoteObject> receiver) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  const HostReceiverContext& host_context = receivers_.current_context();
  const url::Origin& document_origin = host_context.origin;
  {
    base::AutoLock locker(objects_lock_);
    scoped_refptr<GinJavaBoundObject> object = FindObjectLocked(object_id);
    if (!object) {
      return;
    }

    if (!object->IsAllowedForOrigin(document_origin)) {
      // If RemoveNamedObject raced with an in-flight GetObject from a
      // previously allowed origin, drop the receiver without killing the
      // renderer.
      if (!object->IsAllowedForOrigin(document_origin,
                                      /*include_removed=*/true)) {
        receivers_.ReportBadMessage(
            "GinJavaBridge: origin is not allowed to access object");
      }
      return;
    }
    // Add a holder reference because the object may become unnamed
    // yet the renderer can still hold a reference to it. See
    // crbug.com/333171288.
    object->AddHolder(host_context.document_token);
  }

  if (object_receivers_.empty()) {
    object_receivers_.set_disconnect_handler(base::BindRepeating(
        &GinJavaBridgeDispatcherHost::ObjectDisconnected, this));
  }
  object_receivers_.Add(this, std::move(receiver),
                        ObjectReceiverContext(host_context.document_token,
                                              host_context.origin, object_id));
}

void GinJavaBridgeDispatcherHost::ObjectWrapperDeleted(int32_t object_id) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  const HostReceiverContext& host_context = receivers_.current_context();
  OnObjectWrapperDeleted(host_context.document_token, object_id);
}

void GinJavaBridgeDispatcherHost::GetMethods(GetMethodsCallback callback) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  if (!allow_object_contents_inspection_) {
    std::move(callback).Run({});
    return;
  }
  const ObjectReceiverContext& context = object_receivers_.current_context();
  scoped_refptr<GinJavaBoundObject> object = FindObject(context.object_id);
  if (object.get()) {
    std::set<std::string> result = object->GetMethodNames();
    std::move(callback).Run({result.begin(), result.end()});
  } else {
    std::move(callback).Run({});
  }
}

void GinJavaBridgeDispatcherHost::HasMethod(const std::string& method_name,
                                            HasMethodCallback callback) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  const ObjectReceiverContext& context = object_receivers_.current_context();
  scoped_refptr<GinJavaBoundObject> object = FindObject(context.object_id);
  bool result = false;
  if (object.get()) {
    result = object->HasMethod(method_name);
  }
  std::move(callback).Run(result);
}

void GinJavaBridgeDispatcherHost::InvokeMethod(const std::string& method_name,
                                               base::ListValue arguments,
                                               InvokeMethodCallback callback) {
  CHECK(JavaBridgeThread::CurrentlyOn());
  const ObjectReceiverContext& context = object_receivers_.current_context();

  base::ListValue wrapped_result;
  content::mojom::GinJavaBridgeError error_code;
  if (!OnInvokeMethod(context.document_token, context.origin, context.object_id,
                      method_name, arguments, &wrapped_result, &error_code)) {
    {
      base::AutoLock locker(objects_lock_);
      DeleteObjectForDocumentLocked(context.document_token, context.object_id);
    }
    object_receivers_.ReportBadMessage(
        "GinJavaBridge: origin is not allowed to pass object");
    return;
  }
  std::move(callback).Run(error_code, std::move(wrapped_result));
}

void GinJavaBridgeDispatcherHost::ObjectDisconnected() {
  CHECK(JavaBridgeThread::CurrentlyOn());
  const ObjectReceiverContext& context = object_receivers_.current_context();
  OnObjectWrapperDeleted(context.document_token, context.object_id);
}

}  // namespace content
