// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "media/mojo/mojom/media_player.mojom-blink.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_document_picture_in_picture_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_picture_in_picture_window.h"
#include "third_party/blink/renderer/core/buildflags.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/media/html_media_test_helper.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/layout/layout_video.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/modules/document_picture_in_picture/document_picture_in_picture.h"
#include "third_party/blink/renderer/modules/document_picture_in_picture/picture_in_picture_controller_impl.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/testing/empty_web_media_player.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "ui/gfx/geometry/size.h"

using ::testing::_;

namespace blink {

namespace {
KURL GetOpenerURL() {
  return KURL("https://example.com/");
}

LocalDOMWindow* OpenDocumentPictureInPictureWindow(
    V8TestingScope& v8_scope,
    Document& document,
    KURL opener_url = GetOpenerURL()) {
  auto& controller = PictureInPictureControllerImpl::From(document);
  EXPECT_EQ(nullptr, controller.pictureInPictureWindow());

  // Enable the DocumentPictureInPictureAPI flag.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);

  // Make sure that the document URL is set, since it's required.
  document.SetURL(opener_url);

  // Get past the LocalDOMWindow::isSecureContext() check.
  document.domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      nullptr);
  document.domWindow()->GetSecurityContext().SetSecurityOrigin(
      SecurityOrigin::Create(opener_url));

  // Get past the BindingSecurity::ShouldAllowAccessTo() check.
  ScriptState* script_state = ToScriptStateForMainWorld(document.GetFrame());
  ScriptState::Scope entered_context_scope(script_state);

  // Create the DocumentPictureInPictureOptions.
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<DOMWindow>>(script_state);

  v8::Local<v8::Object> v8_object = v8::Object::New(v8_scope.GetIsolate());
  v8_object
      ->Set(v8_scope.GetContext(), V8String(v8_scope.GetIsolate(), "width"),
            v8::Number::New(v8_scope.GetIsolate(), 640))
      .Check();
  v8_object
      ->Set(v8_scope.GetContext(), V8String(v8_scope.GetIsolate(), "height"),
            v8::Number::New(v8_scope.GetIsolate(), 320))
      .Check();
  DocumentPictureInPictureOptions* options =
      DocumentPictureInPictureOptions::Create(script_state->GetIsolate(),
                                              v8_object, ASSERT_NO_EXCEPTION);

  // Set a base URL for the opener window.
  document.SetBaseURLOverride(opener_url);
  EXPECT_EQ(opener_url.GetString(), document.BaseURL().GetString());

  controller.CreateDocumentPictureInPictureWindow(
      script_state, *document.domWindow(), options, resolver);

  return controller.documentPictureInPictureWindow();
}

}  // namespace

viz::SurfaceId TestSurfaceId() {
  // Use a fake but valid viz::SurfaceId.
  return {viz::FrameSinkId(1, 1),
          viz::LocalSurfaceId(
              11, base::UnguessableToken::CreateForTesting(0x111111, 0))};
}

// The MockPictureInPictureSession implements a PictureInPicture session in the
// same process as the test and guarantees that the callbacks are called in
// order for the events to be fired.
class MockPictureInPictureSession
    : public mojom::blink::PictureInPictureSession {
 public:
  MockPictureInPictureSession(
      mojo::PendingReceiver<mojom::blink::PictureInPictureSession> receiver)
      : receiver_(this, std::move(receiver)) {
    ON_CALL(*this, Stop(_)).WillByDefault([](StopCallback callback) {
      std::move(callback).Run();
    });
  }
  ~MockPictureInPictureSession() override = default;

  MOCK_METHOD(void, Stop, (StopCallback));
  MOCK_METHOD(void,
              Update,
              (uint32_t,
               mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayer>,
               const viz::SurfaceId&,
               const gfx::Size&,
               bool));
  MOCK_METHOD(void,
              UpdateMediaPosition,
              (media_session::mojom::blink::MediaPositionPtr));

 private:
  mojo::Receiver<mojom::blink::PictureInPictureSession> receiver_;
};

