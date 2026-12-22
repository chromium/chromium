// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/audio_capturing_callback.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "components/mirroring/mojom/session_observer.mojom.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mirroring {

TEST(AudioCapturingCallbackTest, DataCallbackCalled) {
  base::test::TaskEnvironment task_environment;

  bool data_callback_called = false;
  auto data_callback = base::BindRepeating(
      [](bool* called, std::unique_ptr<media::AudioBus> audio_bus,
         base::TimeTicks recorded_time) { *called = true; },
      &data_callback_called);

  mojo::Remote<mojom::SessionObserver> observer;

  AudioCapturingCallback callback(data_callback, base::DoNothing(), observer);

  auto audio_bus = media::AudioBus::Create(2, 480);
  base::TimeTicks now = base::TimeTicks::Now();

  media::AudioCapturerSource::CaptureCallback* capture_callback = &callback;
  capture_callback->Capture(audio_bus.get(), now, media::AudioGlitchInfo(),
                            1.0);

  EXPECT_TRUE(data_callback_called);
}

TEST(AudioCapturingCallbackTest, ErrorCallbackCalled) {
  base::test::TaskEnvironment task_environment;

  for (const auto expected_code :
       {media::AudioCapturerSource::ErrorCode::kUnknown,
        media::AudioCapturerSource::ErrorCode::kSystemPermissions}) {
    std::optional<media::AudioCapturerSource::ErrorCode> received_code;
    std::string received_message;
    auto error_callback = base::BindOnce(
        [](std::optional<media::AudioCapturerSource::ErrorCode>* out_code,
           std::string* out_message, media::AudioCapturerSource::ErrorCode code,
           std::string message) {
          *out_code = code;
          *out_message = std::move(message);
        },
        &received_code, &received_message);

    mojo::Remote<mojom::SessionObserver> observer;

    AudioCapturingCallback callback(base::DoNothing(),
                                    std::move(error_callback), observer);

    media::AudioCapturerSource::CaptureCallback* capture_callback = &callback;
    capture_callback->OnCaptureError(expected_code, "test error");

    EXPECT_EQ(received_code, expected_code);
    EXPECT_NE(received_message.find("test error"), std::string::npos);
  }
}

TEST(AudioCapturingCallbackTest, ErrorCallbackCalledOnlyOnce) {
  base::test::TaskEnvironment task_environment;

  int error_count = 0;
  mojo::Remote<mojom::SessionObserver> observer;
  AudioCapturingCallback callback(
      base::DoNothing(),
      base::BindLambdaForTesting([&](media::AudioCapturerSource::ErrorCode,
                                     std::string) { ++error_count; }),
      observer);

  media::AudioCapturerSource::CaptureCallback* capture_callback = &callback;
  capture_callback->OnCaptureError(
      media::AudioCapturerSource::ErrorCode::kUnknown, "first error");
  capture_callback->OnCaptureError(
      media::AudioCapturerSource::ErrorCode::kSocketError, "second error");

  EXPECT_EQ(error_count, 1);
}

// media::AudioInputDevice can report errors from its audio thread (e.g. a
// socket error) at the same time as from its main thread (e.g. an IPC error)
// when the stream is closed. Only one of them should run the error callback.
// Regression test for https://crbug.com/599331471.
TEST(AudioCapturingCallbackTest, ErrorCallbackCalledOnceWhenRacing) {
  base::test::TaskEnvironment task_environment;
  mojo::Remote<mojom::SessionObserver> observer;

  base::Thread audio_thread("AudioThread");
  ASSERT_TRUE(audio_thread.Start());

  constexpr int kIterations = 100;
  for (int i = 0; i < kIterations; ++i) {
    std::atomic<int> error_count = 0;
    AudioCapturingCallback callback(
        base::DoNothing(),
        base::BindLambdaForTesting([&](media::AudioCapturerSource::ErrorCode,
                                       std::string) { ++error_count; }),
        observer);
    media::AudioCapturerSource::CaptureCallback* capture_callback = &callback;

    base::WaitableEvent start_event;
    base::WaitableEvent done_event;
    audio_thread.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&] {
          start_event.Wait();
          capture_callback->OnCaptureError(
              media::AudioCapturerSource::ErrorCode::kSocketError,
              "Socket closed unexpectedly");
          done_event.Signal();
        }));

    start_event.Signal();
    capture_callback->OnCaptureError(
        media::AudioCapturerSource::ErrorCode::kUnknown,
        "IPC delegate state error.");
    done_event.Wait();

    EXPECT_EQ(error_count.load(), 1);
  }
}

}  // namespace mirroring
