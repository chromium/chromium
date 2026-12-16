// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/media_stream.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/modules/mediastream/web_media_stream_track.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track_impl.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_track.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_track_platform.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

namespace {

using ::testing::NiceMock;

class FakeMediaStreamTrackPlatform final : public MediaStreamTrackPlatform {
 public:
  explicit FakeMediaStreamTrackPlatform(StreamType type)
      : MediaStreamTrackPlatform(/*is_local_track=*/true), type_(type) {}

  std::unique_ptr<MediaStreamTrackPlatform> CreateFromComponent(
      const MediaStreamComponent* component,
      const String& id) override {
    return std::make_unique<FakeMediaStreamTrackPlatform>(type_);
  }
  void SetEnabled(bool enabled) override {}
  void SetContentHint(
      WebMediaStreamTrack::ContentHintType content_hint) override {}
  void StopAndNotify(base::OnceClosure callback) override {
    if (callback) {
      std::move(callback).Run();
    }
  }
  StreamType Type() const override { return type_; }

 private:
  const StreamType type_;
};

// Audio source whose EnsureSourceIsStarted() fails, causing cloning a track
// connected to it to synchronously stop the source and dispatch `ended`.
class FailingStartAudioSource final : public MediaStreamAudioSource {
 public:
  FailingStartAudioSource()
      : MediaStreamAudioSource(scheduler::GetSingleThreadTaskRunnerForTesting(),
                               /*is_local_source=*/true) {}

 protected:
  bool EnsureSourceIsStarted() override { return false; }
};

class LambdaEventListener final : public NativeEventListener {
 public:
  explicit LambdaEventListener(base::RepeatingClosure callback)
      : callback_(std::move(callback)) {}

  void Invoke(ExecutionContext*, Event*) override { callback_.Run(); }

 private:
  base::RepeatingClosure callback_;
};

MockMediaStreamTrack* CreateMockVideoTrack(const String& id) {
  auto* source = MakeGarbageCollected<MediaStreamSource>(
      id, MediaStreamSource::kTypeVideo, id, /*remote=*/false,
      /*platform_source=*/nullptr);
  auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
      id, source,
      std::make_unique<FakeMediaStreamTrackPlatform>(
          MediaStreamTrackPlatform::StreamType::kVideo));
  auto* track = MakeGarbageCollected<NiceMock<MockMediaStreamTrack>>();
  track->SetId(id);
  track->SetKind("video");
  track->SetComponent(component);
  track->SetEnded(false);
  return track;
}

MediaStreamTrackImpl* CreateRealAudioTrack(ExecutionContext* context,
                                           const String& id,
                                           bool fail_on_start) {
  std::unique_ptr<MediaStreamAudioSource> platform_source;
  if (fail_on_start) {
    platform_source = std::make_unique<FailingStartAudioSource>();
  } else {
    platform_source = std::make_unique<MediaStreamAudioSource>(
        scheduler::GetSingleThreadTaskRunnerForTesting(),
        /*is_local_source=*/true);
  }
  auto* source = MakeGarbageCollected<MediaStreamSource>(
      id, MediaStreamSource::kTypeAudio, id, /*remote=*/false,
      std::move(platform_source));
  auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
      id, source,
      std::make_unique<MediaStreamAudioTrack>(/*is_local_track=*/true));
  return MakeGarbageCollected<MediaStreamTrackImpl>(context, component);
}

class MediaStreamTest : public testing::Test {
 public:
  ~MediaStreamTest() override { WebHeap::CollectAllGarbageForTesting(); }

 protected:
  test::TaskEnvironment task_environment_;
};

