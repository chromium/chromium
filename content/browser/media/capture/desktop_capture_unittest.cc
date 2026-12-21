// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/desktop_capture.h"

#include <atomic>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/desktop_capture_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/libyuv/include/libyuv.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"

#if BUILDFLAG(IS_MAC)
#include "base/task/bind_post_task.h"
#include "base/test/scoped_feature_list.h"
#include "content/browser/media/capture/native_screen_capture_picker.h"
#include "content/browser/media/capture/native_screen_capture_picker_mac.h"
#include "content/browser/media/capture/screenshot_capture_request_impl.h"
#include "media/base/media_switches.h"
#endif

namespace content::desktop_capture {

class FakeDesktopCapturer : public webrtc::DesktopCapturer {
 public:
  FakeDesktopCapturer() = default;
  ~FakeDesktopCapturer() override {
    if (on_stopped_closure_) {
      std::move(on_stopped_closure_).Run();
    }
  }

  void Start(Callback* callback) override { callback_ = callback; }

  void set_on_stopped_closure(base::OnceClosure on_stopped_closure) {
    on_stopped_closure_ = std::move(on_stopped_closure);
  }

  void CaptureFrame() override {
    capture_frame_called_cnt_++;
    if (callback_ && should_succeed_) {
      auto frame = std::make_unique<webrtc::BasicDesktopFrame>(
          webrtc::DesktopSize(100, 100));
      // ARGBRect fills the frame with a solid ARGB color
      // (0xffff0000 = solid red).
      libyuv::ARGBRect(frame->data(), frame->stride(), 0, 0, 100, 100,
                       0xffff0000);
      callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                 std::move(frame));
    } else if (callback_) {
      callback_->OnCaptureResult(
          webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, nullptr);
    }
  }

  bool SelectSource(SourceId id) override {
    selected_id_ = id;
    return should_select_source_;
  }

  raw_ptr<Callback> callback_ = nullptr;
  SourceId selected_id_ = 0;
  bool should_select_source_ = true;
  bool should_succeed_ = true;
  int capture_frame_called_cnt_ = 0;
  base::OnceClosure on_stopped_closure_;
};

class DesktopCaptureTest : public testing::Test {
 protected:
  DesktopCaptureTest() = default;
  ~DesktopCaptureTest() override = default;

  base::test::TaskEnvironment task_environment_;
};

TEST_F(DesktopCaptureTest, CaptureSuccess) {
  auto fake_capturer = std::make_unique<FakeDesktopCapturer>();
  FakeDesktopCapturer* capturer_ptr = fake_capturer.get();
  ScopedDesktopCapturerForTesting scoped_capturer(std::move(fake_capturer));

  base::RunLoop run_loop;
  SkBitmap captured_bitmap;

  auto request =
      CaptureScreenshot(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, 123),
                        base::BindOnce(
                            [](base::OnceClosure quit_closure,
                               SkBitmap* out_bitmap, const SkBitmap& bitmap) {
                              *out_bitmap = bitmap;
                              std::move(quit_closure).Run();
                            },
                            run_loop.QuitClosure(), &captured_bitmap));

  ASSERT_TRUE(request);
  run_loop.Run();

  EXPECT_EQ(capturer_ptr->selected_id_, 123);
  EXPECT_EQ(capturer_ptr->capture_frame_called_cnt_, 1);
  EXPECT_FALSE(captured_bitmap.empty());
  EXPECT_EQ(captured_bitmap.width(), 100);
  EXPECT_EQ(captured_bitmap.height(), 100);
  EXPECT_EQ(captured_bitmap.getColor(0, 0), SK_ColorRED);
}

TEST_F(DesktopCaptureTest, CaptureFailure) {
  auto fake_capturer = std::make_unique<FakeDesktopCapturer>();
  fake_capturer->should_succeed_ = false;
  ScopedDesktopCapturerForTesting scoped_capturer(std::move(fake_capturer));

  base::RunLoop run_loop;
  SkBitmap captured_bitmap;

  auto request =
      CaptureScreenshot(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, 123),
                        base::BindOnce(
                            [](base::OnceClosure quit_closure,
                               SkBitmap* out_bitmap, const SkBitmap& bitmap) {
                              *out_bitmap = bitmap;
                              std::move(quit_closure).Run();
                            },
                            run_loop.QuitClosure(), &captured_bitmap));

  run_loop.Run();

  EXPECT_TRUE(captured_bitmap.empty());
}

