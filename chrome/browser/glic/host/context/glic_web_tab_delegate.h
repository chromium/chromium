// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_WEB_TAB_DELEGATE_H_
#define CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_WEB_TAB_DELEGATE_H_

#include <vector>

#include "components/tabs/public/tab_interface.h"

namespace glic {

// Narrow delegate allowing `GlicPinnedTabManagerImpl` to query Gemini Web tabs
// attached to its owning instance without pulling `service/glic_web_host.h`
// into `host/context/`.
class GlicWebTabDelegate {
 public:
  virtual ~GlicWebTabDelegate() = default;

  virtual bool HasAttachedWebTabs() const = 0;
  virtual std::vector<tabs::TabHandle> GetWebTabHandles() const = 0;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_WEB_TAB_DELEGATE_H_
