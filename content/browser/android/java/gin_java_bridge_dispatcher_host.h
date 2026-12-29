// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ANDROID_JAVA_GIN_JAVA_BRIDGE_DISPATCHER_HOST_H_
#define CONTENT_BROWSER_ANDROID_JAVA_GIN_JAVA_BRIDGE_DISPATCHER_HOST_H_

#include <stdint.h>

#include <map>
#include <set>

#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/memory/weak_ptr.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/values.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/browser/android/java/gin_java_bound_object.h"
#include "content/browser/android/java/gin_java_method_invocation_helper.h"
#include "content/common/buildflags.h"
#include "content/common/content_export.h"
#include "content/common/gin_java_bridge.mojom.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

namespace content {

class RenderFrameHost;
class WebContentsImpl;

// This class handles injecting Java objects into a single WebContents /
// WebView. The Java object itself lives in the browser process on a background
// thread, while multiple JavaScript wrapper objects (one per frame) are created
// on the renderer side.  The injected Java objects are identified by ObjectID,
// while wrappers are identified by a pair of (ObjectID, frame_routing_id).
class CONTENT_EXPORT GinJavaBridgeDispatcherHost
    : public base::RefCountedDeleteOnSequence<GinJavaBridgeDispatcherHost>,
      public WebContentsObserver,
      public mojom::GinJavaBridgeHost,
      public mojom::GinJavaBridgeRemoteObject,
      public GinJavaMethodInvocationHelper::DispatcherDelegate {
 public:
  GinJavaBridgeDispatcherHost(WebContents* web_contents,
                              jni_zero::JavaRef<jobject> retained_object_set);

  GinJavaBridgeDispatcherHost(const GinJavaBridgeDispatcherHost&) = delete;
  GinJavaBridgeDispatcherHost& operator=(const GinJavaBridgeDispatcherHost&) =
      delete;

  // Add a JNI object keyed by a name. Only callable by the specified annotation
  // to prevent accidental exposed methods.
  // A matcher must also be provided to specify which origins will have this
  // object injected.
  void AddNamedObject(const std::string& name,
                      jni_zero::JavaRef<jobject> object,
                      jni_zero::JavaRef<jclass> safe_annotation_clazz,
                      origin_matcher::OriginMatcher matcher);
  void RemoveNamedObject(const std::string& name);
  void SetAllowObjectContentsInspection(bool allow);

  // WebContentsObserver
  void RenderFrameCreated(RenderFrameHost* render_frame_host) override;
  void RenderFrameDeleted(RenderFrameHost* render_frame_host) override;
  void ReadyToCommitNavigation(NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(NavigationHandle* navigation_handle) override;
  void WebContentsDestroyed() override;
  void PrimaryMainDocumentElementAvailable() override;

  // GinJavaMethodInvocationHelper::DispatcherDelegate
  jni_zero::ScopedJavaGlobalWeakRef<jobject> GetObjectWeakRef(
      GinJavaBoundObject::ObjectID object_id) override;

  // mojom::GinJavaBridgeHost overrides:
  void GetObject(int32_t object_id,
                 mojo::PendingReceiver<mojom::GinJavaBridgeRemoteObject>
                     receiver) override;
  void ObjectWrapperDeleted(int32_t object_id) override;

  // mojom::GinJavaBridgeRemoteObject overrides:
  void GetMethods(GetMethodsCallback callback) override;
  void HasMethod(const std::string& method_name,
                 HasMethodCallback callback) override;
  void InvokeMethod(const std::string& method_name,
                    base::ListValue arguments,
                    InvokeMethodCallback callback) override;

 private:
  friend class base::RefCountedDeleteOnSequence<GinJavaBridgeDispatcherHost>;
  friend class base::DeleteHelper<GinJavaBridgeDispatcherHost>;
  class DocumentHost;

  struct PendingInitialEmptyDocument {
    PendingInitialEmptyDocument(blink::DocumentToken document_token,
                                url::Origin previous_origin,
                                bool was_unowned_main_frame);
    PendingInitialEmptyDocument(PendingInitialEmptyDocument&&);
    PendingInitialEmptyDocument& operator=(PendingInitialEmptyDocument&&);
    ~PendingInitialEmptyDocument();

    blink::DocumentToken document_token;
    url::Origin previous_origin;
    // Needed for legacy SDK <= M WebViews
    // (`reuse_global_for_unowned_main_frame`), where Blink reuses an unowned
    // main frame's initial empty document DOMWindow across cross-origin first
    // navigations.
    bool was_unowned_main_frame = false;
  };

  struct HostReceiverContext {
    HostReceiverContext(const blink::DocumentToken& document_token,
                        url::Origin origin);
    HostReceiverContext(HostReceiverContext&&);
    HostReceiverContext& operator=(HostReceiverContext&&);
    ~HostReceiverContext();

    blink::DocumentToken document_token;
    url::Origin origin;
  };

  struct ObjectReceiverContext {
    ObjectReceiverContext(const blink::DocumentToken& document_token,
                          url::Origin origin,
                          GinJavaBoundObject::ObjectID object_id);
    ObjectReceiverContext(ObjectReceiverContext&&);
    ObjectReceiverContext& operator=(ObjectReceiverContext&&);
    ~ObjectReceiverContext();

    blink::DocumentToken document_token;
    url::Origin origin;
    GinJavaBoundObject::ObjectID object_id;
  };
  typedef std::map<GinJavaBoundObject::ObjectID,
                   scoped_refptr<GinJavaBoundObject>> ObjectMap;

  ~GinJavaBridgeDispatcherHost() override;

  // Run on the UI thread.
  DocumentHost& GetOrCreateDocumentHost(RenderFrameHost* frame_host);
  bool HasAllowedNamedObjectForOrigin(const url::Origin& origin) const;
  void SendHostForDocument(RenderFrameHost* frame_host,
                           const blink::DocumentToken& document_token,
                           url::Origin origin);
  void EnsureHostForCurrentDocument(RenderFrameHost* frame_host);
  void RemoveDocument(const blink::DocumentToken& document_token);
  void OnInitialEmptyDocumentReplaced(
      GlobalRenderFrameHostId frame_id,
      const blink::DocumentToken& document_token,
      url::Origin previous_origin,
      bool was_unowned_main_frame);
  mojom::GinJavaBridge* GetJavaBridge(RenderFrameHost* frame_host,
                                      bool should_create);
  WebContentsImpl* web_contents() const;
  void RemoteDisconnected(const content::GlobalRenderFrameHostId& routing_id);

  // Run on the background thread.
  void BindNewHostOnBackgroundThread(
      const blink::DocumentToken& document_token,
      url::Origin origin,
      mojo::PendingReceiver<mojom::GinJavaBridgeHost> host);
  // Only called for legacy SDK <= M WebViews
  // (`reuse_global_for_unowned_main_frame`), when an unowned initial empty main
  // frame (unique opaque origin) reuses its DOMWindow across a cross-origin
  // first navigation.
  void UpdateDocumentOriginOnBackgroundThread(
      const blink::DocumentToken& document_token,
      url::Origin new_origin);
  void RemoveDocumentOnBackgroundThread(
      const blink::DocumentToken& document_token);
  void ClearAllReceivers();
  void ObjectDisconnected();
  // Returns false if an object reference in `arguments` is disallowed for
  // `document_origin`.
  bool OnInvokeMethod(const blink::DocumentToken& document_token,
                      const url::Origin& document_origin,
                      GinJavaBoundObject::ObjectID object_id,
                      const std::string& method_name,
                      const base::ListValue& arguments,
                      base::ListValue* result,
                      mojom::GinJavaBridgeError* error_code);
  void OnObjectWrapperDeleted(const blink::DocumentToken& document_token,
                              GinJavaBoundObject::ObjectID object_id);

  // Run on any thread.
  GinJavaBoundObject::ObjectID FindOrAddNamedObject(
      jni_zero::JavaRef<jobject> object,
      jni_zero::JavaRef<jclass> safe_annotation_clazz,
      GinJavaBoundObject::OriginMatcherRef matcher);
  GinJavaBoundObject::ObjectID FindOrAddTransientObject(
      jni_zero::JavaRef<jobject> object,
      jni_zero::JavaRef<jclass> safe_annotation_clazz,
      const blink::DocumentToken& holder,
      const url::Origin& origin);
  scoped_refptr<GinJavaBoundObject> FindObject(
      GinJavaBoundObject::ObjectID object_id);
  scoped_refptr<GinJavaBoundObject> FindObjectLocked(
      GinJavaBoundObject::ObjectID object_id)
      EXCLUSIVE_LOCKS_REQUIRED(objects_lock_);
  ObjectMap::iterator FindObjectLocked(JNIEnv* env,
                                       jni_zero::JavaRef<jobject> object)
      EXCLUSIVE_LOCKS_REQUIRED(objects_lock_);
  void AddObjectToRetainedSetLocked(JNIEnv* env,
                                    jni_zero::JavaRef<jobject> object)
      EXCLUSIVE_LOCKS_REQUIRED(objects_lock_);
  void RemoveFromRetainedObjectSetLocked(
      const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref)
      EXCLUSIVE_LOCKS_REQUIRED(objects_lock_);
  void DeleteObjectForDocumentLocked(const blink::DocumentToken& document_token,
                                     GinJavaBoundObject::ObjectID object_id)
      EXCLUSIVE_LOCKS_REQUIRED(objects_lock_);

  // The following objects are used only on the UI thread.
  struct NamedObject {
    GinJavaBoundObject::ObjectID object_id;
    GinJavaBoundObject::OriginMatcherRef matcher;
  };
  typedef std::map<std::string, NamedObject> NamedObjectMap;
  NamedObjectMap named_objects_;
  std::map<GlobalRenderFrameHostId,
           mojo::AssociatedRemote<mojom::GinJavaBridge>>
      remotes_;
  // Holds DocumentTokens created in ReadyToCommitNavigation for pending-commit
  // navigations until DidFinishNavigation either transfers ownership to
  // DocumentUserData (if the navigation committed) or removes them (if
  // aborted).
  std::map<int64_t, blink::DocumentToken> pending_commit_tokens_;
  // Temporarily holds the DocumentToken across DocumentAssociatedData
  // replacement when an initial empty document commits a navigation, until
  // DidFinishNavigation determines whether the DOMWindow was reused
  // (same-origin, or cross-origin on legacy SDK <= M WebViews) or replaced.
  std::map<GlobalRenderFrameHostId, PendingInitialEmptyDocument>
      pending_initial_empty_documents_;

  // The following objects are used on both threads, so locking must be used.

  GinJavaBoundObject::ObjectID next_object_id_ GUARDED_BY(objects_lock_) = 1;

  // Every time a GinJavaBoundObject backed by a real Java object is
  // created/destroyed, we insert/remove a strong ref to that Java object into
  // this set so that it doesn't get garbage collected while it's still
  // potentially in use. Although the set is managed native side, it's owned
  // and defined in Java so that pushing refs into it does not create new GC
  // roots that would prevent WebContents from being garbage collected.
  // While retained_object_set_ is alive, it contains the exact set of Java
  // objects present in objects_.
  jni_zero::ScopedJavaGlobalWeakRef<jobject> retained_object_set_
      GUARDED_BY(objects_lock_);
  ObjectMap objects_ GUARDED_BY(objects_lock_);
  base::Lock objects_lock_;

  // The following objects are only used on the background thread.
  bool allow_object_contents_inspection_ = true;
  raw_ptr<const url::Origin> current_invocation_origin_ = nullptr;
  bool current_invocation_had_unauthorized_arg_ = false;

  mojo::ReceiverSet<mojom::GinJavaBridgeHost, HostReceiverContext> receivers_;
  mojo::ReceiverSet<mojom::GinJavaBridgeRemoteObject, ObjectReceiverContext>
      object_receivers_;

  const bool mojo_skip_clear_on_main_document_;

  // Only accessed/invalidated on the UI thread.
  base::WeakPtrFactory<GinJavaBridgeDispatcherHost> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_ANDROID_JAVA_GIN_JAVA_BRIDGE_DISPATCHER_HOST_H_
