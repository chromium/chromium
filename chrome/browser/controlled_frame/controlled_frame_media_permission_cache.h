// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTROLLED_FRAME_CONTROLLED_FRAME_MEDIA_PERMISSION_CACHE_H_
#define CHROME_BROWSER_CONTROLLED_FRAME_CONTROLLED_FRAME_MEDIA_PERMISSION_CACHE_H_

#include <map>
#include <set>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/content_settings/core/browser/content_settings_observer.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "url/origin.h"

class GURL;
class HostContentSettingsMap;

class Profile;

namespace controlled_frame {

// Caches Controlled Frame media permission requests per profile, keyed by
// embedder origin, requesting guest origin, and media content settings type.
// Entries are evicted when the profile is destroyed or when the embedder
// origin's permission for that media type is no longer allowed (e.g. on
// revocation or Clear Browsing Data).
class ControlledFrameMediaPermissionCache : public KeyedService,
                                            public content_settings::Observer {
 public:
  explicit ControlledFrameMediaPermissionCache(Profile* profile);
  ~ControlledFrameMediaPermissionCache() override;

  ControlledFrameMediaPermissionCache(
      const ControlledFrameMediaPermissionCache&) = delete;
  ControlledFrameMediaPermissionCache& operator=(
      const ControlledFrameMediaPermissionCache&) = delete;

  // KeyedService:
  void Shutdown() override;

  // content_settings::Observer:
  void OnContentSettingChanged(
      const ContentSettingsPattern& primary_pattern,
      const ContentSettingsPattern& secondary_pattern,
      ContentSettingsTypeSet content_type_set) override;

  // Permission cache operations. `type` must be `MEDIASTREAM_MIC` or
  // `MEDIASTREAM_CAMERA`.
  void AddPermission(const url::Origin& embedder_origin,
                     const url::Origin& requesting_origin,
                     ContentSettingsType type);
  void RemovePermission(const url::Origin& embedder_origin,
                        const url::Origin& requesting_origin,
                        ContentSettingsType type);
  bool HasPermission(const url::Origin& embedder_origin,
                     const url::Origin& requesting_origin,
                     ContentSettingsType type) const;

 private:
  using GuestMediaGrant = std::pair<url::Origin, ContentSettingsType>;

  bool IsEmbedderMediaAllowed(const GURL& embedder_url,
                              ContentSettingsType type) const;
  void OnCapturePolicyPrefChanged(ContentSettingsType type);

  raw_ptr<Profile> profile_ = nullptr;
  raw_ptr<HostContentSettingsMap> hcsm_ = nullptr;
  std::map<url::Origin, std::set<GuestMediaGrant>> requests_;
  base::ScopedObservation<HostContentSettingsMap, content_settings::Observer>
      hcsm_observation_{this};
  PrefChangeRegistrar pref_change_registrar_;
};

}  // namespace controlled_frame

#endif  // CHROME_BROWSER_CONTROLLED_FRAME_CONTROLLED_FRAME_MEDIA_PERMISSION_CACHE_H_