// The MockPictureInPictureService implements the PictureInPicture service in
// the same process as the test and guarantees that the callbacks are called in
// order for the events to be fired.
class MockPictureInPictureService
    : public mojom::blink::PictureInPictureService {
 public:
  MockPictureInPictureService() {
    // Setup default implementations.
    ON_CALL(*this, StartSession(_, _, _, _, _, _, _, _, _, _))
        .WillByDefault(testing::Invoke(
            this, &MockPictureInPictureService::StartSessionInternal));
  }

  MockPictureInPictureService(const MockPictureInPictureService&) = delete;
  MockPictureInPictureService& operator=(const MockPictureInPictureService&) =
      delete;

  ~MockPictureInPictureService() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(mojo::PendingReceiver<mojom::blink::PictureInPictureService>(
        std::move(handle)));

    session_ = std::make_unique<MockPictureInPictureSession>(
        session_remote_.InitWithNewPipeAndPassReceiver());
  }

  MOCK_METHOD(
      void,
      StartSession,
      (uint32_t,
       mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayer>,
       const viz::SurfaceId&,
       const gfx::Size&,
       bool,
       mojo::PendingRemote<mojom::blink::PictureInPictureSessionObserver>,
       const gfx::Rect&,
       bool,
       const media::VideoSpatialFormat&,
       StartSessionCallback));

  MockPictureInPictureSession& Session() { return *session_.get(); }

  void StartSessionInternal(
      uint32_t,
      mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayer>,
      const viz::SurfaceId&,
      const gfx::Size&,
      bool,
      mojo::PendingRemote<mojom::blink::PictureInPictureSessionObserver>,
      const gfx::Rect& source_bounds,
      bool,
      const media::VideoSpatialFormat&,
      StartSessionCallback callback) {
    source_bounds_ = source_bounds;
    std::move(callback).Run(std::move(session_remote_), gfx::Size());
  }

  const gfx::Rect& source_bounds() const { return source_bounds_; }

 private:
  mojo::Receiver<mojom::blink::PictureInPictureService> receiver_{this};
  std::unique_ptr<MockPictureInPictureSession> session_;
  mojo::PendingRemote<mojom::blink::PictureInPictureSession> session_remote_;
  gfx::Rect source_bounds_;
};

class PictureInPictureControllerFrameClient
    : public test::MediaStubLocalFrameClient {
 public:
  static PictureInPictureControllerFrameClient* Create(
      std::unique_ptr<WebMediaPlayer> player) {
    return MakeGarbageCollected<PictureInPictureControllerFrameClient>(
        std::move(player));
  }

  explicit PictureInPictureControllerFrameClient(
      std::unique_ptr<WebMediaPlayer> player)
      : test::MediaStubLocalFrameClient(std::move(player)) {}

  PictureInPictureControllerFrameClient(
      const PictureInPictureControllerFrameClient&) = delete;
  PictureInPictureControllerFrameClient& operator=(
      const PictureInPictureControllerFrameClient&) = delete;
};

class PictureInPictureControllerPlayer final : public EmptyWebMediaPlayer {
 public:
  PictureInPictureControllerPlayer() = default;

  PictureInPictureControllerPlayer(const PictureInPictureControllerPlayer&) =
      delete;
  PictureInPictureControllerPlayer& operator=(
      const PictureInPictureControllerPlayer&) = delete;

  ~PictureInPictureControllerPlayer() override = default;

  double Duration() const override {
    if (infinity_duration_) {
      return std::numeric_limits<double>::infinity();
    }
    return EmptyWebMediaPlayer::Duration();
  }
  ReadyState GetReadyState() const override { return kReadyStateHaveMetadata; }
  bool HasVideo() const override { return true; }
  gfx::Size NaturalSize() const override { return natural_size_; }
  void OnRequestPictureInPicture() override { surface_id_ = TestSurfaceId(); }
  std::optional<viz::SurfaceId> GetSurfaceId() override { return surface_id_; }

  void set_infinity_duration(bool value) { infinity_duration_ = value; }
  void SetNaturalSize(gfx::Size size) { natural_size_ = size; }
  base::WeakPtr<PictureInPictureControllerPlayer> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  bool infinity_duration_ = false;
  gfx::Size natural_size_{300, 150};
  std::optional<viz::SurfaceId> surface_id_;
  base::WeakPtrFactory<PictureInPictureControllerPlayer> weak_factory_{this};
};

class PictureInPictureTestWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  explicit PictureInPictureTestWebFrameClient(
      std::unique_ptr<WebMediaPlayer> web_media_player)
      : web_media_player_(std::move(web_media_player)) {}

  std::unique_ptr<WebMediaPlayer> CreateMediaPlayer(
      const WebMediaPlayerSource&,
      WebMediaPlayerClient*,
      blink::MediaInspectorContext*,
      WebMediaPlayerEncryptedMediaClient*,
      WebContentDecryptionModule*,
      const WebString& sink_id,
      const cc::LayerTreeSettings* settings,
      scoped_refptr<base::TaskRunner> compositor_worker_task_runner) override {
    return std::move(web_media_player_);
  }

 private:
  std::unique_ptr<WebMediaPlayer> web_media_player_;
};

// PictureInPictureController tests that require a Widget.
// Video PiP tests typically do, while Document PiP tests typically do not.
// If you need to mock the ChromeClient, then this is not the right test harness
// for you. If you need to mock the client and have a Widget, then you'll
// probably need to modify `WebViewHelper`.
class PictureInPictureControllerTestWithWidget : public RenderingTest {
 public:
  void SetUp() override {
    auto player = std::make_unique<PictureInPictureControllerPlayer>();
    player_ = player->GetWeakPtr();
    client_ =
        std::make_unique<PictureInPictureTestWebFrameClient>(std::move(player));

    helper_.Initialize(client_.get());

    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::PictureInPictureService::Name_,
        BindRepeating(&MockPictureInPictureService::Bind,
                      Unretained(&mock_service_)));

