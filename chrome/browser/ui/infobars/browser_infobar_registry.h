// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_INFOBARS_BROWSER_INFOBAR_REGISTRY_H_
#define CHROME_BROWSER_UI_INFOBARS_BROWSER_INFOBAR_REGISTRY_H_

#include "build/branding_buildflags.h"
#include "build/buildflag.h"

namespace infobars {

// Registers remaining infobars in PostBrowserStart(), after CreateProfile()
// and browser_creator_->Start() (including AddInfoBarsIfNecessary()).
void RegisterInfoBars();

// Registers infobars in PreProfileInit(). Any infobar that can be shown
// synchronously during profile creation or initial browser window startup
// must be registered here, before its first Show() or ShowGlobally() call.
void RegisterPreProfileInitInfoBars();

}  // namespace infobars

#endif  // CHROME_BROWSER_UI_INFOBARS_BROWSER_INFOBAR_REGISTRY_H_
