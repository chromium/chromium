// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/shell_dialogs/select_file_dialog_factory.h"

#include "base/check.h"

namespace ui {
namespace {
SelectFileDialogFactory* g_default_factory = nullptr;
}  // namespace

SelectFileDialogFactory::~SelectFileDialogFactory() {
  if (g_default_factory == this) {
    g_default_factory = nullptr;
  }
}

void SelectFileDialogFactory::RegisterAsDefault() {
  CHECK(!g_default_factory);
  g_default_factory = this;
}

// static
SelectFileDialogFactory* SelectFileDialogFactory::GetDefault() {
  return g_default_factory;
}

}  // namespace ui
