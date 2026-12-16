// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/webrtc_media_stream_track_adapter_map.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/test_timeouts.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/modules/peerconnection/mock_peer_connection_dependency_factory.h"
#include "third_party/blink/renderer/modules/peerconnection/testing/shutdownable_single_thread_task_runner.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_persistent.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/mediastream/transferred_media_stream_component.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/webrtc/api/media_stream_interface.h"
#include "third_party/webrtc/api/scoped_refptr.h"

namespace blink {

namespace {

class WebRtcMediaStreamTrackAdapterMapTest : public ::testing::Test {
 public:
  void SetUp() override {
    dependency_factory_ =
        MakeGarbageCollected<MockPeerConnectionDependencyFactory>();
    main_thread_ = blink::scheduler::GetSingleThreadTaskRunnerForTesting();
    map_ = base::MakeRefCounted<blink::WebRtcMediaStreamTrackAdapterMap>(
        dependency_factory_.Get(), main_thread_);
  }

  void TearDown() override { blink::WebHeap::CollectAllGarbageForTesting(); }

  scoped_refptr<base::SingleThreadTaskRunner> signaling_thread() const {
    return dependency_factory_->GetWebRtcSignalingTaskRunner();
  }

  MediaStreamComponent* CreateLocalTrack(const std::string& id) {
    auto audio_source = std::make_unique<MediaStreamAudioSource>(
        scheduler::GetSingleThreadTaskRunnerForTesting(), true);
    MediaStreamAudioSource* audio_source_ptr = audio_source.get();
    auto* source = MakeGarbageCollected<MediaStreamSource>(
        String::FromUtf8(id), MediaStreamSource::kTypeAudio,
        "local_audio_track", false, std::move(audio_source));

    auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
        source->Id(), source,
        std::make_unique<MediaStreamAudioTrack>(/*is_local=*/true));
    audio_source_ptr->ConnectToInitializedTrack(component);
    return component;
  }

  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
  GetOrCreateRemoteTrackAdapter(webrtc::MediaStreamTrackInterface* webrtc_track,
                                bool wait_for_initialization = true) {
    DCHECK(main_thread_->BelongsToCurrentThread());
    std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
        adapter;
    PostCrossThreadTask(
        *signaling_thread(), FROM_HERE,
        CrossThreadBindOnce(&WebRtcMediaStreamTrackAdapterMapTest::
                                GetOrCreateRemoteTrackAdapterOnSignalingThread,
                            CrossThreadUnretained(this),
                            CrossThreadUnretained(webrtc_track),
                            CrossThreadUnretained(&adapter)));
    RunMessageLoopsUntilIdle(wait_for_initialization);
    DCHECK(adapter);
    if (wait_for_initialization) {
      DCHECK(adapter->is_initialized());
    } else {
      DCHECK(!adapter->is_initialized());
    }
    return adapter;
  }

  void GetOrCreateRemoteTrackAdapterOnSignalingThread(
      webrtc::MediaStreamTrackInterface* webrtc_track,
      std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>*
          adapter) {
    DCHECK(signaling_thread()->BelongsToCurrentThread());
    *adapter =
        map_->GetOrCreateRemoteTrackAdapter(webrtc_track, signaling_thread());
  }

  // Runs message loops on the webrtc signaling thread and the main thread until
  // idle.
  void RunMessageLoopsUntilIdle(bool run_loop_on_main_thread = true) {
    DCHECK(main_thread_->BelongsToCurrentThread());
    base::WaitableEvent waitable_event(
        base::WaitableEvent::ResetPolicy::MANUAL,
        base::WaitableEvent::InitialState::NOT_SIGNALED);
    PostCrossThreadTask(
        *signaling_thread(), FROM_HERE,
        CrossThreadBindOnce(&WebRtcMediaStreamTrackAdapterMapTest::
                                RunMessageLoopUntilIdleOnSignalingThread,
                            CrossThreadUnretained(this),
                            CrossThreadUnretained(&waitable_event)));
    waitable_event.Wait();
    if (run_loop_on_main_thread)
      base::RunLoop().RunUntilIdle();
  }

