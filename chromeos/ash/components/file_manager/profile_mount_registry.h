// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_FILE_MANAGER_PROFILE_MOUNT_REGISTRY_H_
#define CHROMEOS_ASH_COMPONENTS_FILE_MANAGER_PROFILE_MOUNT_REGISTRY_H_

#include <vector>

#include "base/component_export.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace file_manager {

// Thread-safe process-lifetime registry mapping each ChromeOS profile path to
// its mounted `/media/fuse` and `/media/archive` paths. Updated on the UI
// thread by `VolumeManager` and queried on worker threads by
// `ChromeNetworkDelegate`.
class COMPONENT_EXPORT(FILE_MANAGER) ProfileMountRegistry {
 public:
  static ProfileMountRegistry& GetInstance();

  ProfileMountRegistry(const ProfileMountRegistry&) = delete;
  ProfileMountRegistry& operator=(const ProfileMountRegistry&) = delete;

  // Replaces the registered mount paths for `profile_path`, retaining only
  // strict descendants of `/media/fuse` or `/media/archive`.
  void SetAllowedMountPaths(const base::FilePath& profile_path,
                            const std::vector<base::FilePath>& mount_paths);

  // Removes all registered mount paths for `profile_path`.
  void ClearAllowedMountPaths(const base::FilePath& profile_path);

  // Returns true if `path` matches or is inside a mount path registered for
  // `profile_path`.
  bool IsMountPathAllowed(const base::FilePath& profile_path,
                          const base::FilePath& path) const;

 private:
  friend class base::NoDestructor<ProfileMountRegistry>;
  ProfileMountRegistry();
  ~ProfileMountRegistry();

  mutable base::Lock lock_;
  base::flat_map<base::FilePath, std::vector<base::FilePath>>
      allowed_mounts_by_profile_ GUARDED_BY(lock_);
};

}  // namespace file_manager

#endif  // CHROMEOS_ASH_COMPONENTS_FILE_MANAGER_PROFILE_MOUNT_REGISTRY_H_
