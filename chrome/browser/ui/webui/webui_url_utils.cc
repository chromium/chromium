// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_url_utils.h"

#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/webui_config_map.h"
#include "url/gurl.h"

bool UsesTopChromeWebUIProcess(const GURL& url) {
  return content::WebUIConfigMap::GetInstance().GetProcessLockHost(url) ==
         chrome::kChromeUITopChromeDomain;
}
