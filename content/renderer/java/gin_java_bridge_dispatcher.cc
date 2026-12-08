// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/java/gin_java_bridge_dispatcher.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/auto_reset.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/public/common/content_features.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/renderer/render_frame.h"
#include "content/renderer/java/gin_java_bridge_object.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_view.h"
#include "url/origin.h"
#include "v8/include/v8-context.h"

namespace content {

GinJavaBridgeDispatcher::GinJavaBridgeDispatcher(RenderFrame* render_frame)
    : RenderFrameObserver(render_frame) {
  if (render_frame && render_frame->GetWebFrame()) {
    blink::WebDocument document = render_frame->GetWebFrame()->GetDocument();
    if (!document.IsNull()) {
      current_document_token_ = document.Token();
    }
  }
}

GinJavaBridgeDispatcher::~GinJavaBridgeDispatcher() = default;

void GinJavaBridgeDispatcher::DidCreateNewDocument() {
  if (!render_frame() || !render_frame()->GetWebFrame()) {
    return;
  }
  blink::WebDocument document = render_frame()->GetWebFrame()->GetDocument();
  if (document.IsNull()) {
    return;
  }
  const blink::DocumentToken current_token = document.Token();
  const bool token_changed = current_document_token_ != current_token;
  current_document_token_ = current_token;
  for (auto it = pending_hosts_.begin(); it != pending_hosts_.end(); ++it) {
    if (it->first == current_token) {
      // Earlier entries were pushed for previous documents or aborted commits
      // on this frame and can no longer commit. Keep `it` until a script
      // context activates it so script-less or JS-disabled navigations still
      // drop stale hosts promptly.
      pending_hosts_.erase(pending_hosts_.begin(), it);
      return;
    }
  }
  // `SetHost` and `CommitNavigation` are channel-associated, so any unmatched
  // entries that arrived before a genuinely new DocumentToken committed can no
  // longer commit. Only clear when the token actually changed so a renderer-
  // local same-token document replacement (e.g. sync about:blank, javascript:
  // URL, or XSLT) cannot drop an already-queued future commit's host.
  if (token_changed) {
    pending_hosts_.clear();
  }
}

void GinJavaBridgeDispatcher::DidClearWindowObject() {
  // Accessing window object when adding properties to it may trigger
  // a nested call to DidClearWindowObject.
  if (inside_did_clear_window_object_) {
    return;
  }
  base::AutoReset<bool> flag_entry(&inside_did_clear_window_object_, true);
  ActivatePendingHostForCurrentDocument();

  // Clear the template cache of any existing objects to break reference
  // cycles holding the old V8 context and window alive.
  for (const auto& [id, object] : objects_) {
    if (object) {
      object->ClearTemplateCache();
    }
  }

  if (!remote_) {
    return;
  }

  for (NamedObjectMap::const_iterator iter = named_objects_.begin();
       iter != named_objects_.end(); ++iter) {
    // Always create a new GinJavaBridgeObject, so we don't pull any of the V8
    // wrapper's custom properties into the context of the page we have
    // navigated to. The old GinJavaBridgeObject will be automatically
    // deleted after its wrapper will be collected.
    // On the browser side, we ignore wrapper deletion events for named objects,
    // as they are only removed upon embedder's request (RemoveNamedObject).
    objects_.erase(iter->second.object_id);

    // We will always receive an allowlist of origins. Only inject
    // if the origin matches one of the rules.
    url::Origin security_origin = url::Origin(
        render_frame()->GetWebFrame()->GetDocument().GetSecurityOrigin());
    bool should_inject = iter->second.matcher.Matches(security_origin);

    if (should_inject) {
      GinJavaBridgeObject* object = GinJavaBridgeObject::InjectNamed(
          render_frame()->GetWebFrame(), weak_ptr_factory_.GetWeakPtr(),
          iter->first, iter->second.object_id);
      if (object) {
        objects_.emplace(iter->second.object_id, object);
      } else {
        remote_->ObjectWrapperDeleted(iter->second.object_id);
      }
    }
  }
}

void GinJavaBridgeDispatcher::WillReleaseScriptContext(
    v8::Local<v8::Context> context,
    int32_t world_id) {
  if (world_id == ISOLATED_WORLD_ID_GLOBAL) {
    // Objects are only exposed to the main world, so its context going away
    // means that their document has too. Detach them so that wrappers kept by
    // another frame stop working. This is not done in DidClearWindowObject()
    // as Blink can keep the window, and so its objects, across a navigation.
    //
    // TODO(crbug.com/575988978): Objects and method callbacks hold a WeakPtr
    // to the dispatcher but belong to this script context, so they go null
    // here while the dispatcher lives on. Move `objects_` and the factory into
    // a per-context object and destroy that instead.
    weak_ptr_factory_.InvalidateWeakPtrs();
    for (const auto& [id, object] : objects_) {
      if (object) {
        object->Detach();
      }
    }
    objects_.clear();
    if (remote_ && remote_token_) {
      // Preserve the host across renderer-local same-DocumentToken document
      // replacements (e.g. javascript: URL returning a string, or XSLT) that
      // release the main-world script context without firing a browser
      // ReadyToCommitNavigation. DidCreateNewDocument() drops this stashed
      // entry if a new DocumentToken commits instead, and OnDestruct() drops
      // it if the frame is torn down.
      bool already_pending = std::ranges::any_of(
          pending_hosts_, [token = *remote_token_](const auto& entry) {
            return entry.first == token;
          });
      if (!already_pending) {
        pending_hosts_.emplace(pending_hosts_.begin(), *remote_token_,
                               remote_.Unbind());
      }
    }
    remote_.reset();
    remote_token_.reset();
  }
}

void GinJavaBridgeDispatcher::AddNamedObject(
    const std::string& name,
    ObjectID object_id,
    const origin_matcher::OriginMatcher& matcher) {
  // Added objects only become available after page reload, so here they
  // are only added into the internal map.
  named_objects_.try_emplace(name, object_id, matcher);
}

void GinJavaBridgeDispatcher::RemoveNamedObject(const std::string& name) {
  // Removal becomes in effect on next reload. We simply removing the entry
  // from the map here.
  DCHECK(named_objects_.contains(name));
  named_objects_.erase(name);
}

void GinJavaBridgeDispatcher::SetHost(
    const blink::DocumentToken& document_token,
    mojo::PendingRemote<mojom::GinJavaBridgeHost> host) {
  for (auto& [pending_token, pending_host] : pending_hosts_) {
    if (pending_token == document_token) {
      pending_host = std::move(host);
      return;
    }
  }
  pending_hosts_.emplace_back(document_token, std::move(host));
}

GinJavaBridgeObject* GinJavaBridgeDispatcher::GetObject(ObjectID object_id) {
  auto it = objects_.find(object_id);
  if (it != objects_.end()) {
    return it->second.Get();
  }

  if (!GetRemoteObjectHost()) {
    return nullptr;
  }

  GinJavaBridgeObject* object = GinJavaBridgeObject::InjectAnonymous(
      render_frame()->GetWebFrame(), weak_ptr_factory_.GetWeakPtr(), object_id);
  if (object) {
    objects_.emplace(object_id, object);
  }
  return object;
}

void GinJavaBridgeDispatcher::OnGinJavaBridgeObjectDeleted(
    GinJavaBridgeObject* object) {
  int object_id = object->object_id();
  // Ignore cleaning up of old object wrappers.
  auto it = objects_.find(object_id);
  if (it == objects_.end() || it->second.Get() != object) {
    return;
  }
  objects_.erase(it);

  if (remote_) {
    remote_->ObjectWrapperDeleted(object_id);
  }
}

void GinJavaBridgeDispatcher::OnDestruct() {
  // This is a self-owned associated receiver, so do not delete `this`; tear
  // down held wrappers and host pipes immediately instead of waiting for the
  // mojom::GinJavaBridge pipe to disconnect asynchronously.
  weak_ptr_factory_.InvalidateWeakPtrs();
  for (const auto& [id, object] : objects_) {
    if (object) {
      object->Detach();
    }
  }
  objects_.clear();
  pending_hosts_.clear();
  remote_.reset();
  remote_token_.reset();
}

void GinJavaBridgeDispatcher::ActivatePendingHostForCurrentDocument() {
  if (pending_hosts_.empty() || !render_frame() ||
      !render_frame()->GetWebFrame()) {
    return;
  }
  blink::WebDocument document = render_frame()->GetWebFrame()->GetDocument();
  if (document.IsNull()) {
    return;
  }
  const blink::DocumentToken current_token = document.Token();
  for (auto it = pending_hosts_.begin(); it != pending_hosts_.end(); ++it) {
    if (it->first == current_token) {
      remote_.reset();
      remote_.Bind(std::move(it->second));
      remote_token_ = current_token;
      current_document_token_ = current_token;
      // Earlier entries were pushed for previous documents or aborted commits
      // on this frame and can no longer commit.
      pending_hosts_.erase(pending_hosts_.begin(), std::next(it));
      return;
    }
  }
}

mojom::GinJavaBridgeHost* GinJavaBridgeDispatcher::GetRemoteObjectHost() {
  ActivatePendingHostForCurrentDocument();
  return remote_ ? remote_.get() : nullptr;
}

}  // namespace content