  void RunMessageLoopUntilIdleOnSignalingThread(
      base::WaitableEvent* waitable_event) {
    DCHECK(signaling_thread()->BelongsToCurrentThread());
    base::RunLoop().RunUntilIdle();
    waitable_event->Signal();
  }

  struct ShutdownableAdapterMap {
    scoped_refptr<ShutdownableSingleThreadTaskRunner> runner;
    scoped_refptr<WebRtcMediaStreamTrackAdapterMap> map;
  };

  ShutdownableAdapterMap CreateShutdownableAdapterMap() {
    auto runner =
        base::MakeRefCounted<ShutdownableSingleThreadTaskRunner>(main_thread_);
    auto map = base::MakeRefCounted<WebRtcMediaStreamTrackAdapterMap>(
        dependency_factory_, runner);
    return {std::move(runner), std::move(map)};
  }

  struct LocalAudioAdapterSetup {
    Persistent<MediaStreamComponent> track;
    std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef> adapter_ref;
    webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> webrtc_track;
  };

  LocalAudioAdapterSetup CreateLocalAudioAdapterSetup(
      WebRtcMediaStreamTrackAdapterMap& map) {
    Persistent<MediaStreamComponent> track = CreateLocalTrack("local_audio");
    std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef> adapter_ref =
        map.GetOrCreateLocalTrackAdapter(track);
    CHECK(adapter_ref);
    webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> webrtc_track =
        adapter_ref->webrtc_track();
    EXPECT_TRUE(webrtc_track->enabled());
    return {std::move(track), std::move(adapter_ref), std::move(webrtc_track)};
  }

  void VerifyLocalAudioSinkRemoved(
      MediaStreamComponent* track,
      webrtc::MediaStreamTrackInterface* webrtc_track) {
    track->SetEnabled(false);
    RunMessageLoopsUntilIdle();
    // Expect that `SetEnabled(false)` did not propagate because the audio sink
    // was removed.
    EXPECT_TRUE(webrtc_track->enabled());
    track->SetEnabled(true);
    MediaStreamAudioTrack::From(track)->Stop();
  }

  void PostCreateAndDropRemoteAudioAdapter(
      scoped_refptr<WebRtcMediaStreamTrackAdapterMap> map,
      webrtc::MediaStreamTrackInterface* webrtc_track) {
    PostCrossThreadTask(
        *signaling_thread(), FROM_HERE,
        CrossThreadBindOnce(
            [](scoped_refptr<WebRtcMediaStreamTrackAdapterMap> map,
               scoped_refptr<base::SingleThreadTaskRunner> signaling_runner,
               webrtc::MediaStreamTrackInterface* track) {
              std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>
                  ref = map->GetOrCreateRemoteTrackAdapter(
                      track, std::move(signaling_runner));
              // Both InitializeOnMainThread() and DisposeAdapterRef() posts are
              // refused when `ref` goes out of scope here.
            },
            std::move(map), signaling_thread(),
            CrossThreadUnretained(webrtc_track)));
  }

  void VerifyRemoteAudioObserverUnregistered(
      MockWebRtcAudioTrack* webrtc_track) {
    // Allow disposal on the main thread and observer unregistration on the
    // signaling thread to complete before firing SetEnded().
    RunMessageLoopsUntilIdle();
    RunMessageLoopsUntilIdle();
    PostCrossThreadTask(
        *signaling_thread(), FROM_HERE,
        CrossThreadBindOnce(&MockWebRtcAudioTrack::SetEnded,
                            CrossThreadUnretained(webrtc_track)));
    RunMessageLoopsUntilIdle();
  }

 protected:
  test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform_;

  CrossThreadPersistent<MockPeerConnectionDependencyFactory>
      dependency_factory_;
  scoped_refptr<base::SingleThreadTaskRunner> main_thread_;
  scoped_refptr<blink::WebRtcMediaStreamTrackAdapterMap> map_;
};

}  // namespace