    video_ = MakeGarbageCollected<HTMLVideoElement>(GetDocument());
    GetDocument().body()->AppendChild(video_);
    Video()->SetReadyState(HTMLMediaElement::ReadyState::kHaveMetadata);
    layer_ = cc::Layer::Create();
    Video()->SetCcLayerForTesting(layer_.get());

    std::string test_name =
        testing::UnitTest::GetInstance()->current_test_info()->name();
    if (test_name.contains("MediaSource")) {
      MediaStreamComponentVector dummy_tracks;
      auto* descriptor = MakeGarbageCollected<MediaStreamDescriptor>(
          dummy_tracks, dummy_tracks);
      Video()->SetSrcObjectVariant(descriptor);
    } else {
      Video()->SetSrc(AtomicString("http://example.com/foo.mp4"));
    }

    test::RunPendingTasks();
  }

  void TearDown() override {
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::PictureInPictureService::Name_, {});
    RenderingTest::TearDown();
  }

  HTMLVideoElement* Video() const { return video_.Get(); }
  PictureInPictureControllerPlayer* Player() { return player_.get(); }
  MockPictureInPictureService& Service() { return mock_service_; }

  LocalFrame& GetFrame() const { return *helper_.LocalMainFrame()->GetFrame(); }

  Document& GetDocument() const { return *GetFrame().GetDocument(); }

  WebFrameWidgetImpl* GetWidget() const {
    return static_cast<WebFrameWidgetImpl*>(
        GetDocument().GetFrame()->GetWidgetForLocalRoot());
  }

  WebViewImpl* GetWebView() const { return helper_.GetWebView(); }

  void ResetMediaPlayerAndMediaSource() {
    Video()->ResetMediaPlayerAndMediaSource();
  }

  void SetReadyState(HTMLMediaElement::ReadyState state) {
    Video()->SetReadyState(state);
  }

  void ExpectEnterPictureInPictureRejectedWithInvalidState() {
    V8TestingScope scope;
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<PictureInPictureWindow>>(
            scope.GetScriptState());
    auto promise = resolver->Promise();
    PictureInPictureControllerImpl::From(GetDocument())
        .EnterPictureInPicture(Video(), resolver);

    EXPECT_EQ(v8::Promise::kRejected, promise.V8Promise()->State());
    auto* dom_exception = V8DOMException::ToWrappable(
        scope.GetIsolate(), promise.V8Promise()->Result());
    ASSERT_NE(dom_exception, nullptr);
    EXPECT_EQ(static_cast<int>(DOMExceptionCode::kInvalidStateError),
              dom_exception->code());
    test::RunPendingTasks();
  }

 private:
  Persistent<HTMLVideoElement> video_;
  base::WeakPtr<PictureInPictureControllerPlayer> player_;
  std::unique_ptr<frame_test_helpers::TestWebFrameClient> client_;
  testing::NiceMock<MockPictureInPictureService> mock_service_;
  scoped_refptr<cc::Layer> layer_;
  frame_test_helpers::WebViewHelper helper_;
};

TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPictureFiresEvent) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  EXPECT_NE(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());
}

TEST_F(PictureInPictureControllerTestWithWidget,
       FrameThrottlingIsSetProperlyWithoutSetup) {
  // This test assumes that it throttling is allowed by default.
  ASSERT_TRUE(GetWidget()->GetMayThrottleIfUndrawnFramesForTesting());

  // Entering PictureInPicture should disallow throttling.
  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);
  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);
  EXPECT_FALSE(GetWidget()->GetMayThrottleIfUndrawnFramesForTesting());

  // Exiting PictureInPicture should re-enable it.
  PictureInPictureControllerImpl::From(GetDocument())
      .ExitPictureInPicture(Video(), nullptr /* resolver */);
  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kLeavepictureinpicture);
  EXPECT_TRUE(GetWidget()->GetMayThrottleIfUndrawnFramesForTesting());
}

TEST_F(PictureInPictureControllerTestWithWidget,
       ExitPictureInPictureFiresEvent) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  EXPECT_CALL(Service().Session(), Stop(_));

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  EXPECT_NE(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());
  EXPECT_NE(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .pictureInPictureWindow());

  PictureInPictureControllerImpl::From(GetDocument())
      .ExitPictureInPicture(Video(), nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kLeavepictureinpicture);

  // Make sure the state has been cleaned up.
  // https://crbug.com/1496926
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .pictureInPictureWindow());
}

TEST_F(PictureInPictureControllerTestWithWidget, StartObserving) {
  EXPECT_FALSE(PictureInPictureControllerImpl::From(GetDocument())
                   .IsSessionObserverReceiverBoundForTesting());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  EXPECT_TRUE(PictureInPictureControllerImpl::From(GetDocument())
                  .IsSessionObserverReceiverBoundForTesting());
}

