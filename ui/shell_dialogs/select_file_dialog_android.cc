// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "select_file_dialog_android.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/notimplemented.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/base/select_file_dialog_jni_headers/SelectFileDialog_jni.h"

namespace ui {
namespace {

constexpr char kGetContent[] = "android.intent.action.GET_CONTENT";
constexpr char kOpenDocument[] = "android.intent.action.OPEN_DOCUMENT";
constexpr char kCreateDocument[] = "android.intent.action.CREATE_DOCUMENT";
constexpr char kOpenDocumentTree[] = "android.intent.action.OPEN_DOCUMENT_TREE";

std::string_view IntentActionFromType(SelectFileDialog::Type type,
                                      bool open_writable) {
  switch (type) {
    case SelectFileDialog::SELECT_NONE:
      return kGetContent;
    case SelectFileDialog::SELECT_OPEN_FILE:
    case SelectFileDialog::SELECT_OPEN_MULTI_FILE:
      return open_writable ? kOpenDocument : kGetContent;
    case SelectFileDialog::SELECT_SAVEAS_FILE:
      return kCreateDocument;
    case SelectFileDialog::SELECT_FOLDER:
    case SelectFileDialog::SELECT_UPLOAD_FOLDER:
    case SelectFileDialog::SELECT_EXISTING_FOLDER:
      return kOpenDocumentTree;
  }
}

}  // namespace

// static
SelectFileDialogImpl* SelectFileDialogImpl::Create(
    Listener* listener,
    std::unique_ptr<SelectFilePolicy> policy) {
  return new SelectFileDialogImpl(listener, std::move(policy));
}

void SelectFileDialogImpl::OnFileSelected(const std::string& filepath,
                                          std::string&& display_name) {
  if (!listener_)
    return;

  base::FilePath file_path(filepath);
  ui::SelectedFileInfo file_info(file_path);
  if (!display_name.empty()) {
    file_info.display_name = std::move(display_name);
  }

  listener_->FileSelected(file_info, 0);
}

void SelectFileDialogImpl::OnMultipleFilesSelected(
    const std::vector<std::string>& filepaths,
    std::vector<std::string>&& display_names) {
  if (!listener_)
    return;

  std::vector<ui::SelectedFileInfo> selected_files;

  CHECK(filepaths.size() == display_names.size(), base::NotFatalUntil::M163);
  for (size_t i = 0; i < filepaths.size(); ++i) {
    base::FilePath file_path(filepaths[i]);
    ui::SelectedFileInfo file_info(file_path);
    file_info.display_name = std::move(display_names[i]);

    selected_files.push_back(std::move(file_info));
  }

  listener_->MultiFilesSelected(selected_files);
}

void SelectFileDialogImpl::OnFileNotSelected() {
  if (listener_)
    listener_->FileSelectionCanceled();
}

bool SelectFileDialogImpl::IsRunning(gfx::NativeWindow) const {
  return listener_;
}

void SelectFileDialogImpl::ListenerDestroyed() {
  listener_ = nullptr;
}

void SelectFileDialogImpl::SetAcceptTypes(std::vector<std::u16string> types) {
  accept_types_ = std::move(types);
}

void SelectFileDialogImpl::SetUseMediaCapture(bool use_media_capture) {
  use_media_capture_ = use_media_capture;
}

void SelectFileDialogImpl::SetOpenWritable(bool open_writable) {
  open_writable_ = open_writable;
}

void SelectFileDialogImpl::SelectFileImpl(Type type,
                                          const std::u16string& title,
                                          const base::FilePath& default_path,
                                          const FileTypeInfo* file_types,
                                          int file_type_index,
                                          const std::string& default_extension,
                                          gfx::NativeWindow owning_window,
                                          const GURL* caller) {
  if (select_file_policy() &&
      !select_file_policy()->CanOpenSelectFileDialog()) {
    select_file_policy()->SelectFileDenied();
    if (listener_) {
      listener_->FileSelectionCanceled();
    }
    return;
  }

  if (!owning_window) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&SelectFileDialogImpl::OnFileNotSelected, this));
    return;
  }

  std::vector<std::u16string> accept_types = accept_types_;
  if (type == SelectFileDialog::SELECT_SAVEAS_FILE && accept_types.empty()) {
    auto add_extension = [&accept_types](std::string_view extension) {
      if (extension.empty() || extension == ".") {
        return;
      }
      std::string formatted = extension.starts_with('.')
                                  ? std::string(extension)
                                  : "." + std::string(extension);
      accept_types.push_back(base::UTF8ToUTF16(formatted));
    };

    if (file_types) {
      for (const auto& extension_group : file_types->extensions) {
        for (const auto& extension : extension_group) {
          add_extension(extension);
        }
      }
    }
    if (accept_types.empty() && !default_extension.empty()) {
      add_extension(default_extension);
    }
  }
  bool accept_multiple_files = SelectFileDialog::SELECT_OPEN_MULTI_FILE == type;

  base::FilePath default_directory;
  base::FilePath suggested_name;
  // If default_path ends with a separator, then suggested_name was empty.
  if (default_path.EndsWithSeparator()) {
    default_directory = default_path;
  } else {
    default_directory = default_path.DirName();
    suggested_name = default_path.BaseName();
  }
  if (!default_directory.IsContentUri()) {
    default_directory = base::FilePath();
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->selectFile(env, IntentActionFromType(type, open_writable_),
                           accept_types, use_media_capture_,
                           accept_multiple_files, default_directory.value(),
                           suggested_name.value(), owning_window);
}

SelectFileDialogImpl::~SelectFileDialogImpl() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->nativeDestroyed(env);
}

SelectFileDialogImpl::SelectFileDialogImpl(
    Listener* listener,
    std::unique_ptr<SelectFilePolicy> policy)
    : SelectFileDialog(listener, std::move(policy)) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_.Reset(SelectFileDialogJni::create(env, jni_zero::MakeRaw(this)));
}

bool SelectFileDialogImpl::HasMultipleFileTypeChoicesImpl() {
  NOTIMPLEMENTED();
  return false;
}

SelectFileDialog* CreateSelectFileDialog(
    SelectFileDialog::Listener* listener,
    std::unique_ptr<SelectFilePolicy> policy) {
  return SelectFileDialogImpl::Create(listener, std::move(policy));
}

}  // namespace ui

DEFINE_JNI(SelectFileDialog)
