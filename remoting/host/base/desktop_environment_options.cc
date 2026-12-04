// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/base/desktop_environment_options.h"

#include <optional>
#include <string>
#include <utility>

#include "base/time/time.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_MAC)
#include "remoting/base/logging.h"
#endif  // BUILDFLAG(IS_MAC)

namespace remoting {

using DesktopCaptureOptions = webrtc::DesktopCaptureOptions;

// static
DesktopEnvironmentOptions DesktopEnvironmentOptions::CreateDefault() {
  DesktopEnvironmentOptions options;
  options.desktop_capture_options_ = DesktopCaptureOptions::CreateDefault();
  options.Initialize();
  return options;
}

DesktopEnvironmentOptions::DesktopEnvironmentOptions() {
  Initialize();
}

DesktopEnvironmentOptions::DesktopEnvironmentOptions(
    DesktopEnvironmentOptions&& other) = default;
DesktopEnvironmentOptions::DesktopEnvironmentOptions(
    const DesktopEnvironmentOptions& other) = default;
DesktopEnvironmentOptions::~DesktopEnvironmentOptions() = default;
DesktopEnvironmentOptions& DesktopEnvironmentOptions::operator=(
    DesktopEnvironmentOptions&& other) = default;
DesktopEnvironmentOptions& DesktopEnvironmentOptions::operator=(
    const DesktopEnvironmentOptions& other) = default;

void DesktopEnvironmentOptions::Initialize() {
  desktop_capture_options_.set_detect_updated_region(true);

  // Enable iosurface in the Mac capturer to work around a recent change to
  // the Mac screen-capturer - see http://crbug.com/1523038.
#if BUILDFLAG(IS_MAC)
  desktop_capture_options_.set_allow_iosurface(true);
#endif
}

const DesktopCaptureOptions*
DesktopEnvironmentOptions::desktop_capture_options() const {
  return &desktop_capture_options_;
}

DesktopCaptureOptions* DesktopEnvironmentOptions::desktop_capture_options() {
  return &desktop_capture_options_;
}

bool DesktopEnvironmentOptions::enable_curtaining() const {
  return enable_curtaining_;
}

void DesktopEnvironmentOptions::set_enable_curtaining(bool enabled) {
  enable_curtaining_ = enabled;
}

bool DesktopEnvironmentOptions::enable_privacy_overlay() const {
  return enable_privacy_overlay_;
}

void DesktopEnvironmentOptions::set_enable_privacy_overlay(bool enabled) {
  enable_privacy_overlay_ = enabled;
}

bool DesktopEnvironmentOptions::enable_user_interface() const {
  return enable_user_interface_;
}

void DesktopEnvironmentOptions::set_enable_user_interface(bool enabled) {
  enable_user_interface_ = enabled;
}

bool DesktopEnvironmentOptions::enable_notifications() const {
  return enable_notifications_;
}

void DesktopEnvironmentOptions::set_enable_notifications(bool enabled) {
  enable_notifications_ = enabled;
}

bool DesktopEnvironmentOptions::terminate_upon_input() const {
  return terminate_upon_input_;
}

void DesktopEnvironmentOptions::set_terminate_upon_input(bool enabled) {
  terminate_upon_input_ = enabled;
}

bool DesktopEnvironmentOptions::enable_remote_webauthn() const {
  return enable_remote_webauthn_;
}

void DesktopEnvironmentOptions::set_enable_remote_webauthn(bool enabled) {
  enable_remote_webauthn_ = enabled;
}

bool DesktopEnvironmentOptions::enable_security_key() const {
  return enable_security_key_;
}

void DesktopEnvironmentOptions::set_enable_security_key(bool enabled) {
  enable_security_key_ = enabled;
}

base::TimeDelta DesktopEnvironmentOptions::maximum_session_duration() const {
  return maximum_session_duration_;
}

void DesktopEnvironmentOptions::set_maximum_session_duration(
    base::TimeDelta duration) {
  maximum_session_duration_ = duration;
}

bool DesktopEnvironmentOptions::capture_video_on_dedicated_thread() const {
  // TODO(joedow): Determine whether we can migrate additional platforms to
  // using the DesktopCaptureWrapper instead of the DesktopCaptureProxy. Then
  // clean up DesktopCapturerProxy::Core::CreateCapturer().
#if BUILDFLAG(IS_LINUX)
  return capture_video_on_dedicated_thread_;
#else
  return false;
#endif
}

void DesktopEnvironmentOptions::set_capture_video_on_dedicated_thread(
    bool use_dedicated_thread) {
  capture_video_on_dedicated_thread_ = use_dedicated_thread;
}

AudioPlaybackMode DesktopEnvironmentOptions::audio_playback_mode() const {
  return audio_playback_mode_;
}

void DesktopEnvironmentOptions::set_audio_playback_mode(
    AudioPlaybackMode mode) {
  audio_playback_mode_ = mode;
}

void DesktopEnvironmentOptions::ApplySessionOptions(
    const SessionOptions& options) {
  // This field is for test purpose. Usually it should not be set to false.
  if (options.detect_updated_region.has_value()) {
    desktop_capture_options_.set_detect_updated_region(
        *options.detect_updated_region);
  }
  if (options.capture_video_on_dedicated_thread.has_value()) {
    set_capture_video_on_dedicated_thread(
        *options.capture_video_on_dedicated_thread);
  }
  if (options.enable_privacy_overlay.has_value()) {
    set_enable_privacy_overlay(*options.enable_privacy_overlay);
  }

#if BUILDFLAG(IS_MAC)
  if (options.enable_sck_capturer.has_value()) {
    desktop_capture_options_.set_allow_sck_capturer(
        *options.enable_sck_capturer);
  }
  if (enable_privacy_overlay() &&
      !desktop_capture_options_.allow_sck_capturer()) {
    if (options.enable_sck_capturer == false) {
      LOG(WARNING) << "Privacy overlay requested, but ScreenCaptureKit "
                      "capturer is explicitly disabled; disabling privacy "
                      "overlay.";
      set_enable_privacy_overlay(false);
    } else {
      HOST_LOG << "Implicitly enabling ScreenCaptureKit capturer because the "
                  "privacy overlay was requested.";
      desktop_capture_options_.set_allow_sck_capturer(true);
    }
  }
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
  if (options.allow_dxgi_capturer.has_value()) {
    desktop_capture_options_.set_allow_directx_capturer(
        *options.allow_dxgi_capturer);
  }
#endif  // IS_WIN

#if defined(WEBRTC_USE_PIPEWIRE)
  desktop_capture_options_.set_allow_pipewire(true);
  desktop_capture_options_.set_pipewire_use_damage_region(true);
#endif  // defined(WEBRTC_USE_PIPEWIRE)
}

void DesktopEnvironmentOptions::ApplySessionPolicies(
    const SessionPolicies& policies) {
  if (policies.curtain_required.has_value()) {
    set_enable_curtaining(*policies.curtain_required);
  }
  // `allow_webauthn_forwarding` should not override the existing value for
  // `enable_remote_webauthn` if it was not enabled for this connection mode.
  if (enable_remote_webauthn() &&
      policies.allow_webauthn_forwarding.has_value()) {
    set_enable_remote_webauthn(*policies.allow_webauthn_forwarding);
  }
  if (enable_security_key() &&
      policies.allow_security_key_forwarding.has_value()) {
    set_enable_security_key(*policies.allow_security_key_forwarding);
  }
  if (!policies.is_host_to_client_audio_allowed()) {
    set_audio_playback_mode(AudioPlaybackMode::kLocalOnly);
  }
}

}  // namespace remoting