// Regression test for crbug.com/593140830: cloning a real MediaStreamTrackImpl
// audio track whose source fails to start synchronously dispatches `ended`.
// Mutating both audio and video track vectors from the `ended` listener must
// not use-after-free `audio_tracks_` or `video_tracks_`.
TEST_F(MediaStreamTest, CloneSurvivesEndedEventMutationDuringClone) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  MediaStreamTrackVector initial_tracks;
  MediaStreamTrackImpl* failing_audio =
      CreateRealAudioTrack(context, "audio_0", /*fail_on_start=*/true);
  initial_tracks.push_back(failing_audio);
  for (int i = 1; i < 4; ++i) {
    initial_tracks.push_back(
        CreateRealAudioTrack(context, StrCat({"audio_", String::Number(i)}),
                             /*fail_on_start=*/false));
  }
  for (int i = 0; i < 2; ++i) {
    initial_tracks.push_back(
        CreateMockVideoTrack(StrCat({"video_", String::Number(i)})));
  }
  MediaStream* stream = MediaStream::Create(context, initial_tracks);
  ASSERT_EQ(stream->getAudioTracks().size(), 4u);
  ASSERT_EQ(stream->getVideoTracks().size(), 2u);

  for (wtf_size_t i = 0; i < 2; ++i) {
    auto* video_track =
        static_cast<MockMediaStreamTrack*>(stream->getVideoTracks()[i].Get());
    EXPECT_CALL(*video_track, clone(context))
        .WillOnce([i](ExecutionContext*) -> MediaStreamTrack* {
          return CreateMockVideoTrack(
              StrCat({"cloned_video_", String::Number(i)}));
        });
  }

  bool ended_fired = false;
  failing_audio->addEventListener(
      event_type_names::kEnded,
      MakeGarbageCollected<LambdaEventListener>(base::BindRepeating(
          [](MediaStream* stream, ExecutionContext* context,
             bool* ended_fired) {
            *ended_fired = true;
            // Remove existing audio and video tracks, then add many new ones
            // to force backing reallocation and sweep old backings.
            for (const auto& track : stream->getTracks()) {
              stream->removeTrack(track.Get(), ASSERT_NO_EXCEPTION);
            }
            for (int j = 0; j < 20; ++j) {
              stream->addTrack(
                  CreateRealAudioTrack(
                      context, StrCat({"extra_audio_", String::Number(j)}),
                      /*fail_on_start=*/false),
                  ASSERT_NO_EXCEPTION);
              stream->addTrack(CreateMockVideoTrack(
                                   StrCat({"extra_video_", String::Number(j)})),
                               ASSERT_NO_EXCEPTION);
            }
            WebHeap::CollectGarbageForTesting();
          },
          WrapPersistent(stream), WrapPersistent(context),
          base::Unretained(&ended_fired))));
  initial_tracks.clear();

  MediaStream* cloned = stream->clone(scope.GetScriptState());
  ASSERT_TRUE(cloned);
  EXPECT_TRUE(ended_fired);
  EXPECT_NE(cloned->id(), stream->id());
  EXPECT_EQ(cloned->getAudioTracks().size(), 4u);
  ASSERT_EQ(cloned->getVideoTracks().size(), 2u);
  EXPECT_EQ(cloned->getVideoTracks()[0]->id(), "cloned_video_0");
  EXPECT_EQ(cloned->getVideoTracks()[1]->id(), "cloned_video_1");
  EXPECT_EQ(stream->getAudioTracks().size(), 20u);
  EXPECT_EQ(stream->getVideoTracks().size(), 20u);
}

// Regression test for crbug.com/593140830: MediaStream::clone() must not
// use-after-free `video_tracks_` if a track's clone() synchronously calls
// addTrack() and forces the vector backing to reallocate and be swept.
TEST_F(MediaStreamTest, CloneSurvivesAddTrackDuringClone) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  MediaStreamTrackVector initial_tracks;
  for (int i = 0; i < 4; ++i) {
    initial_tracks.push_back(
        CreateMockVideoTrack(StrCat({"video_", String::Number(i)})));
  }
  MediaStream* stream = MediaStream::Create(context, initial_tracks);
  ASSERT_EQ(stream->getVideoTracks().size(), 4u);

  for (wtf_size_t i = 0; i < initial_tracks.size(); ++i) {
    auto* mock_track =
        static_cast<MockMediaStreamTrack*>(initial_tracks[i].Get());
    EXPECT_CALL(*mock_track, clone(context))
        .WillOnce([stream, i](ExecutionContext*) -> MediaStreamTrack* {
          if (i == 0) {
            // Mutate `video_tracks_` heavily to force reallocation, then
            // sweep unreferenced old vector backings mid-clone.
            for (int j = 0; j < 20; ++j) {
              stream->addTrack(CreateMockVideoTrack(
                                   StrCat({"extra_video_", String::Number(j)})),
                               ASSERT_NO_EXCEPTION);
            }
            WebHeap::CollectGarbageForTesting();
          }
          return CreateMockVideoTrack(
              StrCat({"cloned_video_", String::Number(i)}));
        });
  }

  MediaStream* cloned = stream->clone(scope.GetScriptState());
  ASSERT_TRUE(cloned);
  const MediaStreamTrackVector cloned_tracks = cloned->getVideoTracks();
  ASSERT_EQ(cloned_tracks.size(), 4u);
  for (wtf_size_t i = 0; i < cloned_tracks.size(); ++i) {
    EXPECT_EQ(cloned_tracks[i]->id(),
              StrCat({"cloned_video_", String::Number(i)}));
  }
  EXPECT_EQ(stream->getVideoTracks().size(), 24u);
}