TEST_F(PictureInPictureControllerTestWithWidget, StopObserving) {
  EXPECT_FALSE(PictureInPictureControllerImpl::From(GetDocument())
                   .IsSessionObserverReceiverBoundForTesting());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  EXPECT_CALL(Service().Session(), Stop(_));

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  PictureInPictureControllerImpl::From(GetDocument())
      .ExitPictureInPicture(Video(), nullptr);
  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kLeavepictureinpicture);

  EXPECT_FALSE(PictureInPictureControllerImpl::From(GetDocument())
                   .IsSessionObserverReceiverBoundForTesting());
}

TEST_F(PictureInPictureControllerTestWithWidget,
       PlayPauseButton_InfiniteDuration) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  Video()->DurationChanged(std::numeric_limits<double>::infinity(), false);

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), false, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);
}

TEST_F(PictureInPictureControllerTestWithWidget, PlayPauseButton_MediaSource) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  // The test automatically setup the WebMediaPlayer with a MediaSource based on
  // the test name.

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), false, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);
}

TEST_F(PictureInPictureControllerTestWithWidget, PerformMediaPlayerAction) {
  frame_test_helpers::WebViewHelper helper;
  helper.Initialize();

  WebLocalFrameImpl* frame = helper.LocalMainFrame();
  Document* document = frame->GetFrame()->GetDocument();

  Persistent<HTMLVideoElement> video =
      MakeGarbageCollected<HTMLVideoElement>(*document);
  document->body()->AppendChild(video);

  gfx::Point bounds = video->BoundsInWidget().CenterPoint();

  // Performs the specified media player action on the media element at the
  // given location.
  frame->GetFrame()->MediaPlayerActionAtViewportPoint(
      bounds, blink::mojom::MediaPlayerActionType::kPictureInPicture, true);
}

TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPictureAfterResettingWMP) {
  EXPECT_NE(nullptr, Video()->GetWebMediaPlayer());

  // Reset web media player.
  ResetMediaPlayerAndMediaSource();
  EXPECT_EQ(nullptr, Video()->GetWebMediaPlayer());

  // Verify rejected with DOMExceptionCode::kInvalidStateError.
  ExpectEnterPictureInPictureRejectedWithInvalidState();
}

// Regression test for crbug.com/586834982.
TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPictureWithoutMetadataDoesNotStartSession) {
  SetReadyState(HTMLMediaElement::ReadyState::kHaveNothing);
  EXPECT_CALL(Service(), StartSession(_, _, _, _, _, _, _, _, _, _)).Times(0);
  ExpectEnterPictureInPictureRejectedWithInvalidState();
}

// Regression test for crbug.com/586834982 and crbug.com/586834802.
TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPictureWithEmptyNaturalSizeDoesNotStartSession) {
  ASSERT_NE(Player(), nullptr);
  Player()->SetNaturalSize(gfx::Size());
  EXPECT_CALL(Service(), StartSession(_, _, _, _, _, _, _, _, _, _)).Times(0);
  ExpectEnterPictureInPictureRejectedWithInvalidState();
}

TEST_F(PictureInPictureControllerTestWithWidget,
       ReenterPictureInPictureWithEmptyNaturalSizeResolvesExistingWindow) {
  auto& controller = PictureInPictureControllerImpl::From(GetDocument());
  controller.EnterPictureInPicture(Video(), /*resolver=*/nullptr);
  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);
  ASSERT_EQ(Video(), controller.PictureInPictureElement());
  PictureInPictureWindow* existing_window = controller.pictureInPictureWindow();
  ASSERT_NE(nullptr, existing_window);

  ASSERT_NE(Player(), nullptr);
  Player()->SetNaturalSize(gfx::Size());
  EXPECT_CALL(Service(), StartSession(_, _, _, _, _, _, _, _, _, _)).Times(0);

  V8TestingScope scope;
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<PictureInPictureWindow>>(
          scope.GetScriptState());
  auto promise = resolver->Promise();
  controller.EnterPictureInPicture(Video(), resolver);
  test::RunPendingTasks();

  EXPECT_EQ(v8::Promise::kFulfilled, promise.V8Promise()->State());
  EXPECT_EQ(existing_window,
            V8PictureInPictureWindow::ToWrappable(
                scope.GetIsolate(), promise.V8Promise()->Result()));
}

TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPictureProvideSourceBoundsSetToBoundsInWidget) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  // We expect that the video element has some nontrivial rect, else this won't
  // really test anything.
  ASSERT_NE(Video()->BoundsInWidget(), gfx::Rect());
  EXPECT_EQ(Service().source_bounds(), Video()->BoundsInWidget());
}

TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPictureProvideSourceBoundsSetToReplacedContentRect) {
  // Create one image with a size of 10x10px
  SkImageInfo raster_image_info =
      SkImageInfo::MakeN32Premul(10, 10, SkColorSpace::MakeSRGB());
  sk_sp<SkSurface> surface(SkSurfaces::Raster(raster_image_info));
  ImageResourceContent* image_content = ImageResourceContent::CreateLoaded(
      UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot())
          .get());

  Element* div = GetDocument().CreateRawElement(html_names::kDivTag);
  div->setAttribute(html_names::kStyleAttr,
                    AtomicString("padding: 100px;"
                                 "width: 150px;"
                                 "height: 150px;"
                                 "padding: 100px;"
                                 "transform: scale(2)"));
  GetDocument().body()->AppendChild(div);
  div->AppendChild(Video());
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // Set poster image to video
  auto* layout_video = To<LayoutVideo>(Video()->GetLayoutObject());
  const char kPosterUrl[] = "http://example.com/foo.jpg";
  url_test_helpers::RegisterMockedErrorURLLoad(
      url_test_helpers::ToKURL(kPosterUrl));
  Video()->setAttribute(html_names::kPosterAttr, AtomicString(kPosterUrl));
  Video()->setAttribute(html_names::kStyleAttr, AtomicString("object-fit: none;"
                                                             "height: 150px;"
                                                             "width: 150px;"));
  layout_video->ImageResource()->SetImageResource(image_content);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  // Source bounds are expected to match the poster image size, not the bounds
  // of the video element.
  EXPECT_EQ(Video()->BoundsInWidget(), gfx::Rect(33, 33, 300, 300));
  EXPECT_EQ(Service().source_bounds(), gfx::Rect(173, 173, 20, 20));
}

TEST_F(PictureInPictureControllerTestWithWidget, VideoIsNotAllowedIfAutoPip) {
  EXPECT_EQ(PictureInPictureControllerImpl::Status::kEnabled,
            PictureInPictureControllerImpl::From(GetDocument())
                .IsElementAllowed(*Video(), /*report_failure=*/false));

  // Simulate auto-pip mode.
  Video()->SetPersistentState(true);

  EXPECT_EQ(PictureInPictureControllerImpl::Status::kAutoPipAndroid,
            PictureInPictureControllerImpl::From(GetDocument())
                .IsElementAllowed(*Video(), /*report_failure=*/false));
}

TEST_F(PictureInPictureControllerTestWithWidget,
       DocumentPiPDoesNotAllowVizThrottling) {
  EXPECT_TRUE(GetWidget()->GetMayThrottleIfUndrawnFramesForTesting());

  V8TestingScope v8_scope;
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope entered_context_scope(script_state);
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());

  EXPECT_FALSE(GetWidget()->GetMayThrottleIfUndrawnFramesForTesting());

  // TODO(1357125): Check that GetMayThrottle... returns true once the PiP
  // window is closed.
}

TEST_F(PictureInPictureControllerTestWithWidget,
       DocumentPiPDoesOpenWithFileUrl) {
  V8TestingScope v8_scope;
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope entered_context_scope(script_state);
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* pip = OpenDocumentPictureInPictureWindow(v8_scope, GetDocument(),
                                                 KURL("file://my/file.html"));
  EXPECT_TRUE(pip);
}

TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPicture_DisplayTypeVideoPipSetCorrectly) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());

  WebMediaPlayer* player = Video()->GetWebMediaPlayer();
  EXPECT_CALL(Service(),
              StartSession(player->GetPlayerId(), _, TestSurfaceId(),
                           player->NaturalSize(), true, _, _, _, _, _));

  PictureInPictureControllerImpl::From(GetDocument())
      .EnterPictureInPicture(Video(), /*promise=*/nullptr);

  MakeGarbageCollected<WaitForEvent>(Video(),
                                     event_type_names::kEnterpictureinpicture);

  EXPECT_NE(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .PictureInPictureElement());
  EXPECT_EQ(WebMediaPlayer::DisplayType::kVideoPictureInPicture,
            Video()->GetDisplayType());
}

TEST_F(PictureInPictureControllerTestWithWidget,
       EnterPictureInPicture_DisplayTypeDocumentPipSetCorrectly) {
  V8TestingScope v8_scope;
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope entered_context_scope(script_state);
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* pip = OpenDocumentPictureInPictureWindow(v8_scope, GetDocument(),
                                                 KURL("file://my/file.html"));
  EXPECT_TRUE(pip);
  EXPECT_EQ(WebMediaPlayer::DisplayType::kInline, Video()->GetDisplayType());

  pip->document()->body()->AppendChild(Video());
  EXPECT_EQ(WebMediaPlayer::DisplayType::kDocumentPictureInPicture,
            Video()->GetDisplayType());
}

class PictureInPictureControllerChromeClient
    : public RenderingTestChromeClient {
 public:
  PictureInPictureControllerChromeClient() = default;

  void set_dummy_page_holder(DummyPageHolder* dummy_page_holder) {
    dummy_page_holder_ = dummy_page_holder;
  }

  // RenderingTestChromeClient:
  Page* CreateWindowDelegate(LocalFrame*,
                             const FrameLoadRequest&,
                             const AtomicString&,
                             const WebWindowFeatures&,
                             network::mojom::blink::WebSandboxFlags,
                             const SessionStorageNamespaceId&,
                             bool& consumed_user_gesture) override {
    CHECK(dummy_page_holder_);
    return &dummy_page_holder_->GetPage();
  }
  MOCK_METHOD(void, SetWindowRect, (const gfx::Rect&, LocalFrame&));
  MOCK_METHOD(void, MoveWindowTo, (const gfx::Point&, LocalFrame&));
  MOCK_METHOD(void, ResizeWindowTo, (const gfx::Size&, LocalFrame&));
  MOCK_METHOD(void, FocusPage, (), (override));

 private:
  raw_ptr<DummyPageHolder, DanglingUntriaged> dummy_page_holder_ = nullptr;
};

