// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/read_anything/mock_read_anything_untrusted_page.h"

#include "chrome/common/read_anything/read_anything.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

MockReadAnythingUntrustedPage::MockReadAnythingUntrustedPage() = default;

MockReadAnythingUntrustedPage::~MockReadAnythingUntrustedPage() = default;

mojo::PendingRemote<read_anything::mojom::UntrustedPage>
MockReadAnythingUntrustedPage::BindAndGetRemote() {
  receiver_.reset();
  return receiver_.BindNewPipeAndPassRemote();
}
