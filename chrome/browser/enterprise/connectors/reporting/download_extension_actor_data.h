// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_DOWNLOAD_EXTENSION_ACTOR_DATA_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_DOWNLOAD_EXTENSION_ACTOR_DATA_H_

#include <optional>

#include "base/supports_user_data.h"
#include "extensions/common/extension_id.h"

namespace download {
class DownloadItem;
}  // namespace download

namespace enterprise_connectors {

// The extension that was acting on the tab when a download started, attached
// to the `DownloadItem` by `ExtensionActorTracker::TagDownload()`. It is not
// persisted, so a download restored after a restart has none.
class DownloadExtensionActorData : public base::SupportsUserData::Data {
 public:
  // Attaches `actor_id` to `item`, replacing any actor already attached.
  static void CreateAndAttachToItem(download::DownloadItem* item,
                                    extensions::ExtensionId actor_id);

  // Returns the actor attached to `item`, or nullopt if there is none (the
  // case for most downloads) or `item` is null.
  static std::optional<extensions::ExtensionId> Get(
      const download::DownloadItem* item);

  DownloadExtensionActorData(const DownloadExtensionActorData&) = delete;
  DownloadExtensionActorData& operator=(const DownloadExtensionActorData&) =
      delete;

 private:
  explicit DownloadExtensionActorData(extensions::ExtensionId actor_id);

  const extensions::ExtensionId actor_id_;
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_DOWNLOAD_EXTENSION_ACTOR_DATA_H_