// Tests for Picture in Picture with a mockable chrome client.  This makes it
// easy to mock things like `SetWindowRect` on the client.  However, it skips
// the setup in `WebViewHelper` that provides a Widget.  `WebViewHelper` makes
// it hard to mock the client, since it provides a real `ChromeClient`.
class PictureInPictureControllerTestWithChromeClient : public RenderingTest {
 public:
  void SetUp() override {
    chrome_client_ =
        MakeGarbageCollected<PictureInPictureControllerChromeClient>();
    dummy_page_holder_ =
        std::make_unique<DummyPageHolder>(gfx::Size(), chrome_client_);
    chrome_client_->set_dummy_page_holder(dummy_page_holder_.get());
    RenderingTest::SetUp();
  }

  Document& GetDocument() const { return *GetFrame().GetDocument(); }

  // Used by RenderingTest.
  RenderingTestChromeClient& GetChromeClient() const override {
    return *chrome_client_;
  }

  // Convenience function to set expectations on the mock.
  PictureInPictureControllerChromeClient& GetPipChromeClient() const {
    return *chrome_client_;
  }

  // Calls focus() on the opener window from `script_state`, first without and
  // then with a user activation in `pip_window`. Expects only the second call
  // to ask the browser to focus the opener page, and to consume the
  // activation. Both pages share the mock client, but focus() on the opener
  // window only asks the opener's page.
  void ExpectPipActivationAllowsFocusingOpener(ScriptState* script_state,
                                               LocalDOMWindow& pip_window) {
    ScriptState::Scope entered_context_scope(script_state);
    v8::Isolate* isolate = script_state->GetIsolate();
    LocalDOMWindow* opener_window = GetDocument().domWindow();
    LocalFrame* pip_frame = pip_window.GetFrame();

    // Clear the activation used to open the pip window, so that only
    // activation in the pip window can allow the focus below.
    LocalFrame::ConsumeTransientUserActivation(&GetFrame());
    EXPECT_CALL(GetPipChromeClient(), FocusPage()).Times(0);
    opener_window->focus(isolate);
    testing::Mock::VerifyAndClearExpectations(&GetPipChromeClient());

    LocalFrame::NotifyUserActivation(
        pip_frame, mojom::UserActivationNotificationType::kTest);
    EXPECT_CALL(GetPipChromeClient(), FocusPage());
    opener_window->focus(isolate);
    testing::Mock::VerifyAndClearExpectations(&GetPipChromeClient());
    EXPECT_FALSE(LocalFrame::HasTransientUserActivation(pip_frame));
  }

 private:
  Persistent<PictureInPictureControllerChromeClient> chrome_client_;
  // This is used by our chrome client to create the PiP window.  We keep
  // ownership of it here so that it outlives the GC'd objects.  The client
  // cannot own it because it also has a GC root to the client; everything would
  // leak if we did so.
  std::unique_ptr<DummyPageHolder> dummy_page_holder_;
};

