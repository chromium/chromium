// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/services/app_service/public/cpp/app_service.h"

#include <utility>

#include "base/functional/callback_helpers.h"

namespace apps {

AppService::~AppService() = default;

void AppService::LaunchAppWithParams(AppLaunchParams&& params) {
  LaunchAppWithParams(std::move(params), base::DoNothing());
}

}  // namespace apps
