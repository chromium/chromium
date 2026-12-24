// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/override_manifest_asset_manager_delegate.h"

#include <optional>
#include <string>
#include <utility>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/update_client/update_client_errors.h"

namespace optimization_guide {

OverrideManifestAssetManagerDelegate::OverrideManifestAssetManagerDelegate(
    const base::FilePath& override_path) {
  std::string content;
  if (!base::ReadFileToString(override_path, &content)) {
    LOG(ERROR) << "Failed to read override config file: " << override_path;
    return;
  }
  auto value = base::JSONReader::Read(content, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    LOG(ERROR) << "Failed to parse override config as JSON: " << override_path;
    return;
  }
  const base::DictValue& dict = value->GetDict();

  if (const std::string* path = dict.FindString("manifest_path")) {
    manifest_path_ = base::FilePath::FromUTF8Unsafe(*path);
  }

  const base::DictValue* components = dict.FindDict("components");
  if (!components) {
    return;
  }
  for (auto item : *components) {
    const base::DictValue* comp_dict = item.second.GetIfDict();
    if (!comp_dict) {
      continue;
    }
    for (auto version_item : *comp_dict) {
      const std::string* path_str = version_item.second.GetIfString();
      if (path_str) {
        std::string key = item.first + ":" + version_item.first;
        component_overrides_[key] = base::FilePath::FromUTF8Unsafe(*path_str);
      }
    }
  }
}

OverrideManifestAssetManagerDelegate::~OverrideManifestAssetManagerDelegate() =
    default;

base::CallbackListSubscription
OverrideManifestAssetManagerDelegate::ListenForManifestReady(
    ReadyCallback on_ready) {
  on_ready.Run(manifest_path_.empty() ? std::nullopt
                                      : std::make_optional(manifest_path_));
  return base::CallbackListSubscription();
}

void OverrideManifestAssetManagerDelegate::GetFreeDiskSpace(
    base::OnceCallback<void(std::optional<base::ByteSize>)> callback) const {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), base::GiB(100)));
}

void OverrideManifestAssetManagerDelegate::GetStagingFreeDiskSpace(
    base::OnceCallback<void(std::optional<base::ByteSize>)> callback) const {
  std::move(callback).Run(base::GiB(100));
}

void OverrideManifestAssetManagerDelegate::SetAssetManager(
    base::WeakPtr<AssetManager> manager) {
  asset_manager_ = std::move(manager);
}

void OverrideManifestAssetManagerDelegate::RegisterOnDemandComponent(
    const std::string& public_key_hex,
    const std::string& target_version,
    const std::string& component_name) {
  std::string key = public_key_hex + ":" + target_version;
  std::optional<base::FilePath> override_dir;
  if (auto it = component_overrides_.find(key);
      it != component_overrides_.end()) {
    override_dir = it->second;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<AssetManager> manager, std::string public_key_hex,
             std::string target_version,
             std::optional<base::FilePath> override_dir) {
            if (!manager) {
              return;
            }
            if (override_dir) {
              manager->OnAssetReady(
                  public_key_hex, base::Version(target_version), *override_dir);
            }
            if (manager) {
              manager->InstallerRegistered(public_key_hex, target_version);
            }
          },
          asset_manager_, public_key_hex, target_version,
          std::move(override_dir)));
}

void OverrideManifestAssetManagerDelegate::Uninstall(
    const std::string& public_key_hex) {
  if (asset_manager_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&AssetManager::OnAssetUninstalled,
                                  asset_manager_, public_key_hex,
                                  /*files_remaining=*/false));
  }
}

void OverrideManifestAssetManagerDelegate::RequestUpdate(
    const std::string& public_key_hex,
    bool is_background) {
  if (asset_manager_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&AssetManager::OnUpdateRequestComplete, asset_manager_,
                       public_key_hex, update_client::Error::NONE));
  }
}

void OverrideManifestAssetManagerDelegate::GetInstalledAssets(
    base::OnceCallback<void(std::vector<InstalledAsset>)> callback) const {
  std::move(callback).Run({});
}

}  // namespace optimization_guide