TEST_F(PictureInPictureControllerTestWithChromeClient,
       CreateDocumentPictureInPictureWindow) {
  EXPECT_EQ(nullptr, PictureInPictureControllerImpl::From(GetDocument())
                         .pictureInPictureWindow());
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* pictureInPictureWindow =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  ASSERT_NE(nullptr, pictureInPictureWindow);
  Document* document = pictureInPictureWindow->document();
  ASSERT_NE(nullptr, document);

  // The Picture in Picture window's base URL should match the opener.
  EXPECT_EQ(GetOpenerURL().GetString(), document->BaseURL().GetString());

  // Verify that move* doesn't call through to the chrome client.
  EXPECT_CALL(GetPipChromeClient(), MoveWindowTo(_, _)).Times(0);
  document->domWindow()->moveTo(10, 10);
  document->domWindow()->moveBy(10, 10);
  testing::Mock::VerifyAndClearExpectations(&GetPipChromeClient());

  {
    // resizeTo consumes a user gesture, so only the first call succeeds.
    EXPECT_CALL(GetPipChromeClient(), ResizeWindowTo(_, _));
    LocalFrame::NotifyUserActivation(
        document->GetFrame(), mojom::UserActivationNotificationType::kTest);
    document->domWindow()->resizeTo(10, 10, IGNORE_EXCEPTION);
    document->domWindow()->resizeTo(20, 20, IGNORE_EXCEPTION);
    testing::Mock::VerifyAndClearExpectations(&GetPipChromeClient());
  }

  {
    // resizeBy consumes a user gesture, so only the first call succeeds.
    EXPECT_CALL(GetPipChromeClient(), ResizeWindowTo(_, _));
    LocalFrame::NotifyUserActivation(
        document->GetFrame(), mojom::UserActivationNotificationType::kTest);
    document->domWindow()->resizeBy(10, 10, IGNORE_EXCEPTION);
    document->domWindow()->resizeBy(20, 20, IGNORE_EXCEPTION);
    testing::Mock::VerifyAndClearExpectations(&GetPipChromeClient());
  }

  // Make sure that the `document` is not the same as the opener.
  EXPECT_NE(document, &GetDocument());

  // Make sure that the `window` attribute returns the window.
  {
    ScriptState* script_state =
        ToScriptStateForMainWorld(GetDocument().GetFrame());
    ScriptState::Scope entered_context_scope(script_state);
    EXPECT_EQ(pictureInPictureWindow,
              DocumentPictureInPicture::From(*GetDocument().domWindow())
                  ->window(script_state));
  }
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       CreateDocumentPictureInPictureWindowThrowsExceptionWhenDomWindowNull) {
  auto& document = GetDocument();
  auto& controller = PictureInPictureControllerImpl::From(document);
  EXPECT_EQ(controller.pictureInPictureWindow(), nullptr);

  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);

  // Enable the DocumentPictureInPictureAPI flag.
  ScopedDocumentPictureInPictureAPIForTest scoped_feature(true);

  // Get past the LocalDOMWindow::isSecureContext() check.
  const KURL opener_url = GetOpenerURL();
  document.domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      nullptr);
  document.domWindow()->GetSecurityContext().SetSecurityOrigin(
      SecurityOrigin::Create(opener_url));

  // Set the kPopups sandbox flag. This prevents the creation of the document
  // picture in picture window.
  document.domWindow()->GetSecurityContext().SetSandboxFlags(
      network::mojom::blink::WebSandboxFlags::kPopups);

  // Get past the BindingSecurity::ShouldAllowAccessTo() check.
  ScriptState* script_state = ToScriptStateForMainWorld(document.GetFrame());
  ScriptState::Scope entered_context_scope(script_state);

  // Create the DocumentPictureInPictureOptions.
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<DOMWindow>>(script_state);

  v8::Local<v8::Object> v8_object = v8::Object::New(v8_scope.GetIsolate());
  const auto promise = resolver->Promise();
  DocumentPictureInPictureOptions* options =
      DocumentPictureInPictureOptions::Create(script_state->GetIsolate(),
                                              v8_object, ASSERT_NO_EXCEPTION);

  // Set a URL for the opener window.
  document.SetURL(opener_url);
  EXPECT_EQ(opener_url.GetString(), document.BaseURL().GetString());

  // Create document picture in picture window.
  controller.CreateDocumentPictureInPictureWindow(
      script_state, *document.domWindow(), options, resolver);

  // Verify the document picture in picture window was not created.
  auto* pictureInPictureWindow = controller.documentPictureInPictureWindow();
  ASSERT_EQ(pictureInPictureWindow, nullptr);

  // Verify rejected with DOMExceptionCode::kInvalidStateError.
  EXPECT_EQ(promise.V8Promise()->State(), v8::Promise::kRejected);
  DOMException* dom_exception = V8DOMException::ToWrappable(
      script_state->GetIsolate(), promise.V8Promise()->Result());
  ASSERT_NE(dom_exception, nullptr);
  EXPECT_EQ(dom_exception->code(),
            static_cast<int>(DOMExceptionCode::kInvalidStateError));
}

TEST_F(PictureInPictureControllerTestWithChromeClient, RequiresUserGesture) {
  V8TestingScope v8_scope;
  auto* pictureInPictureWindow =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  EXPECT_FALSE(pictureInPictureWindow);
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       OpenDocumentPiPTwiceSynchronouslyDoesNotCrash) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* pictureInPictureWindow1 =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* pictureInPictureWindow2 =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());

  // This should properly return two windows.
  EXPECT_NE(nullptr, pictureInPictureWindow1);
  EXPECT_NE(nullptr, pictureInPictureWindow2);
}