TEST_F(DesktopCaptureTest, CancelBeforeCapture) {
  base::RunLoop run_loop;
  auto fake_capturer = std::make_unique<FakeDesktopCapturer>();
  fake_capturer->set_on_stopped_closure(run_loop.QuitClosure());
  ScopedDesktopCapturerForTesting scoped_capturer(std::move(fake_capturer));

  bool callback_run = false;
  auto request = CaptureScreenshot(
      DesktopMediaID(DesktopMediaID::TYPE_SCREEN, 123),
      base::BindOnce([](bool* callback_run,
                        const SkBitmap& bitmap) { *callback_run = true; },
                     &callback_run));

  // Destroy the request handle immediately.
  request.reset();

  run_loop.Run();

  // The callback should NOT have run because the request was cancelled.
  EXPECT_FALSE(callback_run);
}

TEST_F(DesktopCaptureTest, CapturerStartCaptureAndDestructionRunOnSameThread) {
  struct ThreadAffinityState
      : public base::RefCountedThreadSafe<ThreadAffinityState> {
    std::atomic<base::PlatformThreadId> start_thread_id{base::kInvalidThreadId};
    std::atomic<base::PlatformThreadId> capture_thread_id{
        base::kInvalidThreadId};
    std::atomic<base::PlatformThreadId> destroy_thread_id{
        base::kInvalidThreadId};

   private:
    friend class base::RefCountedThreadSafe<ThreadAffinityState>;
    ~ThreadAffinityState() = default;
  };

  class ThreadRecordingDesktopCapturer : public FakeDesktopCapturer {
   public:
    explicit ThreadRecordingDesktopCapturer(
        scoped_refptr<ThreadAffinityState> state)
        : state_(std::move(state)) {}
    ~ThreadRecordingDesktopCapturer() override {
      state_->destroy_thread_id.store(base::PlatformThread::CurrentId(),
                                      std::memory_order_release);
    }

    void Start(Callback* callback) override {
      state_->start_thread_id.store(base::PlatformThread::CurrentId(),
                                    std::memory_order_release);
      FakeDesktopCapturer::Start(callback);
    }

    void CaptureFrame() override {
      state_->capture_thread_id.store(base::PlatformThread::CurrentId(),
                                      std::memory_order_release);
      FakeDesktopCapturer::CaptureFrame();
    }

   private:
    scoped_refptr<ThreadAffinityState> state_;
  };

  auto state = base::MakeRefCounted<ThreadAffinityState>();
  base::RunLoop stop_run_loop;

  auto fake_capturer = std::make_unique<ThreadRecordingDesktopCapturer>(state);
  fake_capturer->set_on_stopped_closure(stop_run_loop.QuitClosure());
  ScopedDesktopCapturerForTesting scoped_capturer(std::move(fake_capturer));

  base::test::TestFuture<const SkBitmap&> future;
  auto request = CaptureScreenshot(
      DesktopMediaID(DesktopMediaID::TYPE_SCREEN, 123), future.GetCallback());
  ASSERT_TRUE(request);
  EXPECT_FALSE(future.Get().empty());

  request.reset();
  stop_run_loop.Run();

  const base::PlatformThreadId start_thread_id =
      state->start_thread_id.load(std::memory_order_acquire);
  EXPECT_NE(start_thread_id, base::kInvalidThreadId);
  EXPECT_NE(start_thread_id, base::PlatformThread::CurrentId());
  EXPECT_EQ(state->capture_thread_id.load(std::memory_order_acquire),
            start_thread_id);
  EXPECT_EQ(state->destroy_thread_id.load(std::memory_order_acquire),
            start_thread_id);
}

#if BUILDFLAG(IS_MAC)
class DesktopCaptureMacTest : public testing::Test {
 protected:
  DesktopCaptureMacTest() = default;
  ~DesktopCaptureMacTest() override = default;

  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(DesktopCaptureMacTest, CancelMacNativePickerBeforeCapture) {
  bool callback_run = false;
  DesktopMediaID mac_source(DesktopMediaID::TYPE_SCREEN, 123);
  mac_source.id_type = DesktopMediaID::IdType::kNativePickerSession;

  auto request = CaptureScreenshot(
      mac_source,
      base::BindOnce([](bool* callback_run,
                        const SkBitmap& bitmap) { *callback_run = true; },
                     &callback_run));

  // Destroy the request handle immediately to cancel the capture.
  request.reset();

  // The Mac backend posts a task to the UI thread, which then posts back
  // to the current thread. To ensure we wait for that full chain to execute
  // and be discarded, we queue a QuitClosure through the exact same sequence.
  base::RunLoop run_loop;
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                         run_loop.QuitClosure()));
  run_loop.Run();

  // The callback should NOT have run because the request was cancelled.
  EXPECT_FALSE(callback_run);
}
#endif  // BUILDFLAG(IS_MAC)

