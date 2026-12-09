// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor_linux.h"

#include <pulse/pulseaudio.h>

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/task_environment.h"
#include "base/thread_annotations.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Thread-safe fake PulseAudio state shared between the test main thread and
// the monitor's worker sequence. Mutable fields are guarded by `lock`, and the
// `Emit*` helpers invoke callbacks after releasing `lock`. `GlobalLock()`
// guards `CurrentInstance()` during `MainloopNew()`.
struct FakePulseState : public base::RefCountedThreadSafe<FakePulseState> {
  static base::Lock& GlobalLock() {
    static base::NoDestructor<base::Lock> lock;
    return *lock;
  }

  static FakePulseState*& CurrentInstance() {
    static FakePulseState* instance = nullptr;
    return instance;
  }

  static FakePulseState* FromMainloop(pa_threaded_mainloop* mainloop) {
    return reinterpret_cast<FakePulseState*>(mainloop);
  }

  static FakePulseState* FromContext(const pa_context* context) {
    return reinterpret_cast<FakePulseState*>(const_cast<pa_context*>(context));
  }

  static pa_threaded_mainloop* MainloopNew() {
    base::AutoLock auto_lock(GlobalLock());
    FakePulseState* state = CurrentInstance();
    CHECK(state);
    state->AddRef();
    return reinterpret_cast<pa_threaded_mainloop*>(state);
  }

  static void MainloopFree(pa_threaded_mainloop* mainloop) {
    FakePulseState* state = FromMainloop(mainloop);
    {
      base::AutoLock auto_lock(state->lock);
      ++state->mainloop_free_count;
    }
    state->Release();
  }

  static int MainloopStart(pa_threaded_mainloop* mainloop) {
    FakePulseState* state = FromMainloop(mainloop);
    base::AutoLock auto_lock(state->lock);
    ++state->mainloop_start_count;
    return state->mainloop_start_result;
  }

  static void MainloopStop(pa_threaded_mainloop* mainloop) {
    FakePulseState* state = FromMainloop(mainloop);
    base::AutoLock auto_lock(state->lock);
    ++state->mainloop_stop_count;
  }

  static void MainloopLock(pa_threaded_mainloop* mainloop) {
    FakePulseState* state = FromMainloop(mainloop);
    base::AutoLock auto_lock(state->lock);
    ++state->lock_count;
    state->locked = true;
  }

  static void MainloopUnlock(pa_threaded_mainloop* mainloop) {
    FakePulseState* state = FromMainloop(mainloop);
    base::AutoLock auto_lock(state->lock);
    ++state->unlock_count;
    state->locked = false;
  }

  static pa_mainloop_api* MainloopGetApi(pa_threaded_mainloop* mainloop) {
    return reinterpret_cast<pa_mainloop_api*>(mainloop);
  }

  static pa_context* ContextNew(pa_mainloop_api* api, const char* /*name*/) {
    auto* state = reinterpret_cast<FakePulseState*>(api);
    base::AutoLock auto_lock(state->lock);
    if (state->fail_context_new) {
      return nullptr;
    }
    return reinterpret_cast<pa_context*>(state);
  }

