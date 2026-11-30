// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/download_extension_actor_data.h"

#include <utility>

#include "base/memory/ptr_util.h"
#include "components/download/public/common/download_item.h"

namespace enterprise_connectors {

namespace {

const void* const kDownloadExtensionActorDataKey =
    &kDownloadExtensionActorDataKey;

}  // namespace

// static
void DownloadExtensionActorData::CreateAndAttachToItem(
    download::DownloadItem* item,
    extensions::ExtensionId actor_id) {
  item->SetUserData(
      kDownloadExtensionActorDataKey,
      base::WrapUnique(new DownloadExtensionActorData(std::move(actor_id))));
}

// static
std::optional<extensions::ExtensionId> DownloadExtensionActorData::Get(
    const download::DownloadItem* item) {
  if (!item) {
    return std::nullopt;
  }
  const auto* data = static_cast<const DownloadExtensionActorData*>(
      item->GetUserData(kDownloadExtensionActorDataKey));
  return data ? std::make_optional(data->actor_id_) : std::nullopt;
}

DownloadExtensionActorData::DownloadExtensionActorData(
    extensions::ExtensionId actor_id)
    : actor_id_(std::move(actor_id)) {}

}  // namespace enterprise_connectors
