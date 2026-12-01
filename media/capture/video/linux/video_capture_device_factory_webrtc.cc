// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/capture/video/linux/video_capture_device_factory_webrtc.h"

#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "media/capture/capture_switches.h"
#include "media/capture/video/linux/video_capture_device_webrtc.h"
#include "third_party/webrtc/modules/video_capture/video_capture_factory.h"

namespace media {

struct {
  webrtc::VideoType video_type;
  VideoPixelFormat pixel_format;
} constexpr kSupportedFormats[] = {
    {webrtc::VideoType::kUnknown, PIXEL_FORMAT_UNKNOWN},
    {webrtc::VideoType::kI420, PIXEL_FORMAT_I420},
    {webrtc::VideoType::kRGB24, PIXEL_FORMAT_RGB24},
    {webrtc::VideoType::kARGB, PIXEL_FORMAT_ARGB},
    {webrtc::VideoType::kYUY2, PIXEL_FORMAT_YUY2},
    {webrtc::VideoType::kNV12, PIXEL_FORMAT_NV12},
    {webrtc::VideoType::kUYVY, PIXEL_FORMAT_UYVY},
    {webrtc::VideoType::kMJPEG, PIXEL_FORMAT_MJPEG},
    {webrtc::VideoType::kBGRA, PIXEL_FORMAT_BGRA},
    {webrtc::VideoType::kABGR, PIXEL_FORMAT_ABGR},
};

VideoCaptureDeviceFactoryWebRtc::VideoCaptureDeviceFactoryWebRtc() = default;

VideoCaptureDeviceFactoryWebRtc::~VideoCaptureDeviceFactoryWebRtc() = default;

VideoCaptureErrorOrDevice VideoCaptureDeviceFactoryWebRtc::CreateDevice(
    const VideoCaptureDeviceDescriptor& device_descriptor) {
  DCHECK(thread_checker_.CalledOnValidThread());
  // The options can be initializing again, e.g. after PipeWire restarted (see
  // GetDevicesInfo()), while the caller still uses an earlier device list.
  if (status_ != webrtc::VideoCaptureOptions::Status::SUCCESS || !options_) {
    return VideoCaptureErrorOrDevice(
        VideoCaptureError::kVideoCaptureSystemDeviceIdNotFound);
  }
  return VideoCaptureDeviceWebRtc::Create(options_.get(), device_descriptor);
}

void VideoCaptureDeviceFactoryWebRtc::FinishGetDevicesInfo() {
  std::vector<VideoCaptureDeviceInfo> devices_info;

  if (options_) {
    std::unique_ptr<webrtc::VideoCaptureModule::DeviceInfo> info(
        webrtc::VideoCaptureFactory::CreateDeviceInfo(options_.get()));

    if (info) {
      for (uint32_t i = 0; i < info->NumberOfDevices(); ++i) {
        char device_name[webrtc::kVideoCaptureDeviceNameLength] = {};
        char unique_name[webrtc::kVideoCaptureUniqueNameLength] = {};
        char product_id[webrtc::kVideoCaptureProductIdLength] = {};

        if (info->GetDeviceName(
                i, device_name, webrtc::kVideoCaptureDeviceNameLength,
                unique_name, webrtc::kVideoCaptureUniqueNameLength, product_id,
                webrtc::kVideoCaptureProductIdLength) < 0) {
          continue;
        }

        VLOG(1) << "Found Camera: " << device_name << " (" << product_id << ")";

        VideoFacingMode facing_mode = VideoFacingMode::MEDIA_VIDEO_FACING_NONE;
        VideoCaptureControlSupport control_support;
        VideoCaptureDeviceInfo device_info(VideoCaptureDeviceDescriptor(
            device_name, unique_name, product_id,
            VideoCaptureApi::WEBRTC_LINUX_PIPEWIRE_SINGLE_PLANE,
            control_support, VideoCaptureTransportType::OTHER_TRANSPORT,
            facing_mode));

        int num_capabilities = info->NumberOfCapabilities(unique_name);
        for (int j = 0; j < num_capabilities; ++j) {
          webrtc::VideoCaptureCapability capability;

          if (info->GetCapability(unique_name, j, capability) < 0) {
            continue;
          }
          if (capability.interlaced) {
            continue;
          }

          VideoCaptureFormat supported_format;
          supported_format.pixel_format =
              WebRtcVideoTypeToChromiumPixelFormat(capability.videoType);
          supported_format.frame_rate = capability.maxFPS;
          supported_format.frame_size.SetSize(capability.width,
                                              capability.height);
          device_info.supported_formats.push_back(supported_format);
          VLOG(2) << "Found Format: "
                  << VideoCaptureFormat::ToString(supported_format);
        }
        devices_info.push_back(device_info);
      }
    }
  }

  for (auto& callback : std::exchange(callbacks_, {})) {
    origin_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), devices_info));
  }
}

