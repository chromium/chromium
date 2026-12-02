// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"

#include <utility>

namespace ttc {

TtcDebugPageHandler::TtcDebugPageHandler(
    TtcDebugToolsService& service,
    mojo::PendingRemote<ttc_debug::mojom::Page> page,
    mojo::PendingReceiver<ttc_debug::mojom::PageHandler> receiver)
    : service_(service.GetWeakPtr()),
      page_(std::move(page)),
      receiver_(this, std::move(receiver)) {}

TtcDebugPageHandler::~TtcDebugPageHandler() = default;

}  // namespace ttc