TEST_F(WebRtcMediaStreamTrackAdapterMapTest, AddAndRemoveLocalTrackAdapter) {
  MediaStreamComponent* track = CreateLocalTrack("local_track");
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      adapter_ref = map_->GetOrCreateLocalTrackAdapter(track);
  EXPECT_TRUE(adapter_ref->is_initialized());
  EXPECT_EQ(adapter_ref->GetAdapterForTesting(),
            map_->GetLocalTrackAdapter(track)->GetAdapterForTesting());
  EXPECT_EQ(1u, map_->GetLocalTrackCount());

  // "GetOrCreate" for already existing track.
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      adapter_ref2 = map_->GetOrCreateLocalTrackAdapter(track);
  EXPECT_EQ(adapter_ref->GetAdapterForTesting(),
            adapter_ref2->GetAdapterForTesting());
  EXPECT_EQ(1u, map_->GetLocalTrackCount());

  adapter_ref2.reset();  // Not the last reference.
  EXPECT_TRUE(adapter_ref->GetAdapterForTesting()->is_initialized());
  EXPECT_EQ(1u, map_->GetLocalTrackCount());

  // Destroying all references to the adapter should remove it from the map and
  // dispose it.
  adapter_ref.reset();
  EXPECT_EQ(0u, map_->GetLocalTrackCount());
  EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(track));
  // Allow the disposing of track to occur.
  RunMessageLoopsUntilIdle();
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest, AddAndRemoveRemoteTrackAdapter) {
  scoped_refptr<blink::MockWebRtcAudioTrack> webrtc_track =
      blink::MockWebRtcAudioTrack::Create("remote_track");
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      adapter_ref = GetOrCreateRemoteTrackAdapter(webrtc_track.get());
  EXPECT_TRUE(adapter_ref->is_initialized());
  EXPECT_EQ(
      adapter_ref->GetAdapterForTesting(),
      map_->GetRemoteTrackAdapter(webrtc_track.get())->GetAdapterForTesting());
  EXPECT_EQ(1u, map_->GetRemoteTrackCount());

  // "GetOrCreate" for already existing track.
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      adapter_ref2 = GetOrCreateRemoteTrackAdapter(webrtc_track.get());
  EXPECT_EQ(adapter_ref->GetAdapterForTesting(),
            adapter_ref2->GetAdapterForTesting());
  EXPECT_EQ(1u, map_->GetRemoteTrackCount());

  adapter_ref2.reset();  // Not the last reference.
  EXPECT_TRUE(adapter_ref->GetAdapterForTesting()->is_initialized());
  EXPECT_EQ(1u, map_->GetRemoteTrackCount());

  // Destroying all references to the adapter should remove it from the map and
  // dispose it.
  adapter_ref.reset();
  EXPECT_EQ(0u, map_->GetRemoteTrackCount());
  EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(webrtc_track.get()));
  // Allow the disposing of track to occur.
  RunMessageLoopsUntilIdle();
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest,
       InitializeRemoteTrackAdapterExplicitly) {
  scoped_refptr<blink::MockWebRtcAudioTrack> webrtc_track =
      blink::MockWebRtcAudioTrack::Create("remote_track");
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      adapter_ref = GetOrCreateRemoteTrackAdapter(webrtc_track.get(), false);
  EXPECT_FALSE(adapter_ref->is_initialized());
  adapter_ref->InitializeOnMainThread();
  EXPECT_TRUE(adapter_ref->is_initialized());

  EXPECT_EQ(1u, map_->GetRemoteTrackCount());
  // Ensure the implicit initialization's posted task is run after it is already
  // initialized.
  RunMessageLoopsUntilIdle();
  // Destroying all references to the adapter should remove it from the map and
  // dispose it.
  adapter_ref.reset();
  EXPECT_EQ(0u, map_->GetRemoteTrackCount());
  EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(webrtc_track.get()));
  // Allow the disposing of track to occur.
  RunMessageLoopsUntilIdle();
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest,
       LocalAndRemoteTrackAdaptersWithSameID) {
  // Local and remote tracks should be able to use the same id without conflict.
  const char* id = "id";

  MediaStreamComponent* local_track = CreateLocalTrack(id);
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      local_adapter = map_->GetOrCreateLocalTrackAdapter(local_track);
  EXPECT_TRUE(local_adapter->is_initialized());
  EXPECT_EQ(local_adapter->GetAdapterForTesting(),
            map_->GetLocalTrackAdapter(local_track)->GetAdapterForTesting());
  EXPECT_EQ(1u, map_->GetLocalTrackCount());

  scoped_refptr<blink::MockWebRtcAudioTrack> remote_webrtc_track =
      blink::MockWebRtcAudioTrack::Create(id);
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      remote_adapter = GetOrCreateRemoteTrackAdapter(remote_webrtc_track.get());
  EXPECT_TRUE(remote_adapter->is_initialized());
  EXPECT_EQ(remote_adapter->GetAdapterForTesting(),
            map_->GetRemoteTrackAdapter(remote_webrtc_track.get())
                ->GetAdapterForTesting());
  EXPECT_NE(local_adapter->GetAdapterForTesting(),
            remote_adapter->GetAdapterForTesting());
  EXPECT_EQ(1u, map_->GetRemoteTrackCount());

  // Destroying all references to the adapters should remove them from the map.
  local_adapter.reset();
  remote_adapter.reset();
  EXPECT_EQ(0u, map_->GetLocalTrackCount());
  EXPECT_EQ(0u, map_->GetRemoteTrackCount());
  EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(local_track));
  EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(remote_webrtc_track.get()));
  // Allow the disposing of tracks to occur.
  RunMessageLoopsUntilIdle();
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest, GetMissingLocalTrackAdapter) {
  MediaStreamComponent* local_track = CreateLocalTrack("missing");
  EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(local_track));
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest, GetMissingRemoteTrackAdapter) {
  scoped_refptr<blink::MockWebRtcAudioTrack> webrtc_track =
      blink::MockWebRtcAudioTrack::Create("missing");
  EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(webrtc_track.get()));
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest,
       DestroyAdapterRefOnSignalingThread) {
  MediaStreamComponent* track = CreateLocalTrack("local_track");
  std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
      adapter_ref = map_->GetOrCreateLocalTrackAdapter(track);
  EXPECT_TRUE(adapter_ref->is_initialized());
  EXPECT_EQ(1u, map_->GetLocalTrackCount());

  // Destroying the AdapterRef on the signaling thread should post the removal
  // and disposal to the main thread.
  PostCrossThreadTask(
      *signaling_thread(), FROM_HERE,
      CrossThreadBindOnce(
          [](std::unique_ptr<
              blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef> ref) {
            // Destroyed when going out of scope on the signaling thread.
          },
          std::move(adapter_ref)));
  RunMessageLoopsUntilIdle();
  EXPECT_EQ(0u, map_->GetLocalTrackCount());
  EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(track));
}

