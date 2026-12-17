// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef HEADLESS_LIB_BROWSER_HEADLESS_COMMAND_WEB_CONTENTS_H_
#define HEADLESS_LIB_BROWSER_HEADLESS_COMMAND_WEB_CONTENTS_H_

#include "headless/public/headless_export.h"

namespace headless {

class HeadlessBrowserContext;
class HeadlessWebContents;

// Creates a never-composited `HeadlessWebContents` navigated to the headless
// command handler URL. Leaving
// `content::WebContents::CreateParams::initially_hidden` `false` (i.e.
// `content::Visibility::VISIBLE`) avoids Blink background timer throttling
// (e.g. 1 Hz `setTimeout` clamping on `--timeout`) and keeps renderer-side
// process state at foreground priority, while `is_never_composited` avoids
// allocating GPU, compositor, accessibility, and platform window resources for
// a document that is never displayed.
HEADLESS_EXPORT HeadlessWebContents* CreateCommandHandlerWebContents(
    HeadlessBrowserContext& browser_context);

}  // namespace headless

#endif  // HEADLESS_LIB_BROWSER_HEADLESS_COMMAND_WEB_CONTENTS_H_
