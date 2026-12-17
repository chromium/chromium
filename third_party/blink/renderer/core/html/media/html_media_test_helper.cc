// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/media/html_media_test_helper.h"

#include "third_party/blink/public/platform/web_media_player.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/supplementable.h"

namespace blink {
namespace test {

MediaStubLocalFrameClient::MediaStubLocalFrameClient(
    std::unique_ptr<WebMediaPlayer> player)
    : player_(std::move(player)) {}

MediaStubLocalFrameClient::MediaStubLocalFrameClient(
    std::unique_ptr<WebMediaPlayer> player,
    bool allow_empty_player)
    : player_(std::move(player)), allow_empty_player_(allow_empty_player) {}

std::unique_ptr<WebMediaPlayer> MediaStubLocalFrameClient::CreateWebMediaPlayer(
    HTMLMediaElement&,
    const WebMediaPlayerSource&,
    WebMediaPlayerClient*) {
  if (!allow_empty_player_)
    DCHECK(player_) << " Empty injected player - already used?";

  return std::move(player_);
}

StubPictureInPictureController::StubPictureInPictureController(
    Document& document,
    LocalDOMWindow* owner)
    : PictureInPictureController(document), owner_(owner) {}

void StubPictureInPictureController::SetDocumentPictureInPictureOwner(
    LocalDOMWindow* owner) {
  owner_ = owner;
}

void StubPictureInPictureController::Trace(Visitor* visitor) const {
  visitor->Trace(owner_);
  PictureInPictureController::Trace(visitor);
}

LocalDOMWindow*
StubPictureInPictureController::GetDocumentPictureInPictureOwner() const {
  return owner_.Get();
}

StubPictureInPictureController* SetDocumentPictureInPictureOwnerForTesting(
    Document& pip_document,
    LocalDOMWindow* owner) {
  auto* controller =
      MakeGarbageCollected<StubPictureInPictureController>(pip_document, owner);
  Supplement<Document>::ProvideTo<PictureInPictureController>(pip_document,
                                                              controller);
  if (owner) {
    pip_document.GetFrame()->SetOpener(owner->GetFrame());
  }
  return controller;
}

}  // namespace test
}  // namespace blink
