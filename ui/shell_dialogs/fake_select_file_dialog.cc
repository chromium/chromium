// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/shell_dialogs/fake_select_file_dialog.h"

#include <string_view>

#include "base/memory/raw_ref.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"

namespace ui {

class FakeSelectFileDialog::ScopedFactory::FactoryImpl final
    : public SelectFileDialogFactory {
 public:
  explicit FactoryImpl(ScopedFactory& owner) : owner_(owner) {}

  SelectFileDialog* Create(SelectFileDialog::Listener* listener,
                           std::unique_ptr<SelectFilePolicy> policy) override {
    auto* dialog = new FakeSelectFileDialog(owner_->opened_callback_, listener,
                                            std::move(policy));
    owner_->last_dialog_ = dialog->GetWeakPtr();
    return dialog;
  }

 private:
  const raw_ref<ScopedFactory> owner_;
};

FakeSelectFileDialog::ScopedFactory::ScopedFactory()
    : registration_(std::make_unique<FactoryImpl>(*this)) {}
FakeSelectFileDialog::ScopedFactory::~ScopedFactory() = default;

FakeSelectFileDialog* FakeSelectFileDialog::ScopedFactory::GetLastDialog()
    const {
  return last_dialog_.get();
}

void FakeSelectFileDialog::ScopedFactory::SetOpenCallback(
    base::RepeatingClosure callback) {
  opened_callback_ = callback;
}

FakeSelectFileDialog::FakeSelectFileDialog(
    const base::RepeatingClosure& opened,
    Listener* listener,
    std::unique_ptr<ui::SelectFilePolicy> policy)
    : ui::SelectFileDialog(listener, std::move(policy)), opened_(opened) {}

FakeSelectFileDialog::~FakeSelectFileDialog() = default;

bool FakeSelectFileDialog::HasMultipleFileTypeChoicesImpl() {
  return true;
}

bool FakeSelectFileDialog::IsRunning(gfx::NativeWindow owning_window) const {
  return true;
}

void FakeSelectFileDialog::SelectFileImpl(
    Type type,
    const std::u16string& title,
    const base::FilePath& default_path,
    const FileTypeInfo* file_types,
    int file_type_index,
    const base::FilePath::StringType& default_extension,
    gfx::NativeWindow owning_window,
    const GURL* caller) {
  title_ = title;
  if (file_types)
    file_types_ = *file_types;
  default_extension_ = base::FilePath(default_extension).MaybeAsASCII();
  caller_ = caller;
  opened_.Run();
}

bool FakeSelectFileDialog::CallFileSelected(const base::FilePath& file_path,
                                            std::string_view filter_text) {
  if (!listener_) {
    return false;
  }
  for (size_t index = 0; index < file_types_.extensions.size(); ++index) {
    for (const base::FilePath::StringType& ext :
         file_types_.extensions[index]) {
      if (base::FilePath(ext).MaybeAsASCII() == filter_text) {
        // FileSelected accepts a 1-based index.
        listener_->FileSelected(SelectedFileInfo(file_path), index + 1);
        return true;
      }
    }
  }
  return false;
}

void FakeSelectFileDialog::CallMultiFilesSelected(
    const std::vector<base::FilePath>& files) {
  if (listener_) {
    listener_->MultiFilesSelected(FilePathListToSelectedFileInfoList(files));
  }
}

void FakeSelectFileDialog::CallFileSelectionCanceled() {
  if (listener_) {
    listener_->FileSelectionCanceled();
  }
}

void FakeSelectFileDialog::ListenerDestroyed() {
  listener_ = nullptr;
}

}  // namespace ui
