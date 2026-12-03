// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/file_system_access/features.h"

#include "base/feature_list.h"
#include "build/build_config.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"

namespace content::features {

// When enabled, `FileSystemAccessFileHandleImpl::AsBlob()` performs a sensitive
// entry access check unless the handle is exempt (e.g., OS-initiated
// single-file handles). When disabled, `AsBlob()` does not perform the
// blocklist check.
BASE_FEATURE(kFileSystemAccessAsBlobBlocklistCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, `DeserializeHandle()` runs the sensitive-entry blocklist check
// on the stored permission root and target path before minting a transfer
// token. Kill switch for crbug.com/584014474.
BASE_FEATURE(kFileSystemAccessDeserializeBlocklistCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// TODO(crbug.com/40896420): Remove this flag eventually.
// TODO(b/354661640): Temporarily disable this flag while investigating CrOS
// file saving issue.
//
// When enabled, GetFile() and GetEntries() on a directory handle perform the
// blocklist check.
BASE_FEATURE(kFileSystemAccessDirectoryIterationBlocklistCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, sites are limited in how much underlying operating resources
// they can access through the `FileSystemObserver` API. This limit is called
// the quota limit. Without this enabled, sites will be limited by the system
// limit.
BASE_FEATURE(kFileSystemAccessObserverQuotaLimit,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, check for hidden WebContents before showing chooser.
BASE_FEATURE(kFileSystemAccessCheckHidden, base::FEATURE_ENABLED_BY_DEFAULT);

// On Linux, the quota limit is found by:
// 1. Rounding down the system limit (read from
//    /proc/sys/fs/inotify/max_user_watches) to the nearest
//    `kFileSystemObserverQuotaLimitLinuxBucketSize`.
// 2. Taking that max of that result and
//    `kFileSystemObserverQuotaLimitLinuxMin`.
// 3. And setting quota limit to `kFileSystemObserverQuotaLimitLinuxPercent`% of
//    that result.
BASE_FEATURE_PARAM(size_t,
                   kFileSystemObserverQuotaLimitLinuxBucketSize,
                   &kFileSystemAccessObserverQuotaLimit,
                   "file_system_observer_quota_limit_linux_bucket_size",
                   100000);
BASE_FEATURE_PARAM(size_t,
                   kFileSystemObserverQuotaLimitLinuxMin,
                   &kFileSystemAccessObserverQuotaLimit,
                   "file_system_observer_quota_limit_linux_min",
                   8192);
BASE_FEATURE_PARAM(double,
                   kFileSystemObserverQuotaLimitLinuxPercent,
                   &kFileSystemAccessObserverQuotaLimit,
                   "file_system_observer_quota_limit_linux_percent",
                   0.8);

// On Mac, the quota limit is `kFileSystemObserverQuotaLimitMacPercent`% of the
// system limit (512) which is constant across all devices.
BASE_FEATURE_PARAM(double,
                   kFileSystemObserverQuotaLimitMacPercent,
                   &kFileSystemAccessObserverQuotaLimit,
                   "file_system_observer_quota_limit_mac_percent",
                   0.2  // About 100 FSEventStreamCreate calls.
);

// On Windows, the quota limit is a constant memory size.
BASE_FEATURE_PARAM(size_t,
                   kFileSystemObserverQuotaLimitWindows,
                   &kFileSystemAccessObserverQuotaLimit,
                   "file_system_observer_quota_limit_windows",
                   2 << 28  // 1/2GiB
);

// When enabled, remove(), removeEntry(), and move()/rename() source paths
// perform sensitive entry access checks for write operations.
BASE_FEATURE(kFileSystemAccessRemoveAndMoveSourceBlocklistCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, rename in the local file system requires write permission to
// its parent directory.
BASE_FEATURE(kFileSystemAccessRenameRequiresParentWritePermission,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether the rename permission check is restricted to the home
// directory.
BASE_FEATURE_PARAM(bool,
                   kOnlyInHomedir,
                   &kFileSystemAccessRenameRequiresParentWritePermission,
                   false);

// When enabled, CreateFileWriter() and GetFile()/GetDirectory() with
// create=true perform sensitive entry access checks for write operations.
BASE_FEATURE(kFileSystemAccessWriteBlocklistCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);
}  // namespace content::features
