// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DOWNLOAD_SAVE_PACKAGE_FILE_PICKER_H_
#define CHROME_BROWSER_DOWNLOAD_SAVE_PACKAGE_FILE_PICKER_H_

#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "content/public/browser/download_manager_delegate.h"
#include "content/public/browser/save_page_type.h"
#include "content/public/common/child_process_id.h"
#include "ui/shell_dialogs/select_file_dialog_listener.h"

class DownloadPrefs;

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class SelectFileDialog;
}  // namespace ui

// Handles showing a dialog to the user to ask for the filename to save a page.
class SavePackageFilePicker : public ui::SelectFileDialogListener {
 public:
  SavePackageFilePicker(content::WebContents* web_contents,
                        const base::FilePath& suggested_path,
                        const base::FilePath::StringType& default_extension,
                        bool can_save_as_complete,
                        DownloadPrefs* download_prefs,
                        content::SavePackagePathPickedCallback callback);

  SavePackageFilePicker(const SavePackageFilePicker&) = delete;
  SavePackageFilePicker& operator=(const SavePackageFilePicker&) = delete;

  ~SavePackageFilePicker() override;

  // Used to disable prompting the user for a directory/filename of the saved
  // web page.  This is available for testing.
  static void SetShouldPromptUser(bool should_prompt);

 private:
  // ui::SelectFileDialogListener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override;
  void FileSelectionCanceled() override;

  bool ShouldSaveAsOnlyHTML(content::WebContents* web_contents) const;
  bool ShouldSaveAsMHTMLByDefault() const;

  // FileSelected() checks that the original renderer host still exists.
  const content::ChildProcessId render_process_id_;

  // Whether the web page can be saved as a complete HTML file.
  const bool can_save_as_complete_;

  // TODO(crbug.com/40280922): `download_prefs_` points to
  // `ChromeDownloadManagerDelegate::download_prefs_`.
  // `ChromeDownloadManagerDelegate` is destroyed on shutdown but dialogs are
  // not, causing this to dangle.
  raw_ptr<DownloadPrefs, DanglingUntriaged> download_prefs_;

  content::SavePackagePathPickedCallback callback_;

  std::vector<content::SavePageType> save_types_;

  // Prohibits the associated WebContents from entering fullscreen while the
  // native save file dialog is open.
  base::ScopedClosureRunner fullscreen_block_;

  // For managing select file dialogs.
  scoped_refptr<ui::SelectFileDialog> select_file_dialog_;
};

#endif  // CHROME_BROWSER_DOWNLOAD_SAVE_PACKAGE_FILE_PICKER_H_
