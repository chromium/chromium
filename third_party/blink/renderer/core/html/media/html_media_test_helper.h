// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_MEDIA_TEST_HELPER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_MEDIA_TEST_HELPER_H_

#include "third_party/blink/public/platform/web_media_player.h"
#include "third_party/blink/renderer/core/frame/picture_in_picture_controller.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {

class Document;
class LocalDOMWindow;

namespace test {

// This file contains various class to help with HTML Media tests.

// Generic LocalFrameClient stub to be used by media tests that need a
// WebMediaPlayerimplementation.
class MediaStubLocalFrameClient : public EmptyLocalFrameClient {
 public:
  explicit MediaStubLocalFrameClient(std::unique_ptr<WebMediaPlayer>);
  MediaStubLocalFrameClient(std::unique_ptr<WebMediaPlayer>,
                            bool allow_empty_player);
  MediaStubLocalFrameClient(const MediaStubLocalFrameClient&) = delete;
  MediaStubLocalFrameClient& operator=(const MediaStubLocalFrameClient&) =
      delete;

  std::unique_ptr<WebMediaPlayer> CreateWebMediaPlayer(
      HTMLMediaElement&,
      const WebMediaPlayerSource&,
      WebMediaPlayerClient*) override;

 private:
  std::unique_ptr<WebMediaPlayer> player_;
  bool allow_empty_player_ = false;
};

class StubPictureInPictureController : public PictureInPictureController {
 public:
  explicit StubPictureInPictureController(Document& document,
                                          LocalDOMWindow* owner = nullptr);

  void EnterPictureInPicture(
      HTMLVideoElement*,
      ScriptPromiseResolver<PictureInPictureWindow>*) override {}
  void EnterPictureInPictureImmersive(HTMLVideoElement&) override {
    enter_immersive_called_ = true;
  }
  void ExitPictureInPicture(HTMLVideoElement*,
                            ScriptPromiseResolver<IDLUndefined>*) override {}
  Status IsElementAllowed(const HTMLVideoElement&,
                          bool report_failure) const override {
    return Status::kEnabled;
  }
  void OnExitedPictureInPicture(ScriptPromiseResolver<IDLUndefined>*) override {
  }
  void OnPictureInPictureStateChange() override {}
  void OnMediaPositionStateChanged(
      const media_session::mojom::blink::MediaPositionPtr&) override {}
  Element* PictureInPictureElement() const override { return nullptr; }
  Element* PictureInPictureElement(TreeScope&) const override {
    return nullptr;
  }
  bool PictureInPictureEnabled() const override { return true; }
  bool IsPictureInPictureRequestTokenActive() const override { return false; }
  void ActivatePictureInPictureRequestToken() override {}
  bool ConsumePictureInPictureRequestToken() override { return false; }

  bool enter_immersive_called() const { return enter_immersive_called_; }
  void reset_enter_immersive_called() { enter_immersive_called_ = false; }
  void SetDocumentPictureInPictureOwner(LocalDOMWindow* owner);

  void Trace(Visitor* visitor) const override;

 protected:
  bool IsPictureInPictureElement(const Element*) const override {
    return false;
  }
  LocalDOMWindow* GetDocumentPictureInPictureWindow() const override {
    return nullptr;
  }
  LocalDOMWindow* GetDocumentPictureInPictureOwner() const override;

 private:
  Member<LocalDOMWindow> owner_;
  bool enter_immersive_called_ = false;
};

// Attaches a `StubPictureInPictureController` with `owner` to `pip_document`
// and updates `pip_document`'s `Frame::Opener()` to match `owner` when set.
StubPictureInPictureController* SetDocumentPictureInPictureOwnerForTesting(
    Document& pip_document,
    LocalDOMWindow* owner);

}  // namespace test
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_MEDIA_TEST_HELPER_H_
