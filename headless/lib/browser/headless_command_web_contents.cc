// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "headless/lib/browser/headless_command_web_contents.h"

#include "components/headless/command_handler/headless_command_handler.h"
#include "headless/public/headless_browser_context.h"
#include "headless/public/headless_web_contents.h"

namespace headless {

HeadlessWebContents* CreateCommandHandlerWebContents(
    HeadlessBrowserContext& browser_context) {
  HeadlessWebContents::CreateParams create_params(
      &browser_context, HeadlessCommandHandler::GetHandlerUrl());
  create_params.is_never_composited = true;
  return browser_context.CreateWebContents(create_params);
}

}  // namespace headless