// Regression test for crbug.com/593140830: MediaStream::clone() must keep
// snapshotted tracks alive across GC even if a track's clone() synchronously
// removes all tracks from `stream` (emptying it) and triggers GC.
TEST_F(MediaStreamTest, CloneSurvivesRemoveTrackDuringClone) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  MediaStreamTrackVector initial_tracks;
  for (int i = 0; i < 4; ++i) {
    initial_tracks.push_back(
        CreateMockVideoTrack(StrCat({"video_", String::Number(i)})));
  }
  MediaStream* stream = MediaStream::Create(context, initial_tracks);
  ASSERT_EQ(stream->getVideoTracks().size(), 4u);

  for (wtf_size_t i = 0; i < initial_tracks.size(); ++i) {
    auto* mock_track =
        static_cast<MockMediaStreamTrack*>(initial_tracks[i].Get());
    EXPECT_CALL(*mock_track, clone(context))
        .WillOnce([stream, i](ExecutionContext*) -> MediaStreamTrack* {
          if (i == 0) {
            for (const auto& track : stream->getTracks()) {
              stream->removeTrack(track.Get(), ASSERT_NO_EXCEPTION);
            }
            WebHeap::CollectGarbageForTesting();
          }
          return CreateMockVideoTrack(
              StrCat({"cloned_video_", String::Number(i)}));
        });
  }
  // Clear `initial_tracks` so only the snapshot inside MediaStream::clone()
  // keeps the removed tracks alive across GC.
  initial_tracks.clear();

  MediaStream* cloned = stream->clone(scope.GetScriptState());
  ASSERT_TRUE(cloned);
  const MediaStreamTrackVector cloned_tracks = cloned->getVideoTracks();
  ASSERT_EQ(cloned_tracks.size(), 4u);
  for (wtf_size_t i = 0; i < cloned_tracks.size(); ++i) {
    EXPECT_EQ(cloned_tracks[i]->id(),
              StrCat({"cloned_video_", String::Number(i)}));
  }
  EXPECT_TRUE(stream->getVideoTracks().empty());
  EXPECT_FALSE(stream->active());
  EXPECT_TRUE(cloned->active());
}

TEST_F(MediaStreamTest, CloneEmptyStream) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  MediaStream* stream = MediaStream::Create(context);
  ASSERT_TRUE(stream->getTracks().empty());

  MediaStream* cloned = stream->clone(scope.GetScriptState());
  ASSERT_TRUE(cloned);
  EXPECT_TRUE(cloned->getTracks().empty());
  EXPECT_FALSE(cloned->active());
  EXPECT_NE(cloned->id(), stream->id());
}

TEST_F(MediaStreamTest, CloneSurvivesReentrantCloneDuringMutation) {
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  MediaStreamTrackVector initial_tracks;
  for (int i = 0; i < 2; ++i) {
    initial_tracks.push_back(
        CreateMockVideoTrack(StrCat({"video_", String::Number(i)})));
  }
  MediaStream* stream = MediaStream::Create(context, initial_tracks);

  auto* track_0 = static_cast<MockMediaStreamTrack*>(initial_tracks[0].Get());
  auto* track_1 = static_cast<MockMediaStreamTrack*>(initial_tracks[1].Get());
  auto* extra_track = CreateMockVideoTrack("extra_video");

  Persistent<MediaStream> inner_cloned;
  EXPECT_CALL(*track_0, clone(context))
      .WillOnce([stream, track_1, extra_track, &scope,
                 &inner_cloned](ExecutionContext*) -> MediaStreamTrack* {
        stream->removeTrack(track_1, ASSERT_NO_EXCEPTION);
        stream->addTrack(extra_track, ASSERT_NO_EXCEPTION);
        inner_cloned = stream->clone(scope.GetScriptState());
        return CreateMockVideoTrack("outer_cloned_0");
      })
      .WillOnce([](ExecutionContext*) -> MediaStreamTrack* {
        return CreateMockVideoTrack("inner_cloned_0");
      });
  EXPECT_CALL(*extra_track, clone(context))
      .WillOnce([](ExecutionContext*) -> MediaStreamTrack* {
        return CreateMockVideoTrack("inner_cloned_extra");
      });
  EXPECT_CALL(*track_1, clone(context))
      .WillOnce([](ExecutionContext*) -> MediaStreamTrack* {
        return CreateMockVideoTrack("outer_cloned_1");
      });

  MediaStream* outer_cloned = stream->clone(scope.GetScriptState());
  ASSERT_TRUE(outer_cloned);
  ASSERT_TRUE(inner_cloned);
  EXPECT_NE(outer_cloned->id(), inner_cloned->id());
  EXPECT_NE(outer_cloned->id(), stream->id());
  EXPECT_NE(inner_cloned->id(), stream->id());

  // Outer clone preserved the original [video_0, video_1] snapshot.
  ASSERT_EQ(outer_cloned->getVideoTracks().size(), 2u);
  EXPECT_EQ(outer_cloned->getVideoTracks()[0]->id(), "outer_cloned_0");
  EXPECT_EQ(outer_cloned->getVideoTracks()[1]->id(), "outer_cloned_1");

  // Inner clone preserved the mutated [video_0, extra_video] snapshot.
  ASSERT_EQ(inner_cloned->getVideoTracks().size(), 2u);
  EXPECT_EQ(inner_cloned->getVideoTracks()[0]->id(), "inner_cloned_0");
  EXPECT_EQ(inner_cloned->getVideoTracks()[1]->id(), "inner_cloned_extra");
}

}  // namespace

}  // namespace blink