TEST_F(PictureInPictureControllerTestWithChromeClient, CopiesAutoplayFlags) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);

  // Set the autoplay flags to something recognizable.
  auto* page = GetDocument().GetPage();
  page->ClearAutoplayFlags();
  const int flags = 0x1234;  // Spoiler alert: this is made up.
  page->AddAutoplayFlags(flags);

  auto* pictureInPictureWindow =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  EXPECT_EQ(pictureInPictureWindow->document()->GetPage()->AutoplayFlags(),
            flags);
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       CopiesCompatibilityMode_Quirks) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);

  GetDocument().SetCompatibilityMode(Document::kQuirksMode);

  auto* pictureInPictureWindow =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  EXPECT_EQ(pictureInPictureWindow->document()->GetCompatibilityMode(),
            Document::kQuirksMode);
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       CopiesCompatibilityMode_NoQuirks) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);

  GetDocument().SetCompatibilityMode(Document::kNoQuirksMode);

  auto* pictureInPictureWindow =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  EXPECT_EQ(pictureInPictureWindow->document()->GetCompatibilityMode(),
            Document::kNoQuirksMode);
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       DocumentPiPAllowedWithPictureInPictureRequestToken) {
  V8TestingScope v8_scope;
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope entered_context_scope(script_state);

  PictureInPictureController& controller =
      PictureInPictureController::From(GetDocument());

  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  EXPECT_FALSE(controller.IsPictureInPictureRequestTokenActive());

  controller.ActivatePictureInPictureRequestToken();
  EXPECT_TRUE(controller.IsPictureInPictureRequestTokenActive());

  // Opening the window should succeed and consume the token.
  LocalDOMWindow* pip_window =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  EXPECT_NE(nullptr, pip_window);
  EXPECT_FALSE(controller.IsPictureInPictureRequestTokenActive());
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       PictureInPictureRequestTokenConsumedEvenWithUserActivation) {
  V8TestingScope v8_scope;
  ScriptState* script_state =
      ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope entered_context_scope(script_state);

  PictureInPictureController& controller =
      PictureInPictureController::From(GetDocument());

  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  controller.ActivatePictureInPictureRequestToken();

  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  EXPECT_TRUE(controller.IsPictureInPictureRequestTokenActive());

  // Opening the window should consume the Picture-in-Picture request token
  // even when user activation is present.
  LocalDOMWindow* pip_window =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  EXPECT_NE(nullptr, pip_window);
  EXPECT_FALSE(controller.IsPictureInPictureRequestTokenActive());
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       PictureInPictureRequestTokenActivationAndConsumption) {
  PictureInPictureControllerImpl::RequestToken token;

  // The token is initially inactive, so `ConsumeIfActive` returns false.
  EXPECT_FALSE(token.IsActive());
  EXPECT_FALSE(token.ConsumeIfActive());

  // Activating the token sets it to active.
  token.Activate();
  EXPECT_TRUE(token.IsActive());

  // `ConsumeIfActive` returns true and immediately deactivates the token.
  EXPECT_TRUE(token.ConsumeIfActive());
  EXPECT_FALSE(token.IsActive());

  // Subsequent calls to `ConsumeIfActive` return false because the token was
  // already consumed.
  EXPECT_FALSE(token.ConsumeIfActive());

  // Calling `Deactivate` resets an active token to inactive.
  token.Activate();
  EXPECT_TRUE(token.IsActive());
  token.Deactivate();
  EXPECT_FALSE(token.IsActive());
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       PictureInPictureWindowActivationAllowsFocusingOpener) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  LocalDOMWindow* pip_window =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  ASSERT_NE(nullptr, pip_window);
  EXPECT_EQ(pip_window,
            PictureInPictureController::GetDocumentPictureInPictureWindow(
                GetDocument()));
  EXPECT_EQ(GetDocument().domWindow(),
            PictureInPictureController::GetDocumentPictureInPictureOwner(
                *pip_window->document()));

  // Script in the opener, e.g. handling a click in the pip window.
  ExpectPipActivationAllowsFocusingOpener(
      ToScriptStateForMainWorld(&GetFrame()), *pip_window);
}

TEST_F(PictureInPictureControllerTestWithChromeClient,
       PictureInPictureWindowActivationAllowsFocusingOpenerFromPipScript) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  LocalDOMWindow* pip_window =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  ASSERT_NE(nullptr, pip_window);

  // Script in the pip window calling opener.focus().
  ScriptState* pip_script_state =
      ToScriptStateForMainWorld(pip_window->GetFrame());
  ASSERT_NE(nullptr, pip_script_state);
  ExpectPipActivationAllowsFocusingOpener(pip_script_state, *pip_window);
}

#if BUILDFLAG(TARGET_OS_IS_ANDROID)
TEST_F(PictureInPictureControllerTestWithChromeClient,
       WindowLookupKillSwitchBlocksFocusingOpenerOnAndroid) {
  V8TestingScope v8_scope;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  LocalDOMWindow* pip_window =
      OpenDocumentPictureInPictureWindow(v8_scope, GetDocument());
  ASSERT_NE(nullptr, pip_window);

  ScopedDocumentPictureInPictureWindowLookupAndroidForTest window_lookup(false);
  EXPECT_EQ(nullptr,
            PictureInPictureController::GetDocumentPictureInPictureWindow(
                GetDocument()));
  EXPECT_EQ(nullptr,
            PictureInPictureController::GetDocumentPictureInPictureOwner(
                *pip_window->document()));

  // Even with activation in the pip window, focus() doesn't focus the opener.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope entered_context_scope(script_state);
  LocalFrame::ConsumeTransientUserActivation(&GetFrame());
  LocalFrame::NotifyUserActivation(
      pip_window->GetFrame(), mojom::UserActivationNotificationType::kTest);
  EXPECT_CALL(GetPipChromeClient(), FocusPage()).Times(0);
  GetDocument().domWindow()->focus(script_state->GetIsolate());
  testing::Mock::VerifyAndClearExpectations(&GetPipChromeClient());
}
#endif  // BUILDFLAG(TARGET_OS_IS_ANDROID)

}  // namespace blink
