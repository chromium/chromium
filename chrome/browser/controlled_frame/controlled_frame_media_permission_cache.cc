// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/controlled_frame/controlled_frame_media_permission_cache.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/media/webrtc/media_stream_device_permissions.h"
#include "chrome/browser/profiles/profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/pref_names.h"
#include "url/gurl.h"

namespace controlled_frame {

ControlledFrameMediaPermissionCache::ControlledFrameMediaPermissionCache(
    Profile* profile)
    : profile_(profile),
      hcsm_(HostContentSettingsMapFactory::GetForProfile(profile)) {
  CHECK(profile_);
  CHECK(hcsm_);
  hcsm_observation_.Observe(hcsm_.get());
  // TODO(crbug.com/41014586): Remove once media capture enterprise policies
  // are managed by HostContentSettingsMap.
  pref_change_registrar_.Init(profile_->GetPrefs());
  auto mic_callback = base::BindRepeating(
      &ControlledFrameMediaPermissionCache::OnCapturePolicyPrefChanged,
      base::Unretained(this), ContentSettingsType::MEDIASTREAM_MIC);
  auto camera_callback = base::BindRepeating(
      &ControlledFrameMediaPermissionCache::OnCapturePolicyPrefChanged,
      base::Unretained(this), ContentSettingsType::MEDIASTREAM_CAMERA);
  pref_change_registrar_.Add(prefs::kAudioCaptureAllowed, mic_callback);
  pref_change_registrar_.Add(prefs::kAudioCaptureAllowedUrls, mic_callback);
  pref_change_registrar_.Add(prefs::kVideoCaptureAllowed, camera_callback);
  pref_change_registrar_.Add(prefs::kVideoCaptureAllowedUrls, camera_callback);
}

ControlledFrameMediaPermissionCache::~ControlledFrameMediaPermissionCache() =
    default;

void ControlledFrameMediaPermissionCache::Shutdown() {
  pref_change_registrar_.Reset();
  hcsm_observation_.Reset();
  hcsm_ = nullptr;
  profile_ = nullptr;
}

void ControlledFrameMediaPermissionCache::OnContentSettingChanged(
    const ContentSettingsPattern& primary_pattern,
    const ContentSettingsPattern& secondary_pattern,
    ContentSettingsTypeSet content_type_set) {
  // Only Camera and Microphone permissions are cached. Ignore unrelated
  // content settings, changes for other origins, and metadata-only updates
  // (such as `last_visited` or `last_used` timestamps) where the embedder
  // origin's setting remains allowed.
  const bool camera_changed =
      content_type_set.Contains(ContentSettingsType::MEDIASTREAM_CAMERA);
  const bool mic_changed =
      content_type_set.Contains(ContentSettingsType::MEDIASTREAM_MIC);
  if (!camera_changed && !mic_changed) {
    return;
  }

  for (auto it = requests_.begin(); it != requests_.end();) {
    const GURL embedder_url = it->first.GetURL();
    if (!primary_pattern.Matches(embedder_url) ||
        !secondary_pattern.Matches(embedder_url)) {
      ++it;
      continue;
    }

    const bool evict_camera =
        camera_changed &&
        !IsEmbedderMediaAllowed(embedder_url,
                                ContentSettingsType::MEDIASTREAM_CAMERA);
    const bool evict_mic =
        mic_changed && !IsEmbedderMediaAllowed(
                           embedder_url, ContentSettingsType::MEDIASTREAM_MIC);

    std::erase_if(it->second, [&](const GuestMediaGrant& grant) {
      return (evict_camera &&
              grant.second == ContentSettingsType::MEDIASTREAM_CAMERA) ||
             (evict_mic &&
              grant.second == ContentSettingsType::MEDIASTREAM_MIC);
    });
    if (it->second.empty()) {
      it = requests_.erase(it);
    } else {
      ++it;
    }
  }
}

void ControlledFrameMediaPermissionCache::AddPermission(
    const url::Origin& embedder_origin,
    const url::Origin& requesting_origin,
    ContentSettingsType type) {
  CHECK(type == ContentSettingsType::MEDIASTREAM_MIC ||
        type == ContentSettingsType::MEDIASTREAM_CAMERA);
  if (embedder_origin.opaque() || requesting_origin.opaque()) {
    return;
  }
  requests_[embedder_origin].emplace(requesting_origin, type);
}

void ControlledFrameMediaPermissionCache::RemovePermission(
    const url::Origin& embedder_origin,
    const url::Origin& requesting_origin,
    ContentSettingsType type) {
  CHECK(type == ContentSettingsType::MEDIASTREAM_MIC ||
        type == ContentSettingsType::MEDIASTREAM_CAMERA);
  auto it = requests_.find(embedder_origin);
  if (it == requests_.end()) {
    return;
  }
  it->second.erase(std::make_pair(requesting_origin, type));
  if (it->second.empty()) {
    requests_.erase(it);
  }
}

bool ControlledFrameMediaPermissionCache::HasPermission(
    const url::Origin& embedder_origin,
    const url::Origin& requesting_origin,
    ContentSettingsType type) const {
  CHECK(type == ContentSettingsType::MEDIASTREAM_MIC ||
        type == ContentSettingsType::MEDIASTREAM_CAMERA);
  auto it = requests_.find(embedder_origin);
  if (it == requests_.end()) {
    return false;
  }
  return it->second.contains(std::make_pair(requesting_origin, type));
}

bool ControlledFrameMediaPermissionCache::IsEmbedderMediaAllowed(
    const GURL& embedder_url,
    ContentSettingsType type) const {
  CHECK(type == ContentSettingsType::MEDIASTREAM_MIC ||
        type == ContentSettingsType::MEDIASTREAM_CAMERA);
  const char* policy_name = (type == ContentSettingsType::MEDIASTREAM_MIC)
                                ? prefs::kAudioCaptureAllowed
                                : prefs::kVideoCaptureAllowed;
  const char* urls_policy_name = (type == ContentSettingsType::MEDIASTREAM_MIC)
                                     ? prefs::kAudioCaptureAllowedUrls
                                     : prefs::kVideoCaptureAllowedUrls;
  // TODO(crbug.com/41014586): Remove this once media capture enterprise
  // policies are managed by HostContentSettingsMap.
  switch (
      GetDevicePolicy(profile_, embedder_url, policy_name, urls_policy_name)) {
    case ALWAYS_DENY:
      return false;
    case ALWAYS_ALLOW:
      return true;
    case POLICY_NOT_SET:
      break;
  }
  return hcsm_->GetContentSetting(embedder_url, embedder_url, type) ==
         CONTENT_SETTING_ALLOW;
}

void ControlledFrameMediaPermissionCache::OnCapturePolicyPrefChanged(
    ContentSettingsType type) {
  for (auto it = requests_.begin(); it != requests_.end();) {
    if (!IsEmbedderMediaAllowed(it->first.GetURL(), type)) {
      std::erase_if(it->second, [&](const GuestMediaGrant& grant) {
        return grant.second == type;
      });
    }
    if (it->second.empty()) {
      it = requests_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace controlled_frame
