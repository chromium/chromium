// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_AVAILABILITY_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_AVAILABILITY_H_

class Browser;
@class ComposeboxFocusParams;

/// Shows the composebox with `params`.
void ShowComposebox(Browser* browser, ComposeboxFocusParams* params);

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_AVAILABILITY_H_
