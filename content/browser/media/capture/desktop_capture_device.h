// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_CAPTURE_DESKTOP_CAPTURE_DEVICE_H_
#define CONTENT_BROWSER_MEDIA_CAPTURE_DESKTOP_CAPTURE_DEVICE_H_

#include <memory>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/common/content_export.h"
#include "content/public/browser/desktop_media_id.h"
#include "media/capture/video/video_capture_device.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/device/public/mojom/wake_lock.mojom-forward.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/java_handler_thread.h"
#else
#include "base/threading/thread.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_types.h"
#endif

namespace base {
class TickClock;
}  // namespace base

namespace gpu {
class SharedImageInterface;
}  // namespace gpu

namespace webrtc {
class DesktopCaptureOptions;
class DesktopCapturer;
}  // namespace webrtc

namespace content {

media::VideoPixelFormat CONTENT_EXPORT
FourCCToVideoPixelFormat(webrtc::FourCC fourcc);

// When enabled, desktop capture throttling budgets capture-thread CPU time
// (base::ThreadTicks) instead of wall-clock elapsed time, so blocking OS/GPU
// waits do not count against the 50% CPU limit.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kDesktopCaptureBudgetUseThreadTicks);

#if BUILDFLAG(IS_WIN)
// Kill switch. When enabled, non-WGC single-screen captures on Windows end if
// the display configuration changes after a screen is selected.
// TODO(crbug.com/575156805): Remove after this has shipped to Stable.
CONTENT_EXPORT BASE_DECLARE_FEATURE(kStopScreenCaptureOnDisplayChange);

// Returns true if Windows Graphics Capture (WGC) is enabled for screen capture.
bool CONTENT_EXPORT IsWgcEnabledForScreenCapture();
#endif

// DesktopCaptureDevice implements VideoCaptureDevice for screens and windows.
// It's essentially an adapter between webrtc::DesktopCapturer and
// VideoCaptureDevice, i.e. it employs the third-party WebRTC code to use native
// OS library to capture the screen.
//
// This class is used to perform desktop capture on Windows, Mac, and Linux but
// not on Chrome OS (which uses AuraWindowCaptureMachine instead).
class CONTENT_EXPORT DesktopCaptureDevice : public media::VideoCaptureDevice {
 public:
  // Creates capturer for the specified |source| and then creates
  // DesktopCaptureDevice for it. May return NULL in case of a failure (e.g. if
  // requested window was destroyed).
  static std::unique_ptr<media::VideoCaptureDevice> Create(
      const DesktopMediaID& source,
      Client* device_client);

  DesktopCaptureDevice(const DesktopCaptureDevice&) = delete;
  DesktopCaptureDevice& operator=(const DesktopCaptureDevice&) = delete;

  ~DesktopCaptureDevice() override;

  // VideoCaptureDevice interface.
  void AllocateAndStart(const media::VideoCaptureParams& params,
                        std::unique_ptr<Client> client) override;
  void StopAndDeAllocate() override;
  // If currently stopped, starts the refresh frame timer to guarantee a frame
  // representing the most up-to-date content will be sent to the consumer in
  // the near future. This refresh operation will be canceled if a default
  // capture event triggers a frame capture in the meantime, and will result in
  // a frame sent to the consumer with a delay of up to one second.
  void RequestRefreshFrame() override;

  void InvalidateBuffers() override;

 private:
  FRIEND_TEST_ALL_PREFIXES(DesktopCaptureDeviceTest,
                           RequestRefreshFrameBeforeStart);
  FRIEND_TEST_ALL_PREFIXES(DesktopCaptureDeviceTest,
                           RequestRefreshFrameAfterStop);
#if BUILDFLAG(IS_WIN)
  FRIEND_TEST_ALL_PREFIXES(DesktopCaptureDeviceOptionsTest,
                           StopOnDisplayChange);
#endif
  friend class DesktopCaptureDeviceTest;
  friend class DesktopCaptureDeviceTextureTest;
  friend class DesktopCaptureDeviceThrottledTest;
  friend class DesktopCaptureDeviceRequestRefreshFrameTest;
  class Core;

  using SharedImageInterfaceGetter =
      base::OnceCallback<scoped_refptr<gpu::SharedImageInterface>()>;
  using ThreadTicksCallback = base::RepeatingCallback<base::ThreadTicks()>;

  static webrtc::DesktopCaptureOptions CreateOptions(
      DesktopMediaID::Type source_type);

  DesktopCaptureDevice(
      std::unique_ptr<webrtc::DesktopCapturer> desktop_capturer,
      DesktopMediaID::Type type);

  // Useful to pass the TestMockTimeTaskRunner and the MockTickClock or any
  // other testing entities inheriting the common runner and tick interfaces.
  void SetMockTimeForTesting(
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const base::TickClock* tick_clock,
      ThreadTicksCallback thread_ticks_callback);

  void SetSharedImageInterfaceGetterForTesting(
      SharedImageInterfaceGetter getter);
  void SetWakeLockForTesting(
      mojo::PendingRemote<device::mojom::WakeLock> wake_lock);

#if BUILDFLAG(IS_WIN)
  void SetGpuLuidForTesting(CHROME_LUID luid);
#endif

  std::unique_ptr<Core> core_;

  // Ensure that the thread is the first object destroyed, as that will ensure
  // it is stopped. This helps to guarantee that the thread is stopped before
  // any of our objects (which it may be depending on), are destroyed. While the
  // thread *should* be stopped by consumers with StopAndDeAllocate, some edge
  // cases may mean that there is either not a chance for it to be called, or it
  // may have been called but not yet scheduled to run.
#if BUILDFLAG(IS_ANDROID)
  base::android::JavaHandlerThread thread_;
#else
  base::Thread thread_;
#endif
};

}  // namespace content

#endif  // CONTENT_BROWSER_MEDIA_CAPTURE_DESKTOP_CAPTURE_DEVICE_H_