  static void ContextUnref(pa_context* context) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    ++state->context_unref_count;
  }

  static int ContextConnect(pa_context* context,
                            const char* /*server*/,
                            pa_context_flags_t flags,
                            const pa_spawn_api* /*api*/) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    state->connect_flags = flags;
    return state->context_connect_result;
  }

  static void ContextDisconnect(pa_context* context) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    ++state->context_disconnect_count;
    if (state->locked) {
      ++state->disconnect_while_locked_count;
    }
    state->sink_info_cb = nullptr;
    state->sink_info_userdata = nullptr;
  }

  static pa_context_state_t ContextGetState(const pa_context* context) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    return state->context_state;
  }

  static void ContextSetStateCallback(pa_context* context,
                                      pa_context_notify_cb_t cb,
                                      void* userdata) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    state->state_cb = cb;
    state->state_userdata = userdata;
  }

  static void ContextSetSubscribeCallback(pa_context* context,
                                          pa_context_subscribe_cb_t cb,
                                          void* userdata) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    state->subscribe_cb = cb;
    state->subscribe_userdata = userdata;
  }

  static pa_operation* ContextSubscribe(pa_context* context,
                                        pa_subscription_mask_t mask,
                                        pa_context_success_cb_t /*cb*/,
                                        void* /*userdata*/) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    state->subscribe_mask = mask;
    return reinterpret_cast<pa_operation*>(state);
  }

  static pa_operation* ContextGetSinkInfoByName(pa_context* context,
                                                const char* name,
                                                pa_sink_info_cb_t cb,
                                                void* userdata) {
    FakePulseState* state = FromContext(context);
    base::AutoLock auto_lock(state->lock);
    state->sink_queries.emplace_back(name);
    state->sink_info_cb = cb;
    state->sink_info_userdata = userdata;
    return reinterpret_cast<pa_operation*>(state);
  }

  static void OperationUnref(pa_operation* op) {
    auto* state = reinterpret_cast<FakePulseState*>(op);
    base::AutoLock auto_lock(state->lock);
    ++state->operation_unref_count;
  }

  static PulseApi MakeApi() {
    PulseApi api;
    api.threaded_mainloop_new = &MainloopNew;
    api.threaded_mainloop_free = &MainloopFree;
    api.threaded_mainloop_start = &MainloopStart;
    api.threaded_mainloop_stop = &MainloopStop;
    api.threaded_mainloop_lock = &MainloopLock;
    api.threaded_mainloop_unlock = &MainloopUnlock;
    api.threaded_mainloop_get_api = &MainloopGetApi;
    api.context_new = &ContextNew;
    api.context_unref = &ContextUnref;
    api.context_connect = &ContextConnect;
    api.context_disconnect = &ContextDisconnect;
    api.context_get_state = &ContextGetState;
    api.context_set_state_callback = &ContextSetStateCallback;
    api.context_set_subscribe_callback = &ContextSetSubscribeCallback;
    api.context_subscribe = &ContextSubscribe;
    api.context_get_sink_info_by_name = &ContextGetSinkInfoByName;
    api.operation_unref = &OperationUnref;
    return api;
  }

  void EmitContextState(pa_context_state_t new_state) {
    pa_context_notify_cb_t cb = nullptr;
    void* userdata = nullptr;
    {
      base::AutoLock auto_lock(lock);
      context_state = new_state;
      cb = state_cb;
      userdata = state_userdata;
    }
    ASSERT_TRUE(cb);
    cb(reinterpret_cast<pa_context*>(this), userdata);
  }

  void EmitSubscribeEvent(pa_subscription_event_type_t type) {
    pa_context_subscribe_cb_t cb = nullptr;
    void* userdata = nullptr;
    {
      base::AutoLock auto_lock(lock);
      cb = subscribe_cb;
      userdata = subscribe_userdata;
    }
    ASSERT_TRUE(cb);
    cb(reinterpret_cast<pa_context*>(this), type, /*index=*/0, userdata);
  }

  void EmitSinkInfo(const pa_sink_info* info, int eol) {
    pa_sink_info_cb_t cb = nullptr;
    void* userdata = nullptr;
    {
      base::AutoLock auto_lock(lock);
      cb = sink_info_cb;
      userdata = sink_info_userdata;
    }
    ASSERT_TRUE(cb);
    cb(reinterpret_cast<pa_context*>(this), info, eol, userdata);
  }

  mutable base::Lock lock;
  bool fail_context_new GUARDED_BY(lock) = false;
  int context_connect_result GUARDED_BY(lock) = 0;
  int mainloop_start_result GUARDED_BY(lock) = 0;

  pa_context_flags_t connect_flags GUARDED_BY(lock) = PA_CONTEXT_NOFLAGS;
  pa_context_state_t context_state GUARDED_BY(lock) = PA_CONTEXT_UNCONNECTED;
  pa_subscription_mask_t subscribe_mask GUARDED_BY(lock) =
      PA_SUBSCRIPTION_MASK_NULL;
  pa_context_notify_cb_t state_cb GUARDED_BY(lock) = nullptr;
  raw_ptr<void> state_userdata GUARDED_BY(lock) = nullptr;
  pa_context_subscribe_cb_t subscribe_cb GUARDED_BY(lock) = nullptr;
  raw_ptr<void> subscribe_userdata GUARDED_BY(lock) = nullptr;
  pa_sink_info_cb_t sink_info_cb GUARDED_BY(lock) = nullptr;
  raw_ptr<void> sink_info_userdata GUARDED_BY(lock) = nullptr;
  std::vector<std::string> sink_queries GUARDED_BY(lock);

  bool locked GUARDED_BY(lock) = false;
  int lock_count GUARDED_BY(lock) = 0;
  int unlock_count GUARDED_BY(lock) = 0;
  int mainloop_start_count GUARDED_BY(lock) = 0;
  int mainloop_stop_count GUARDED_BY(lock) = 0;
  int mainloop_free_count GUARDED_BY(lock) = 0;
  int context_disconnect_count GUARDED_BY(lock) = 0;
  int disconnect_while_locked_count GUARDED_BY(lock) = 0;
  int context_unref_count GUARDED_BY(lock) = 0;
  int operation_unref_count GUARDED_BY(lock) = 0;

 private:
  friend class base::RefCountedThreadSafe<FakePulseState>;
  ~FakePulseState() = default;
};

