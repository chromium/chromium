// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_RENDERER_JAVA_GIN_JAVA_BRIDGE_DISPATCHER_H_
#define CONTENT_RENDERER_JAVA_GIN_JAVA_BRIDGE_DISPATCHER_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/common/android/gin_java_bridge_errors.h"
#include "content/common/content_export.h"
#include "content/common/gin_java_bridge.mojom.h"
#include "content/public/renderer/render_frame_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "v8/include/cppgc/persistent.h"

namespace content {

class GinJavaBridgeObject;

struct NamedObject {
  using ObjectID = int32_t;

  ObjectID object_id;
  origin_matcher::OriginMatcher matcher;
};

// This class handles injecting Java objects into the main frame of a
// RenderView. The 'add' and 'remove' messages received from the browser
// process modify the entries in a map of 'pending' objects. These objects are
// bound to the window object of the main frame when that window object is next
// cleared. These objects remain bound until the window object is cleared
// again.
class CONTENT_EXPORT GinJavaBridgeDispatcher final
    : public mojom::GinJavaBridge,
      public RenderFrameObserver {
 public:
  // GinJavaBridgeObjects are managed by gin. An object gets destroyed
  // when it is no more referenced from JS. As GinJavaBridgeObject reports
  // deletion of self to GinJavaBridgeDispatcher, we would not have stale
  // pointers here.
  using ObjectID = int32_t;
  using ObjectMap =
      base::flat_map<ObjectID, cppgc::WeakPersistent<GinJavaBridgeObject>>;

  explicit GinJavaBridgeDispatcher(RenderFrame* render_frame);

  GinJavaBridgeDispatcher(const GinJavaBridgeDispatcher&) = delete;
  GinJavaBridgeDispatcher& operator=(const GinJavaBridgeDispatcher&) = delete;

  ~GinJavaBridgeDispatcher() override;

  // RenderFrameObserver override:
  void DidCreateNewDocument() override;
  void DidClearWindowObject() override;
  void WillReleaseScriptContext(v8::Local<v8::Context> context,
                                int32_t world_id) override;

  GinJavaBridgeObject* GetObject(ObjectID object_id);
  void OnGinJavaBridgeObjectDeleted(GinJavaBridgeObject* object);

  void AddNamedObject(const std::string& name,
                      ObjectID object_id,
                      const origin_matcher::OriginMatcher& matcher) override;
  void RemoveNamedObject(const std::string& name) override;
  void SetHost(const blink::DocumentToken& document_token,
               mojo::PendingRemote<mojom::GinJavaBridgeHost> host) override;

  // Returns the active GinJavaBridgeHost for the current document, activating
  // any matching pending host pushed via SetHost(). May return nullptr if the
  // browser has not pushed a host for the current document, if the host was
  // dropped on cross-document navigation or frame destruction, or if the frame
  // or document is no longer available.
  mojom::GinJavaBridgeHost* GetRemoteObjectHost();

 private:
  // RenderFrameObserver implementation.
  void OnDestruct() override;

  void ActivatePendingHostForCurrentDocument();

  typedef std::map<std::string, NamedObject> NamedObjectMap;
  NamedObjectMap named_objects_;
  ObjectMap objects_;
  bool inside_did_clear_window_object_ = false;

  // Per-document hosts pushed eagerly by the browser ahead of commit, in
  // arrival order. Activated when the matching DocumentToken becomes current.
  std::vector<std::pair<blink::DocumentToken,
                        mojo::PendingRemote<mojom::GinJavaBridgeHost>>>
      pending_hosts_;
  mojo::Remote<mojom::GinJavaBridgeHost> remote_;
  // The DocumentToken associated with the currently bound `remote_`.
  std::optional<blink::DocumentToken> remote_token_;
  // The most recently observed DocumentToken on this RenderFrame.
  std::optional<blink::DocumentToken> current_document_token_;

  base::WeakPtrFactory<GinJavaBridgeDispatcher> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_RENDERER_JAVA_GIN_JAVA_BRIDGE_DISPATCHER_H_