namespace {

constexpr DesktopMediaID::Id kSessionId = 7;
constexpr DesktopMediaID::Id kOtherSessionId = 8;
constexpr base::TimeDelta kIdleTimeout = base::Minutes(30);

// Returns the id of a screen that was picked through the native picker.
DesktopMediaID NativePickerScreen(DesktopMediaID::Id session_id) {
  DesktopMediaID media_id(DesktopMediaID::TYPE_SCREEN, session_id);
  media_id.id_type = DesktopMediaID::IdType::kNativePickerSession;
  return media_id;
}

}  // namespace

class RetainedNativeScreenCaptureSessionTest : public testing::Test {
 protected:
  // Takes a screenshot of `session` and waits for its result.
  static SkBitmap CaptureAndWait(RetainedNativeScreenCaptureSession& session) {
    base::test::TestFuture<const SkBitmap&> future;
    std::unique_ptr<ScreenshotCaptureRequest> request =
        session.CaptureScreenshot(future.GetCallback());
    EXPECT_TRUE(request);
    if (!request) {
      return SkBitmap();
    }
    return future.Get();
  }

  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(RetainedNativeScreenCaptureSessionTest, RetainReturnsNullByDefault) {
  EXPECT_FALSE(RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                                kIdleTimeout));
}

TEST_F(RetainedNativeScreenCaptureSessionTest,
       NonPositiveIdleTimeoutReturnsNull) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  const DesktopMediaID source = NativePickerScreen(kSessionId);

  EXPECT_FALSE(RetainNativeScreenCaptureSession(source, base::TimeDelta()));
  EXPECT_FALSE(RetainNativeScreenCaptureSession(source, -base::Seconds(1)));
  EXPECT_TRUE(factory.retain_calls().empty());
}

TEST_F(RetainedNativeScreenCaptureSessionTest, InfiniteIdleTimeoutReturnsNull) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  const DesktopMediaID source = NativePickerScreen(kSessionId);

  EXPECT_FALSE(
      RetainNativeScreenCaptureSession(source, base::TimeDelta::Max()));
  EXPECT_TRUE(factory.retain_calls().empty());
}

TEST_F(RetainedNativeScreenCaptureSessionTest, InvalidSourceReturnsNull) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;

  // Null DesktopMediaID.
  EXPECT_FALSE(
      RetainNativeScreenCaptureSession(DesktopMediaID(), kIdleTimeout));
  // Non-native-picker source (default kPlatformNative id_type).
  EXPECT_FALSE(RetainNativeScreenCaptureSession(
      DesktopMediaID(DesktopMediaID::TYPE_SCREEN, kSessionId), kIdleTimeout));
  // Native picker source with kNullId.
  EXPECT_FALSE(RetainNativeScreenCaptureSession(
      NativePickerScreen(DesktopMediaID::kNullId), kIdleTimeout));
  EXPECT_TRUE(factory.retain_calls().empty());
}

TEST_F(RetainedNativeScreenCaptureSessionTest, ScopedFactoryOverridesRetain) {
  const DesktopMediaID source = NativePickerScreen(kSessionId);
  {
    ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
    EXPECT_TRUE(RetainNativeScreenCaptureSession(source, kIdleTimeout));

    ASSERT_EQ(factory.retain_calls().size(), 1u);
    EXPECT_EQ(factory.retain_calls()[0].source, source);
    EXPECT_EQ(factory.retain_calls()[0].idle_timeout, kIdleTimeout);
  }

  // The override goes away with the scoped object.
  EXPECT_FALSE(RetainNativeScreenCaptureSession(source, kIdleTimeout));
}

TEST_F(RetainedNativeScreenCaptureSessionTest,
       FactoryCanMakeRetentionUnavailable) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  factory.set_retention_available(false);

  EXPECT_FALSE(RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                                kIdleTimeout));
  // The attempt is still recorded.
  EXPECT_EQ(factory.retain_calls().size(), 1u);
}

