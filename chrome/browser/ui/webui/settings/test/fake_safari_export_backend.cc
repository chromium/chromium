// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/test/fake_safari_export_backend.h"

#include <memory>

#include "base/check_deref.h"
#include "base/functional/bind.h"

namespace settings {

FakeSafariExportBackend::Calls::Calls() = default;
FakeSafariExportBackend::Calls::Calls(const Calls&) = default;
FakeSafariExportBackend::Calls& FakeSafariExportBackend::Calls::operator=(
    const Calls&) = default;
FakeSafariExportBackend::Calls::~Calls() = default;

// static
SafariExportImporter::BackendFactory FakeSafariExportBackend::MakeFactory(
    Calls* calls) {
  return base::BindOnce(
      [](Calls* calls, user_data_importer::SafariDataImportClient* client)
          -> std::unique_ptr<SafariExportImporter::Backend> {
        return std::make_unique<FakeSafariExportBackend>(calls, client);
      },
      calls);
}

FakeSafariExportBackend::FakeSafariExportBackend(
    Calls* calls,
    user_data_importer::SafariDataImportClient* client)
    : calls_(CHECK_DEREF(calls)) {
  *calls_ = Calls();
  calls_->client = client;
}

FakeSafariExportBackend::~FakeSafariExportBackend() {
  calls_->client = nullptr;
}

void FakeSafariExportBackend::PrepareImport(const base::FilePath& path) {
  calls_->prepared_path = path;
}

void FakeSafariExportBackend::CompleteImport(
    const SafariExportImporter::ImportSelection& selection) {
  calls_->completed_selection = selection;
}

void FakeSafariExportBackend::CancelImport() {
  calls_->cancelled = true;
}

}  // namespace settings
