// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIDEO_TEXTURE_PUBLISHER_VIDEO_TEXTURE_PUBLISHER_CONFIG_H_
#define COMPONENTS_VIDEO_TEXTURE_PUBLISHER_VIDEO_TEXTURE_PUBLISHER_CONFIG_H_

#include <optional>
#include <string>
#include <string_view>

namespace base {
class CommandLine;
}  // namespace base

namespace video_texture_publisher {

// Validated configuration for `VideoTexturePublisher`, decoupled from
// `base::CommandLine` parsing so flag handling and sender-name sanitization
// can be tested independently.
class VideoTexturePublisherConfig {
 public:
  static constexpr int kDefaultTargetFps = 60;
  static constexpr int kMinTargetFps = 1;
  static constexpr int kMaxTargetFps = 240;

  // Parses `--video-texture-share-name` and `--video-texture-share-fps` from
  // the current process command line. Returns `std::nullopt` if the share name
  // switch is absent or sanitizes to an empty string.
  static std::optional<VideoTexturePublisherConfig> CreateFromCommandLine();

  // Parses `--video-texture-share-name` and `--video-texture-share-fps` from
  // `command_line`. Returns `std::nullopt` if the share name switch is absent
  // or sanitizes to an empty string.
  static std::optional<VideoTexturePublisherConfig> CreateFromCommandLine(
      const base::CommandLine& command_line);

  // Creates a validated config from explicit values. Returns `std::nullopt` if
  // `raw_sender_name` sanitizes to an empty string. Non-positive `target_fps`
  // defaults to `kDefaultTargetFps`; positive values are clamped to
  // `[kMinTargetFps, kMaxTargetFps]`.
  static std::optional<VideoTexturePublisherConfig> Create(
      std::string_view raw_sender_name,
      int target_fps = kDefaultTargetFps);

  // Sanitizes an untrusted sender name to a bounded identifier safe for OS
  // local IPC registries (Mach ports and Win32 named file mappings).
  static std::string SanitizeSenderName(std::string_view raw_name);

  VideoTexturePublisherConfig(const VideoTexturePublisherConfig&);
  VideoTexturePublisherConfig& operator=(const VideoTexturePublisherConfig&);
  VideoTexturePublisherConfig(VideoTexturePublisherConfig&&);
  VideoTexturePublisherConfig& operator=(VideoTexturePublisherConfig&&);
  ~VideoTexturePublisherConfig();

  const std::string& sender_name() const { return sender_name_; }
  int target_fps() const { return target_fps_; }

 private:
  VideoTexturePublisherConfig(std::string sender_name, int target_fps);

  std::string sender_name_;
  int target_fps_;
};

}  // namespace video_texture_publisher

#endif  // COMPONENTS_VIDEO_TEXTURE_PUBLISHER_VIDEO_TEXTURE_PUBLISHER_CONFIG_H_