TEST_F(RetainedNativeScreenCaptureSessionTest, FactoryRecordsReleasedSessions) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                       kIdleTimeout);
  ASSERT_TRUE(session);
  EXPECT_THAT(factory.released_session_ids(), testing::IsEmpty());

  session.reset();
  EXPECT_THAT(factory.released_session_ids(), testing::ElementsAre(kSessionId));
}

TEST_F(RetainedNativeScreenCaptureSessionTest,
       FakeSessionCapturesBitmapByDefault) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                       kIdleTimeout);
  ASSERT_TRUE(session);

  EXPECT_FALSE(CaptureAndWait(*session).drawsNothing());
}

TEST_F(RetainedNativeScreenCaptureSessionTest,
       FakeSessionCapturesScriptedBitmap) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                       kIdleTimeout);
  ASSERT_TRUE(session);

  SkBitmap red_bitmap;
  red_bitmap.allocN32Pixels(4, 3);
  red_bitmap.eraseColor(SK_ColorRED);
  factory.SetCaptureResult(kSessionId, red_bitmap);
  const SkBitmap captured = CaptureAndWait(*session);
  EXPECT_EQ(captured.width(), 4);
  EXPECT_EQ(captured.height(), 3);
  EXPECT_EQ(captured.getColor(0, 0), SK_ColorRED);

  // An empty bitmap stands for a session that can no longer be captured.
  factory.SetCaptureResult(kSessionId, SkBitmap());
  EXPECT_TRUE(CaptureAndWait(*session).drawsNothing());
}

TEST_F(RetainedNativeScreenCaptureSessionTest, FakeSessionCanFailCaptureStart) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                       kIdleTimeout);
  ASSERT_TRUE(session);

  factory.SetCaptureStartFails(kSessionId, true);
  bool callback_run = false;
  EXPECT_FALSE(session->CaptureScreenshot(base::BindLambdaForTesting(
      [&](const SkBitmap&) { callback_run = true; })));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(callback_run);

  factory.SetCaptureStartFails(kSessionId, false);
  EXPECT_FALSE(CaptureAndWait(*session).drawsNothing());
}

TEST_F(RetainedNativeScreenCaptureSessionTest, DestroyingRequestDropsCallback) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                       kIdleTimeout);
  ASSERT_TRUE(session);

  bool callback_run = false;
  std::unique_ptr<ScreenshotCaptureRequest> request =
      session->CaptureScreenshot(base::BindLambdaForTesting(
          [&](const SkBitmap&) { callback_run = true; }));
  ASSERT_TRUE(request);
  request.reset();

  // The fake request posted its completion to this sequence when it was
  // created. Wait for a task posted after that one, by which point the
  // callback would have run if destroying the request had not dropped it.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(callback_run);
}

TEST_F(RetainedNativeScreenCaptureSessionTest, FakeSessionCanOutliveFactory) {
  std::unique_ptr<RetainedNativeScreenCaptureSession> session;
  {
    ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
    session = RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                               kIdleTimeout);
  }
  ASSERT_TRUE(session);

  // Without its factory, the session can no longer be captured.
  EXPECT_TRUE(CaptureAndWait(*session).drawsNothing());
}

TEST_F(RetainedNativeScreenCaptureSessionTest, RequestCanOutliveSession) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                       kIdleTimeout);
  ASSERT_TRUE(session);

  base::test::TestFuture<const SkBitmap&> future;
  std::unique_ptr<ScreenshotCaptureRequest> request =
      session->CaptureScreenshot(future.GetCallback());
  ASSERT_TRUE(request);

  // Destroying the session leaves the in-flight request valid.
  session.reset();
  EXPECT_FALSE(future.Get().drawsNothing());
}

TEST_F(RetainedNativeScreenCaptureSessionTest,
       DuplicateRetainReturnsNullWhileActive) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  const DesktopMediaID source = NativePickerScreen(kSessionId);

  std::unique_ptr<RetainedNativeScreenCaptureSession> session =
      RetainNativeScreenCaptureSession(source, kIdleTimeout);
  ASSERT_TRUE(session);

  // Retaining an already-retained source returns nullptr.
  EXPECT_FALSE(RetainNativeScreenCaptureSession(source, kIdleTimeout));
  EXPECT_EQ(factory.retain_calls().size(), 2u);

  // Once released, the session can be retained again.
  session.reset();
  EXPECT_THAT(factory.released_session_ids(), testing::ElementsAre(kSessionId));
  EXPECT_TRUE(RetainNativeScreenCaptureSession(source, kIdleTimeout));
}

