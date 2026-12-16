/*
 * Copyright (C) 2013 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FULLSCREEN_CONTROLLER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FULLSCREEN_CONTROLLER_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "cc/trees/layer_tree_host.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_linked_hash_set.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class Element;
class FullscreenOptions;
class LocalFrame;
class WebViewImpl;

enum class FullscreenRequestType;

// FullscreenController is a per-WebView class that manages the transition into
// and out of fullscreen, including restoring scroll offset and scale after
// exiting fullscreen. It is (indirectly) used by the Fullscreen class.
class CORE_EXPORT FullscreenController {
  USING_FAST_MALLOC(FullscreenController);

 public:
  explicit FullscreenController(WebViewImpl*);

  // Called by Fullscreen (via ChromeClient) to request entering or exiting
  // fullscreen.
  void EnterFullscreen(LocalFrame&,
                       const FullscreenOptions*,
                       FullscreenRequestType request_type);
  void ExitFullscreen(LocalFrame&);

  // Called by content::RenderWidget (via WebWidget) to notify that we've
  // entered or exited fullscreen. This can be because we requested it, or it
  // can be initiated by the browser directly.
  void DidEnterFullscreen();
  void DidExitFullscreen();

  // Called when a pending fullscreen request was not granted by the browser
  // (e.g. if an entry and exit coalesced while visual property updates were
  // being throttled). Rejects any pending request and resets state to kInitial.
  void DidFailToEnterFullscreen();

  // Called by Fullscreen (via ChromeClient) to notify that the fullscreen
  // element has changed.
  void FullscreenElementChanged(Element* old_element,
                                Element* new_element,
                                const FullscreenOptions*,
                                FullscreenRequestType request_type);

  bool IsFullscreenOrTransitioning() const { return state_ != State::kInitial; }

  void UpdateSize();

 private:
  void UpdatePageScaleConstraints(bool reset_constraints);
  void RestoreBackgroundColorOverride();

  void NotifyFramesOfFullscreenEntry(bool granted);

  void EnterFullscreenCallback(bool granted);

  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_base_;

  // State is used to avoid unnecessary enter/exit requests.
  enum class State {
    kInitial,
    kEnteringFullscreen,
    kFullscreen,
    kChangingFullscreenDisplays,
    kExitingFullscreen,
    // Fullscreen exit is in flight to the browser, and a new EnterFullscreen
    // request has been sent before the browser acknowledged the exit.
    kReenteringFullscreen,
  };
  State state_ = State::kInitial;

  // Returns true if an EnterFullscreen request is currently in flight to the
  // browser.
  bool IsEnteringFullscreen() const {
    return state_ == State::kEnteringFullscreen ||
           state_ == State::kChangingFullscreenDisplays ||
           state_ == State::kReenteringFullscreen;
  }

  // Returns true if fullscreen has been entered and not yet exited by the
  // browser (including while an exit or exit+re-enter is in flight).
  bool IsFullscreenOrExiting() const {
    return state_ == State::kFullscreen ||
           state_ == State::kExitingFullscreen ||
           state_ == State::kReenteringFullscreen;
  }

  using PendingFullscreenSet = GCedHeapLinkedHashSet<WeakMember<LocalFrame>>;
  Persistent<PendingFullscreenSet> pending_frames_;

  std::unique_ptr<cc::ScopedRequestHighFramerate> high_framerate_request_;

  base::WeakPtrFactory<FullscreenController> weak_ptr_factory_{this};
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FULLSCREEN_CONTROLLER_H_