void VideoCaptureDeviceFactoryWebRtc::GetDevicesInfo(
    GetDevicesInfoCallback callback) {
  DCHECK(thread_checker_.CalledOnValidThread());
  origin_task_runner_ = base::SingleThreadTaskRunner::GetCurrentDefault();
  const bool init_in_flight = !callbacks_.empty();
  callbacks_.push_back(std::move(callback));
  if (init_in_flight) {
    return;
  }

  if (portal_retry_ == PortalRetry::kPending) {
    portal_retry_ = PortalRetry::kUsed;
    status_ = webrtc::VideoCaptureOptions::Status::UNINITIALIZED;
  }
  // A PipeWire session with the fd from the Camera portal cannot connect again
  // after PipeWire restarts. Open the portal again for a new fd, and try again
  // on the next calls while PipeWire cannot be reached yet.
  if ((status_ == webrtc::VideoCaptureOptions::Status::SUCCESS &&
       IsPipeWireConnectionLost()) ||
      (status_ == webrtc::VideoCaptureOptions::Status::ERROR &&
       reconnecting_)) {
    reconnecting_ = true;
    status_ = webrtc::VideoCaptureOptions::Status::UNINITIALIZED;
  }

  if (status_ != webrtc::VideoCaptureOptions::Status::UNINITIALIZED) {
    FinishGetDevicesInfo();
    return;
  }

  InitializeOptions();
}

void VideoCaptureDeviceFactoryWebRtc::InitializeOptions() {
  options_ = std::make_unique<webrtc::VideoCaptureOptions>();
  if (base::FeatureList::IsEnabled(features::kWebRtcPipeWireCamera)) {
    options_->set_allow_pipewire(true);
#if BUILDFLAG(USE_DBUS)
    OpenCameraPortal(
        base::BindOnce(&VideoCaptureDeviceFactoryWebRtc::OnCameraPortalResult,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
#endif
  }
  InitOptions(webrtc::kInvalidPipeWireFd);
}

void VideoCaptureDeviceFactoryWebRtc::InitOptions(int pipewire_fd) {
  options_->set_pipewire_fd(pipewire_fd);
  options_->Init(this);
}

bool VideoCaptureDeviceFactoryWebRtc::IsPipeWireConnectionLost() {
  return options_ && options_->pipewire_connection_lost();
}

#if BUILDFLAG(USE_DBUS)
void VideoCaptureDeviceFactoryWebRtc::OpenCameraPortal(
    dbus_xdg::CameraPortalCallback callback) {
  camera_portal_ = std::make_unique<dbus_xdg::CameraPortal>();
  camera_portal_->OpenPipeWireRemote(std::move(callback));
}

void VideoCaptureDeviceFactoryWebRtc::OnCameraPortalResult(
    dbus_xdg::CameraPortalResult result) {
  // The PipeWire fd stays valid without the D-Bus connection.
  camera_portal_.reset();

  if (result.has_value()) {
    InitOptions(result->release());
    return;
  }
  if (result.error() == dbus_xdg::CameraPortalError::kDenied) {
    // The denial may come from GNOME Shell refusing the dialog while no window
    // is focused, so allow one retry (see IsPortalRetryPending()).
    if (portal_retry_ == PortalRetry::kUnused) {
      portal_retry_ = PortalRetry::kPending;
    }
    OnInitialized(webrtc::VideoCaptureOptions::Status::DENIED);
    return;
  }
  // The dedicated connection couldn't be used (e.g. in Flatpak or Snap, or
  // without a matching .desktop file), so let WebRTC open the portal itself.
  InitOptions(webrtc::kInvalidPipeWireFd);
}
#endif  // BUILDFLAG(USE_DBUS)

void VideoCaptureDeviceFactoryWebRtc::OnInitialized(
    webrtc::VideoCaptureOptions::Status status) {
  if (status != webrtc::VideoCaptureOptions::Status::SUCCESS) {
    // WebRTC may call this from inside the PipeWire session that `options_`
    // owns, with the locks of the session held. Destroying the session there
    // would wait for those locks forever, so destroy it after this returns.
    origin_task_runner_->DeleteSoon(FROM_HERE, std::move(options_));
  }
  if (status != webrtc::VideoCaptureOptions::Status::ERROR) {
    reconnecting_ = false;
  }

  status_ = status;
  FinishGetDevicesInfo();
}

bool VideoCaptureDeviceFactoryWebRtc::IsAvailable() {
  // DENIED and ERROR mean that the Camera portal denied access, is missing or
  // failed. V4L2 may still be able to open the cameras then.
  return status_ == webrtc::VideoCaptureOptions::Status::UNINITIALIZED ||
         status_ == webrtc::VideoCaptureOptions::Status::SUCCESS;
}

webrtc::VideoType
VideoCaptureDeviceFactoryWebRtc::WebRtcVideoTypeFromChromiumPixelFormat(
    VideoPixelFormat pixel_format) {
  for (const auto& type_and_format : kSupportedFormats) {
    if (type_and_format.pixel_format == pixel_format) {
      return type_and_format.video_type;
    }
  }
  return webrtc::VideoType::kUnknown;
}

VideoPixelFormat
VideoCaptureDeviceFactoryWebRtc::WebRtcVideoTypeToChromiumPixelFormat(
    webrtc::VideoType video_type) {
  for (const auto& type_and_format : kSupportedFormats) {
    if (type_and_format.video_type == video_type) {
      return type_and_format.pixel_format;
    }
  }
  return PIXEL_FORMAT_UNKNOWN;
}

}  // namespace media
