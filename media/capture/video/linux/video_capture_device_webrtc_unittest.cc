// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/capture/video/linux/video_capture_device_webrtc.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "media/capture/video/mock_video_capture_device_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

namespace {

using ::testing::_;

webrtc::VideoCaptureCapability TestCapability() {
  webrtc::VideoCaptureCapability capability;
  capability.width = 640;
  capability.height = 480;
  capability.maxFPS = 30;
  capability.videoType = webrtc::VideoType::kYUY2;
  return capability;
}

// Offers TestCapability() for any camera.
class FakeDeviceInfo : public webrtc::VideoCaptureModule::DeviceInfo {
 public:
  uint32_t NumberOfDevices() override { return 1; }
  int32_t GetDeviceName(uint32_t device_number,
                        char* device_name,
                        uint32_t device_name_length,
                        char* unique_id,
                        uint32_t unique_id_length,
                        char* product_id,
                        uint32_t product_id_length) override {
    return -1;
  }
  int32_t NumberOfCapabilities(const char* unique_id) override { return 1; }
  int32_t GetCapability(const char* unique_id,
                        uint32_t capability_number,
                        webrtc::VideoCaptureCapability& capability) override {
    capability = TestCapability();
    return 0;
  }
  int32_t GetOrientation(const char* unique_id,
                         webrtc::VideoRotation& orientation) override {
    orientation = webrtc::kVideoRotation_0;
    return 0;
  }
  int32_t GetBestMatchedCapability(
      const char* unique_id,
      const webrtc::VideoCaptureCapability& requested,
      webrtc::VideoCaptureCapability& resulting) override {
    resulting = TestCapability();
    return 0;
  }
  int32_t DisplayCaptureSettingsDialogBox(const char* unique_id,
                                          const char* dialog_title,
                                          void* parent_window,
                                          uint32_t position_x,
                                          uint32_t position_y) override {
    return -1;
  }
};

// Starts and stops without a camera and gives the test the raw frame sink
// that the device registers.
class FakeCaptureModule : public webrtc::VideoCaptureModule {
 public:
  webrtc::RawVideoSinkInterface* sink() const { return sink_; }

  // webrtc::RefCountInterface:
  void AddRef() const override { ++ref_count_; }
  webrtc::RefCountReleaseStatus Release() const override {
    if (--ref_count_ == 0) {
      delete this;
      return webrtc::RefCountReleaseStatus::kDroppedLastRef;
    }
    return webrtc::RefCountReleaseStatus::kOtherRefsRemained;
  }

  // webrtc::VideoCaptureModule:
  void RegisterCaptureDataCallback(
      webrtc::VideoSinkInterface<webrtc::VideoFrame>* sink) override {}
  void RegisterCaptureDataCallback(
      webrtc::RawVideoSinkInterface* sink) override {
    sink_ = sink;
  }
  void DeRegisterCaptureDataCallback() override { sink_ = nullptr; }
  int32_t StartCapture(
      const webrtc::VideoCaptureCapability& capability) override {
    return 0;
  }
  int32_t StopCapture() override { return 0; }
  const char* CurrentDeviceName() const override { return "camera"; }
  bool CaptureStarted() override { return true; }
  int32_t CaptureSettings(webrtc::VideoCaptureCapability& settings) override {
    settings = TestCapability();
    return 0;
  }
  int32_t SetCaptureRotation(webrtc::VideoRotation rotation) override {
    return 0;
  }
  bool SetApplyRotation(bool enable) override { return true; }
  bool GetApplyRotation() override { return false; }

 private:
  mutable int ref_count_ = 0;
  raw_ptr<webrtc::RawVideoSinkInterface> sink_ = nullptr;
};

// When the PipeWire stream ends on its own, e.g. because PipeWire restarted,
// the device reports an error, which ends the capture as for an unplugged
// camera.
TEST(VideoCaptureDeviceWebRtcTest, CaptureErrorIsReported) {
  FakeCaptureModule* module = new FakeCaptureModule();
  VideoCaptureDeviceWebRtc device(
      std::make_unique<FakeDeviceInfo>(),
      webrtc::scoped_refptr<webrtc::VideoCaptureModule>(module));
  ASSERT_TRUE(module->sink());

  auto client = std::make_unique<NiceMockVideoCaptureDeviceClient>();
  NiceMockVideoCaptureDeviceClient* client_ptr = client.get();
  EXPECT_CALL(*client_ptr, OnStarted());
  VideoCaptureParams params;
  params.requested_format =
      VideoCaptureFormat(gfx::Size(640, 480), 30.0f, PIXEL_FORMAT_YUY2);
  device.AllocateAndStart(params, std::move(client));

  EXPECT_CALL(*client_ptr,
              OnError(VideoCaptureError::kWebRtcCaptureStopped, _, _));
  module->sink()->OnCaptureError();

  device.StopAndDeAllocate();
}

}  // namespace

}  // namespace media