// Regression test for crbug.com/597437959.
TEST_F(
    WebRtcMediaStreamTrackAdapterMapTest,
    DestroyLocalAudioAdapterRefOnSignalingThreadAfterMainTaskRunnerShutdown) {
  ShutdownableAdapterMap shutdownable = CreateShutdownableAdapterMap();
  LocalAudioAdapterSetup setup =
      CreateLocalAudioAdapterSetup(*shutdownable.map);

  shutdownable.runner->Shutdown();
  PostCrossThreadTask(
      *signaling_thread(), FROM_HERE,
      CrossThreadBindOnce(
          [](std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>
                 ref) {
            // Destroyed on the signaling thread after the main task runner was
            // shut down; DisposeAdapterRef() post is refused.
          },
          std::move(setup.adapter_ref)));
  RunMessageLoopsUntilIdle(/*run_loop_on_main_thread=*/false);

  // Destroying the map on the main thread must still dispose the adapter and
  // unregister its WebRtcAudioSink from `setup.track` before freeing the sink.
  shutdownable.map.reset();
  VerifyLocalAudioSinkRemoved(setup.track, setup.webrtc_track.get());
}

// Regression test for crbug.com/597437959.
TEST_F(
    WebRtcMediaStreamTrackAdapterMapTest,
    DestroyLocalAudioAdapterRefAndMapOnSignalingThreadAfterMainTaskRunnerShutdown) {
  ShutdownableAdapterMap shutdownable = CreateShutdownableAdapterMap();
  LocalAudioAdapterSetup setup =
      CreateLocalAudioAdapterSetup(*shutdownable.map);

  shutdownable.runner->Shutdown();
  base::WaitableEvent map_released_on_main_thread(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  PostCrossThreadTask(
      *signaling_thread(), FROM_HERE,
      CrossThreadBindOnce(
          [](base::WaitableEvent* map_released,
             std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>
                 ref) {
            map_released->Wait();
            // Destroyed on the signaling thread after the main task runner was
            // shut down and the main thread dropped its map reference, so
            // `~WebRtcMediaStreamTrackAdapterMap()` runs on the signaling
            // thread.
          },
          CrossThreadUnretained(&map_released_on_main_thread),
          std::move(setup.adapter_ref)));
  shutdownable.map.reset();
  map_released_on_main_thread.Signal();

  // Destroying the map on the signaling thread must still dispose the adapter
  // on the main thread and unregister its WebRtcAudioSink from `setup.track`
  // before freeing the sink.
  RunMessageLoopsUntilIdle();
  VerifyLocalAudioSinkRemoved(setup.track, setup.webrtc_track.get());
}

// Regression test for crbug.com/597437959.
TEST_F(
    WebRtcMediaStreamTrackAdapterMapTest,
    DestroyRemoteAudioAdapterRefOnSignalingThreadAfterMainTaskRunnerShutdown) {
  ShutdownableAdapterMap shutdownable = CreateShutdownableAdapterMap();
  scoped_refptr<MockWebRtcAudioTrack> webrtc_track =
      MockWebRtcAudioTrack::Create("remote_audio");

  shutdownable.runner->Shutdown();
  PostCreateAndDropRemoteAudioAdapter(shutdownable.map, webrtc_track.get());
  RunMessageLoopsUntilIdle(/*run_loop_on_main_thread=*/false);

  shutdownable.map.reset();
  VerifyRemoteAudioObserverUnregistered(webrtc_track.get());
}

// Regression test for crbug.com/597437959.
TEST_F(
    WebRtcMediaStreamTrackAdapterMapTest,
    DestroyRemoteAudioAdapterRefAndMapOnSignalingThreadAfterMainTaskRunnerShutdown) {
  ShutdownableAdapterMap shutdownable = CreateShutdownableAdapterMap();
  scoped_refptr<MockWebRtcAudioTrack> webrtc_track =
      MockWebRtcAudioTrack::Create("remote_audio");

  shutdownable.runner->Shutdown();
  // Move the last `map` reference into the task so
  // `~WebRtcMediaStreamTrackAdapterMap()` runs on the signaling thread.
  PostCreateAndDropRemoteAudioAdapter(std::move(shutdownable.map),
                                      webrtc_track.get());
  VerifyRemoteAudioObserverUnregistered(webrtc_track.get());
}

namespace {

class ScopedNextComponentUniqueId {
 public:
  explicit ScopedNextComponentUniqueId(uint64_t next_id)
      : previous_id_(
            MediaStreamComponentImpl::SetNextUniqueIdForTesting(next_id)) {}
  ~ScopedNextComponentUniqueId() {
    MediaStreamComponentImpl::SetNextUniqueIdForTesting(previous_id_);
  }

 private:
  const uint64_t previous_id_;
};

}  // namespace

TEST_F(WebRtcMediaStreamTrackAdapterMapTest,
       LocalTrackAdaptersAcross32BitUniqueIdBoundary) {
  constexpr uint64_t kStartId = 0xfffffffcULL;
  constexpr size_t kTrackCount = 16u;
  ScopedNextComponentUniqueId scoped_id(kStartId);

  std::vector<Persistent<MediaStreamComponent>> tracks;
  std::vector<std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>>
      adapter_refs;
  tracks.reserve(kTrackCount);
  adapter_refs.reserve(kTrackCount);

  MediaStreamComponent* base_track = CreateLocalTrack("local_track_0");
  tracks.push_back(base_track);
  for (size_t i = 1; i < kTrackCount; ++i) {
    // Exercise both direct construction and Clone() across the 32-bit boundary.
    MediaStreamComponent* track =
        (i % 2 == 1)
            ? base_track->Clone()
            : CreateLocalTrack("local_track_" + base::NumberToString(i));
    tracks.push_back(track);
  }

  for (size_t i = 0; i < kTrackCount; ++i) {
    EXPECT_EQ(tracks[i]->UniqueId(), kStartId + i);
    auto ref = map_->GetOrCreateLocalTrackAdapter(tracks[i].Get());
    ASSERT_TRUE(ref);
    ASSERT_TRUE(ref->is_initialized());
    adapter_refs.push_back(std::move(ref));
  }
  EXPECT_EQ(kTrackCount, map_->GetLocalTrackCount());

  // After inserting enough entries to trigger HashMap rehashes across 2^32,
  // verify primary and secondary lookups on both the main and signaling
  // threads.
  for (size_t i = 0; i < kTrackCount; ++i) {
    auto by_component = map_->GetLocalTrackAdapter(tracks[i].Get());
    ASSERT_TRUE(by_component);
    EXPECT_EQ(adapter_refs[i]->GetAdapterForTesting(),
              by_component->GetAdapterForTesting());

    webrtc::MediaStreamTrackInterface* webrtc_track =
        adapter_refs[i]->webrtc_track().get();
    auto by_webrtc = map_->GetLocalTrackAdapter(webrtc_track);
    ASSERT_TRUE(by_webrtc);
    EXPECT_EQ(adapter_refs[i]->GetAdapterForTesting(),
              by_webrtc->GetAdapterForTesting());

    std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>
        signaling_lookup;
    PostCrossThreadTask(
        *signaling_thread(), FROM_HERE,
        CrossThreadBindOnce(
            [](scoped_refptr<WebRtcMediaStreamTrackAdapterMap> map,
               webrtc::MediaStreamTrackInterface* track,
               std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>*
                   out_ref) { *out_ref = map->GetLocalTrackAdapter(track); },
            map_, CrossThreadUnretained(webrtc_track),
            CrossThreadUnretained(&signaling_lookup)));
    RunMessageLoopsUntilIdle();
    ASSERT_TRUE(signaling_lookup);
    EXPECT_EQ(adapter_refs[i]->GetAdapterForTesting(),
              signaling_lookup->GetAdapterForTesting());
  }

  adapter_refs.clear();
  RunMessageLoopsUntilIdle();
  EXPECT_EQ(0u, map_->GetLocalTrackCount());
  for (size_t i = 0; i < kTrackCount; ++i) {
    EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(tracks[i].Get()));
  }
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest,
       RemoteTrackAdaptersAcross32BitUniqueIdBoundary) {
  constexpr uint64_t kStartId = 0xfffffffcULL;
  constexpr size_t kTrackCount = 16u;
  ScopedNextComponentUniqueId scoped_id(kStartId);

  std::vector<scoped_refptr<MockWebRtcAudioTrack>> webrtc_tracks;
  std::vector<std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>>
      adapter_refs;
  webrtc_tracks.reserve(kTrackCount);
  adapter_refs.reserve(kTrackCount);

  for (size_t i = 0; i < kTrackCount; ++i) {
    auto webrtc_track =
        MockWebRtcAudioTrack::Create("remote_track_" + base::NumberToString(i));
    auto ref = GetOrCreateRemoteTrackAdapter(webrtc_track.get());
    ASSERT_TRUE(ref);
    ASSERT_TRUE(ref->is_initialized());
    EXPECT_EQ(ref->track()->UniqueId(), kStartId + i);
    webrtc_tracks.push_back(std::move(webrtc_track));
    adapter_refs.push_back(std::move(ref));
  }
  EXPECT_EQ(kTrackCount, map_->GetRemoteTrackCount());

  for (size_t i = 0; i < kTrackCount; ++i) {
    auto by_component = map_->GetRemoteTrackAdapter(adapter_refs[i]->track());
    ASSERT_TRUE(by_component);
    EXPECT_EQ(adapter_refs[i]->GetAdapterForTesting(),
              by_component->GetAdapterForTesting());

    auto by_webrtc = map_->GetRemoteTrackAdapter(webrtc_tracks[i].get());
    ASSERT_TRUE(by_webrtc);
    EXPECT_EQ(adapter_refs[i]->GetAdapterForTesting(),
              by_webrtc->GetAdapterForTesting());
  }

  adapter_refs.clear();
  RunMessageLoopsUntilIdle();
  EXPECT_EQ(0u, map_->GetRemoteTrackCount());
  for (size_t i = 0; i < kTrackCount; ++i) {
    EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(webrtc_tracks[i].get()));
  }
}

