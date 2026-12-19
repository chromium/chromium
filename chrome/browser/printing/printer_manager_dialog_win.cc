// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/printing/printer_manager_dialog.h"

#include "chrome/browser/platform_util.h"
#include "url/gurl.h"

namespace printing {

void PrinterManagerDialog::ShowPrinterManagerDialog() {
  platform_util::OpenExternal(GURL("ms-settings:printers"));
}

}  // namespace printing