TEST_F(RetainedNativeScreenCaptureSessionTest,
       MultipleSessionsAreIndependentAndOrdered) {
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
  const DesktopMediaID first_source = NativePickerScreen(kSessionId);
  const DesktopMediaID second_source = NativePickerScreen(kOtherSessionId);

  std::unique_ptr<RetainedNativeScreenCaptureSession> first_session =
      RetainNativeScreenCaptureSession(first_source, kIdleTimeout);
  std::unique_ptr<RetainedNativeScreenCaptureSession> second_session =
      RetainNativeScreenCaptureSession(second_source, kIdleTimeout);
  ASSERT_TRUE(first_session);
  ASSERT_TRUE(second_session);

  ASSERT_EQ(factory.retain_calls().size(), 2u);
  EXPECT_EQ(factory.retain_calls()[0].source, first_source);
  EXPECT_EQ(factory.retain_calls()[1].source, second_source);

  SkBitmap red_bitmap;
  red_bitmap.allocN32Pixels(4, 3);
  red_bitmap.eraseColor(SK_ColorRED);
  factory.SetCaptureResult(kSessionId, red_bitmap);
  factory.SetCaptureStartFails(kOtherSessionId, true);

  EXPECT_EQ(CaptureAndWait(*first_session).getColor(0, 0), SK_ColorRED);
  EXPECT_FALSE(second_session->CaptureScreenshot(base::DoNothing()));

  SkBitmap blue_bitmap;
  blue_bitmap.allocN32Pixels(2, 2);
  blue_bitmap.eraseColor(SK_ColorBLUE);
  factory.SetCaptureStartFails(kOtherSessionId, false);
  factory.SetCaptureResult(kOtherSessionId, blue_bitmap);

  EXPECT_EQ(CaptureAndWait(*first_session).getColor(0, 0), SK_ColorRED);
  EXPECT_EQ(CaptureAndWait(*second_session).getColor(0, 0), SK_ColorBLUE);

  second_session.reset();
  first_session.reset();
  EXPECT_THAT(factory.released_session_ids(),
              testing::ElementsAre(kOtherSessionId, kSessionId));
}

TEST(RetainedNativeScreenCaptureSessionShutdownTest,
     FactoryCanBeDestroyedAfterUiThreadShutdown) {
  auto task_environment = std::make_unique<content::BrowserTaskEnvironment>();
  {
    ScopedRetainedNativeScreenCaptureSessionFactoryForTesting factory;
    // Shut down `BrowserThread::UI` before `factory` is destroyed, mirroring
    // `RenderViewHostTestHarness::TearDown()`.
    task_environment.reset();
    EXPECT_FALSE(BrowserThread::IsThreadInitialized(BrowserThread::UI));
  }

  // Confirm the global testing callback was still cleared so a new factory can
  // be installed cleanly.
  task_environment = std::make_unique<content::BrowserTaskEnvironment>();
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting next_factory;
  EXPECT_TRUE(RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                               kIdleTimeout));
}

#if BUILDFLAG(IS_MAC)
class MacRetainedNativeScreenCaptureSessionFallbackTest : public testing::Test {
 protected:
  // Declared before `task_environment_` so feature overrides are installed
  // before background threads start and torn down after they stop.
  base::test::ScopedFeatureList feature_list_{
      media::kMacNativeScreenCapturePickerSessionCache};
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(MacRetainedNativeScreenCaptureSessionFallbackTest,
       ReturnsNullWithoutPickerInstance) {
  ScopedMacOSVersionOverrideForTesting macos_version(26'04'00);
  EXPECT_FALSE(RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                                kIdleTimeout));
}

TEST_F(MacRetainedNativeScreenCaptureSessionFallbackTest,
       ReturnsNullWhenSessionCannotBeRetained) {
  ScopedMacOSVersionOverrideForTesting macos_version(26'04'00);
  std::unique_ptr<NativeScreenCapturePicker> picker =
      CreateNativeScreenCapturePickerMac();
  if (!picker) {
    GTEST_SKIP() << "Native screen capture picker requires macOS 14.0+.";
  }

  // `kSessionId` was never picked in `picker`, so `RetainSessionForScreenshots`
  // rejects it and no handle is returned.
  EXPECT_FALSE(RetainNativeScreenCaptureSession(NativePickerScreen(kSessionId),
                                                kIdleTimeout));
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace content::desktop_capture