TEST_F(WebRtcMediaStreamTrackAdapterMapTest, InvalidLookupKeysReturnNull) {
  // An uninitialized TransferredMediaStreamComponent reports UniqueId() == 0.
  auto* uninitialized_transferred =
      MakeGarbageCollected<TransferredMediaStreamComponent>(
          TransferredMediaStreamComponent::TransferredValues{.id = "tx"});
  ASSERT_EQ(0u, uninitialized_transferred->UniqueId());

  // Verify lookups on empty maps.
  EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(uninitialized_transferred));
  EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(uninitialized_transferred));
  EXPECT_EQ(nullptr,
            map_->GetLocalTrackAdapter(
                static_cast<webrtc::MediaStreamTrackInterface*>(nullptr)));
  EXPECT_EQ(nullptr,
            map_->GetRemoteTrackAdapter(
                static_cast<webrtc::MediaStreamTrackInterface*>(nullptr)));

  // Verify lookups on non-empty maps.
  MediaStreamComponent* local_track = CreateLocalTrack("live_local");
  auto local_ref = map_->GetOrCreateLocalTrackAdapter(local_track);
  scoped_refptr<MockWebRtcAudioTrack> remote_webrtc_track =
      MockWebRtcAudioTrack::Create("live_remote");
  auto remote_ref = GetOrCreateRemoteTrackAdapter(remote_webrtc_track.get());

  EXPECT_EQ(nullptr, map_->GetLocalTrackAdapter(uninitialized_transferred));
  EXPECT_EQ(nullptr, map_->GetRemoteTrackAdapter(uninitialized_transferred));
  EXPECT_EQ(nullptr,
            map_->GetLocalTrackAdapter(
                static_cast<webrtc::MediaStreamTrackInterface*>(nullptr)));
  EXPECT_EQ(nullptr,
            map_->GetRemoteTrackAdapter(
                static_cast<webrtc::MediaStreamTrackInterface*>(nullptr)));

  local_ref.reset();
  remote_ref.reset();
  RunMessageLoopsUntilIdle();
}

