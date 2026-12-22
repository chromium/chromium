// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/file_manager/profile_mount_registry.h"

#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"

namespace file_manager {

namespace {

bool IsManagedMountPath(const base::FilePath& path) {
  static constexpr base::FilePath::CharType kFuseRoot[] =
      FILE_PATH_LITERAL("/media/fuse");
  static constexpr base::FilePath::CharType kArchiveRoot[] =
      FILE_PATH_LITERAL("/media/archive");

  if (path.empty() || path.ReferencesParent()) {
    return false;
  }
  return base::FilePath(kFuseRoot).IsParent(path) ||
         base::FilePath(kArchiveRoot).IsParent(path);
}

}  // namespace

// static
ProfileMountRegistry& ProfileMountRegistry::GetInstance() {
  static base::NoDestructor<ProfileMountRegistry> instance;
  return *instance;
}

ProfileMountRegistry::ProfileMountRegistry() = default;

ProfileMountRegistry::~ProfileMountRegistry() = default;

void ProfileMountRegistry::SetAllowedMountPaths(
    const base::FilePath& profile_path,
    const std::vector<base::FilePath>& mount_paths) {
  const base::FilePath normalized_profile =
      profile_path.StripTrailingSeparators();
  if (normalized_profile.empty() || normalized_profile.ReferencesParent()) {
    return;
  }

  std::vector<base::FilePath> filtered;
  filtered.reserve(mount_paths.size());
  for (const base::FilePath& mount_path : mount_paths) {
    const base::FilePath normalized = mount_path.StripTrailingSeparators();
    if (IsManagedMountPath(normalized)) {
      filtered.push_back(normalized);
    }
  }

  base::AutoLock auto_lock(lock_);
  if (filtered.empty()) {
    allowed_mounts_by_profile_.erase(normalized_profile);
  } else {
    allowed_mounts_by_profile_[normalized_profile] = std::move(filtered);
  }
}

void ProfileMountRegistry::ClearAllowedMountPaths(
    const base::FilePath& profile_path) {
  const base::FilePath normalized_profile =
      profile_path.StripTrailingSeparators();
  if (normalized_profile.empty()) {
    return;
  }

  base::AutoLock auto_lock(lock_);
  allowed_mounts_by_profile_.erase(normalized_profile);
}

bool ProfileMountRegistry::IsMountPathAllowed(
    const base::FilePath& profile_path,
    const base::FilePath& path) const {
  if (profile_path.empty() || path.empty() || path.ReferencesParent()) {
    return false;
  }

  const base::FilePath normalized_profile =
      profile_path.StripTrailingSeparators();
  const base::FilePath normalized_path = path.StripTrailingSeparators();

  base::AutoLock auto_lock(lock_);
  const auto it = allowed_mounts_by_profile_.find(normalized_profile);
  if (it == allowed_mounts_by_profile_.end()) {
    return false;
  }

  for (const base::FilePath& mount_path : it->second) {
    if (mount_path == normalized_path || mount_path.IsParent(normalized_path)) {
      return true;
    }
  }
  return false;
}

}  // namespace file_manager