pa_sink_info MakeSinkInfo(int mute, std::initializer_list<pa_volume_t> values) {
  pa_sink_info info = {};
  info.mute = mute;
  info.volume.channels = static_cast<uint8_t>(values.size());
  base::span<pa_volume_t> channel_values(info.volume.values);
  size_t i = 0;
  for (pa_volume_t value : values) {
    channel_values[i++] = value;
  }
  return info;
}

class OutputVolumeMonitorLinuxTest : public testing::Test {
 protected:
  void SetUp() override {
    base::AutoLock auto_lock(FakePulseState::GlobalLock());
    FakePulseState::CurrentInstance() = state_.get();
  }

  void TearDown() override {
    base::AutoLock auto_lock(FakePulseState::GlobalLock());
    FakePulseState::CurrentInstance() = nullptr;
  }

  std::unique_ptr<OutputVolumeMonitor> CreateMonitor() {
    return CreateOutputVolumeMonitorLinuxForTesting(
        base::BindRepeating(&OutputVolumeMonitorLinuxTest::OnStateChanged,
                            base::Unretained(this)),
        FakePulseState::MakeApi());
  }

  void Flush() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void OnStateChanged(const OutputVolumeState& state) {
    events_.push_back(state);
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<FakePulseState> state_ = base::MakeRefCounted<FakePulseState>();
  std::vector<OutputVolumeState> events_;
};

TEST_F(OutputVolumeMonitorLinuxTest,
       UsesMaxChannelVolumeAndClampsAndRejectsInvalid) {
  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  state_->EmitContextState(PA_CONTEXT_READY);
  {
    base::AutoLock auto_lock(state_->lock);
    EXPECT_EQ(state_->connect_flags, PA_CONTEXT_NOAUTOSPAWN);
    EXPECT_EQ(state_->subscribe_mask,
              static_cast<pa_subscription_mask_t>(PA_SUBSCRIPTION_MASK_SINK |
                                                  PA_SUBSCRIPTION_MASK_SERVER));
    EXPECT_THAT(state_->sink_queries, ElementsAre("@DEFAULT_SINK@"));
  }

  // Unbalanced channels report the maximum channel volume, not the average.
  pa_sink_info unbalanced =
      MakeSinkInfo(/*mute=*/0, {PA_VOLUME_MUTED, PA_VOLUME_NORM / 2});
  state_->EmitSinkInfo(&unbalanced, /*eol=*/0);
  Flush();
  const OutputVolumeState half_volume{.muted = false, .level = 0.5f};
  EXPECT_EQ(monitor->GetState(), half_volume);

  // Over-amplified channel volume (> 100%) is clamped to 1.0.
  pa_sink_info amplified =
      MakeSinkInfo(/*mute=*/0, {PA_VOLUME_NORM / 4, PA_VOLUME_NORM * 3 / 2});
  state_->EmitSinkInfo(&amplified, /*eol=*/0);
  Flush();
  const OutputVolumeState full_volume{.muted = false, .level = 1.0f};
  EXPECT_EQ(monitor->GetState(), full_volume);

  // Any invalid channel produces an unknown volume level.
  pa_sink_info invalid_channel =
      MakeSinkInfo(/*mute=*/0, {PA_VOLUME_NORM, PA_VOLUME_INVALID});
  state_->EmitSinkInfo(&invalid_channel, /*eol=*/0);
  Flush();
  const OutputVolumeState unknown_unmuted{.muted = false,
                                          .level = std::nullopt};
  EXPECT_EQ(monitor->GetState(), unknown_unmuted);

  // Zero channels with mute active reports muted with unknown level.
  pa_sink_info zero_channels = MakeSinkInfo(/*mute=*/1, {});
  state_->EmitSinkInfo(&zero_channels, /*eol=*/0);
  Flush();
  const OutputVolumeState muted_unknown{.muted = true, .level = std::nullopt};
  EXPECT_EQ(monitor->GetState(), muted_unknown);

  EXPECT_THAT(events_, ElementsAre(half_volume, full_volume, unknown_unmuted,
                                   muted_unknown));
}

TEST_F(OutputVolumeMonitorLinuxTest,
       FiltersSubscribeEventsHandlesFailuresAndTearsDown) {
  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  state_->EmitContextState(PA_CONTEXT_READY);
  pa_sink_info initial_info =
      MakeSinkInfo(/*mute=*/0, {PA_VOLUME_NORM / 2, PA_VOLUME_NORM / 2});
  state_->EmitSinkInfo(&initial_info, /*eol=*/0);
  Flush();
  const OutputVolumeState initial{.muted = false, .level = 0.5f};
  EXPECT_EQ(monitor->GetState(), initial);

  // Non-sink/server subscription events do not re-query the default sink.
  state_->EmitSubscribeEvent(PA_SUBSCRIPTION_EVENT_CARD);
  {
    base::AutoLock auto_lock(state_->lock);
    EXPECT_EQ(state_->sink_queries.size(), 1u);
  }

  // Sink and server events trigger fresh default-sink queries.
  state_->EmitSubscribeEvent(PA_SUBSCRIPTION_EVENT_SINK);
  state_->EmitSubscribeEvent(PA_SUBSCRIPTION_EVENT_SERVER);
  {
    base::AutoLock auto_lock(state_->lock);
    EXPECT_EQ(state_->sink_queries.size(), 3u);
  }

  // Error callback (eol < 0) clears cached state without notifying.
  state_->EmitSinkInfo(nullptr, /*eol=*/-1);
  Flush();
  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_THAT(events_, ElementsAre(initial));

  // Restore state, then drop connection via PA_CONTEXT_FAILED.
  state_->EmitSinkInfo(&initial_info, /*eol=*/0);
  Flush();
  EXPECT_EQ(monitor->GetState(), initial);

  state_->EmitContextState(PA_CONTEXT_FAILED);
  Flush();
  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_THAT(events_, ElementsAre(initial, initial));

  // Destroying the monitor disconnects under the mainloop lock, stops, and
  // frees the mainloop.
  monitor.reset();
  Flush();
  {
    base::AutoLock auto_lock(state_->lock);
    EXPECT_EQ(state_->state_cb, nullptr);
    EXPECT_EQ(state_->subscribe_cb, nullptr);
    EXPECT_EQ(state_->lock_count, 1);
    EXPECT_EQ(state_->unlock_count, 1);
    EXPECT_EQ(state_->context_disconnect_count, 1);
    EXPECT_EQ(state_->disconnect_while_locked_count, 1);
    EXPECT_EQ(state_->context_unref_count, 1);
    EXPECT_EQ(state_->mainloop_stop_count, 1);
    EXPECT_EQ(state_->mainloop_free_count, 1);
  }
}

TEST_F(OutputVolumeMonitorLinuxTest, HandlesConnectAndStartFailuresCleanly) {
  {
    base::AutoLock auto_lock(state_->lock);
    state_->context_connect_result = -1;
  }

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_THAT(events_, IsEmpty());
  {
    base::AutoLock auto_lock(state_->lock);
    EXPECT_EQ(state_->context_disconnect_count, 1);
    EXPECT_EQ(state_->context_unref_count, 1);
    EXPECT_EQ(state_->lock_count, 0);
    EXPECT_EQ(state_->mainloop_stop_count, 0);
    EXPECT_EQ(state_->mainloop_free_count, 1);
  }

  monitor.reset();
  Flush();
  {
    base::AutoLock auto_lock(state_->lock);
    EXPECT_EQ(state_->mainloop_free_count, 1);
  }
}

}  // namespace
}  // namespace ttc