namespace {

// Continuously calls GetOrCreateLocalTrackAdapter() on the main thread and
// GetOrCreateRemoteTrackAdapter() on the signaling thread hoping to hit
// deadlocks if the operations were to synchronize with the other thread while
// holding the lock.
//
// Note that this deadlock has been notoriously difficult to reproduce. This
// test is added as an attempt to guard against this type of regression, but do
// not trust that if this test passes there is no risk of deadlock.
class WebRtcMediaStreamTrackAdapterMapStressTest
    : public WebRtcMediaStreamTrackAdapterMapTest {
 public:
  WebRtcMediaStreamTrackAdapterMapStressTest()
      : increased_run_timeout_(FROM_HERE, TestTimeouts::action_max_timeout()) {}

  void RunStressTest(size_t iterations) {
    base::RunLoop run_loop;
    remaining_iterations_ = iterations;
    PostSignalingThreadLoop();
    MainThreadLoop(&run_loop);
    run_loop.Run();
    // The run loop ensures all operations have began executing, but does not
    // guarantee that all of them are complete, i.e. that track adapters have
    // been fully initialized and subequently disposed. For that we need to run
    // until idle or else we may tear down the test prematurely.
    RunMessageLoopsUntilIdle();
  }

  void MainThreadLoop(base::RunLoop* run_loop) {
    for (size_t i = 0u; i < 5u; ++i) {
      map_->GetOrCreateLocalTrackAdapter(CreateLocalTrack("local_track_id"));
    }
    if (--remaining_iterations_ > 0) {
      PostSignalingThreadLoop();
      PostMainThreadLoop(run_loop);
    } else {
      // We are now done, but there may still be operations pending to execute
      // on signaling thread so we perform Quit() in a post to the signaling
      // thread. This ensures that Quit() is called after all operations have
      // began executing (but does not guarantee that all operations have
      // completed).
      PostCrossThreadTask(
          *signaling_thread(), FROM_HERE,
          CrossThreadBindOnce(&WebRtcMediaStreamTrackAdapterMapStressTest::
                                  QuitRunLoopOnSignalingThread,
                              CrossThreadUnretained(this),
                              CrossThreadUnretained(run_loop)));
    }
  }

  void PostMainThreadLoop(base::RunLoop* run_loop) {
    main_thread_->PostTask(
        FROM_HERE,
        blink::BindOnce(
            &WebRtcMediaStreamTrackAdapterMapStressTest::MainThreadLoop,
            blink::Unretained(this), blink::Unretained(run_loop)));
  }

  void SignalingThreadLoop() {
    std::vector<
        std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>>
        track_refs;
    for (size_t i = 0u; i < 5u; ++i) {
      track_refs.push_back(map_->GetOrCreateRemoteTrackAdapter(
          blink::MockWebRtcAudioTrack::Create("remote_track_id"),
          signaling_thread()));
    }
    PostCrossThreadTask(
        *main_thread_, FROM_HERE,
        CrossThreadBindOnce(&WebRtcMediaStreamTrackAdapterMapStressTest::
                                DestroyAdapterRefsOnMainThread,
                            CrossThreadUnretained(this),
                            std::move(track_refs)));
  }

  void PostSignalingThreadLoop() {
    PostCrossThreadTask(
        *signaling_thread(), FROM_HERE,
        CrossThreadBindOnce(
            &WebRtcMediaStreamTrackAdapterMapStressTest::SignalingThreadLoop,
            CrossThreadUnretained(this)));
  }

  void DestroyAdapterRefsOnMainThread(
      std::vector<
          std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>>
          track_refs) {}

  void QuitRunLoopOnSignalingThread(base::RunLoop* run_loop) {
    run_loop->Quit();
  }

 private:
  // TODO(https://crbug.com/1002761): Fix this test to run in < action_timeout()
  // on slower bots (e.g. Debug, ASAN, etc).
  const base::test::ScopedRunLoopTimeout increased_run_timeout_;

  size_t remaining_iterations_;
};

}  // namespace

TEST_F(WebRtcMediaStreamTrackAdapterMapStressTest, StressTest) {
  const size_t kNumStressTestIterations = 1000u;
  RunStressTest(kNumStressTestIterations);
}

}  // namespace blink
