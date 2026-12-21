// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_TEST_FAKE_SAFARI_EXPORT_BACKEND_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_TEST_FAKE_SAFARI_EXPORT_BACKEND_H_

#include <optional>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/settings/safari_export_importer.h"
#include "components/user_data_importer/utility/safari_data_importer.h"

namespace user_data_importer {
class SafariDataImportClient;
}  // namespace user_data_importer

namespace settings {

// A `SafariExportImporter::Backend` which records what it is asked to do. The
// test reports the progress of the import to `Calls::client` itself.
class FakeSafariExportBackend : public SafariExportImporter::Backend {
 public:
  // What the fake backend was asked to do. Outlives the backend, so that tests
  // can inspect it after the importer is destroyed.
  struct Calls {
    Calls();
    Calls(const Calls&);
    Calls& operator=(const Calls&);
    ~Calls();

    // The client which the backend reports to. Null once the backend is
    // destroyed.
    raw_ptr<user_data_importer::SafariDataImportClient> client = nullptr;
    std::optional<base::FilePath> prepared_path;
    std::optional<SafariExportImporter::ImportSelection> completed_selection;
    bool cancelled = false;
  };

  // Returns a factory for a backend which records its calls in `calls`.
  // `calls` must be non-null and outlive the backend.
  static SafariExportImporter::BackendFactory MakeFactory(Calls* calls);

  // Records its calls in `calls`, which must be non-null and outlive this
  // object. `client` is only made available to the test, as `Calls::client`.
  FakeSafariExportBackend(Calls* calls,
                          user_data_importer::SafariDataImportClient* client);
  ~FakeSafariExportBackend() override;

  // SafariExportImporter::Backend:
  void PrepareImport(const base::FilePath& path) override;
  void CompleteImport(
      const SafariExportImporter::ImportSelection& selection) override;
  void CancelImport() override;

 private:
  const raw_ref<Calls> calls_;
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_TEST_FAKE_SAFARI_EXPORT_BACKEND_H_
