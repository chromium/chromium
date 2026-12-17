// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Utilities for evaluating media permission requests (`web::Permission`)
// against profile-level parental controls and saved domain-level content
// settings. These helpers accept leaf model services directly so they can be
// shared between browser agents and mediators without passing `ProfileIOS`.
// Permission type conversions live in `permissions.h`, and origin-binding
// helpers for permission UI live in `permissions_origin_util.h`.

#ifndef IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_UTIL_H_
#define IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_UTIL_H_

#import <Foundation/Foundation.h>

#import <optional>

#import "ios/web/public/permissions/permissions.h"

class GURL;
class HostContentSettingsMap;

namespace signin {
class IdentityManager;
}  // namespace signin

// Returns `true` if a supervised user attempts to access the microphone or
// camera content setting when a parent has explicitly set site settings
// controls to block permissions. `permissions` contains `web::Permission`
// values. Returns `false` if `identity_manager` or `settings_map` is null.
bool IsMicOrCameraAccessSubjectToParentalControls(
    signin::IdentityManager* identity_manager,
    const HostContentSettingsMap* settings_map,
    NSArray<NSNumber*>* permissions);

// Determines the permission decision for `permissions` (`web::Permission`
// values) at `url` based on domain-level content settings in `settings_map`.
// Returns `std::nullopt` if `settings_map` is null, `url` is invalid, or the
// decision should fall back to a user prompt.
std::optional<web::PermissionDecision> DetermineDomainLevelDecision(
    const HostContentSettingsMap* settings_map,
    const GURL& url,
    NSArray<NSNumber*>* permissions);

#endif  // IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_UTIL_H_
