// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_DBUS_FWUPD_FWUPD_UPDATE_H_
#define CHROMEOS_ASH_COMPONENTS_DBUS_FWUPD_FWUPD_UPDATE_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "base/files/file_path.h"

namespace ash {

// Structure to hold update details received from fwupd.
struct COMPONENT_EXPORT(ASH_DBUS_FWUPD) FwupdUpdate {
  FwupdUpdate();
  FwupdUpdate(std::string_view version,
              std::string_view description,
              int priority,
              const base::FilePath& filepath,
              std::string_view checksum);
  FwupdUpdate(FwupdUpdate&& other);
  FwupdUpdate& operator=(FwupdUpdate&& other);
  ~FwupdUpdate();

  std::string version;
  std::string description;
  int priority;
  base::FilePath filepath;
  std::string checksum;
};

using FwupdUpdateList = std::vector<FwupdUpdate>;

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_DBUS_FWUPD_FWUPD_UPDATE_H_
