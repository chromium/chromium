// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/video_texture_publisher/video_texture_publisher_config.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "components/video_texture_publisher/switches.h"

namespace video_texture_publisher {

namespace {

constexpr size_t kMaxSanitizedSenderNameLength = 64;

}  // namespace

// static
std::optional<VideoTexturePublisherConfig>
VideoTexturePublisherConfig::CreateFromCommandLine() {
  return CreateFromCommandLine(
      CHECK_DEREF(base::CommandLine::ForCurrentProcess()));
}

// static
std::optional<VideoTexturePublisherConfig>
VideoTexturePublisherConfig::CreateFromCommandLine(
    const base::CommandLine& command_line) {
  if (!command_line.HasSwitch(switches::kVideoTextureShareName)) {
    return std::nullopt;
  }

  const std::string raw_name =
      command_line.GetSwitchValueASCII(switches::kVideoTextureShareName);

  int target_fps = kDefaultTargetFps;
  if (command_line.HasSwitch(switches::kVideoTextureShareFps)) {
    int parsed_fps = 0;
    if (base::StringToInt(
            command_line.GetSwitchValueASCII(switches::kVideoTextureShareFps),
            &parsed_fps) &&
        parsed_fps > 0) {
      target_fps = parsed_fps;
    }
  }

  return Create(raw_name, target_fps);
}

// static
std::optional<VideoTexturePublisherConfig> VideoTexturePublisherConfig::Create(
    std::string_view raw_sender_name,
    int target_fps) {
  std::string sender_name = SanitizeSenderName(raw_sender_name);
  if (sender_name.empty()) {
    return std::nullopt;
  }

  const int resolved_fps = target_fps > 0 ? target_fps : kDefaultTargetFps;
  return VideoTexturePublisherConfig(
      std::move(sender_name),
      std::clamp(resolved_fps, kMinTargetFps, kMaxTargetFps));
}

// static
std::string VideoTexturePublisherConfig::SanitizeSenderName(
    std::string_view raw_name) {
  std::string sanitized;
  sanitized.reserve(std::min(raw_name.size(), kMaxSanitizedSenderNameLength));
  for (char c : raw_name) {
    if (sanitized.size() >= kMaxSanitizedSenderNameLength) {
      break;
    }
    if (base::IsAsciiAlphaNumeric(c) || c == '_' || c == '-') {
      sanitized.push_back(c);
    } else if (c == ' ') {
      sanitized.push_back('_');
    } else if (c == '.' && !sanitized.empty() && sanitized.back() != '.') {
      sanitized.push_back(c);
    }
  }
  return sanitized;
}

VideoTexturePublisherConfig::VideoTexturePublisherConfig(
    std::string sender_name,
    int target_fps)
    : sender_name_(std::move(sender_name)), target_fps_(target_fps) {}

VideoTexturePublisherConfig::VideoTexturePublisherConfig(
    const VideoTexturePublisherConfig&) = default;
VideoTexturePublisherConfig& VideoTexturePublisherConfig::operator=(
    const VideoTexturePublisherConfig&) = default;
VideoTexturePublisherConfig::VideoTexturePublisherConfig(
    VideoTexturePublisherConfig&&) = default;
VideoTexturePublisherConfig& VideoTexturePublisherConfig::operator=(
    VideoTexturePublisherConfig&&) = default;
VideoTexturePublisherConfig::~VideoTexturePublisherConfig() = default;

}  // namespace video_texture_publisher
