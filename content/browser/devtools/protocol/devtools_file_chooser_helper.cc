// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/devtools_file_chooser_helper.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "content/public/browser/file_select_listener.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "ui/shell_dialogs/select_file_dialog.h"

#if BUILDFLAG(IS_POSIX)
#include <sys/stat.h>
#endif

#if BUILDFLAG(IS_WIN)
#include <stddef.h>

#include "base/strings/string_util.h"
#endif

namespace content::protocol {

namespace {

// Replaces alternate separators with the preferred one and collapses repeated
// separators.
base::FilePath NormalizeSeparators(const base::FilePath& path) {
  const base::FilePath::StringType normalized =
      path.NormalizePathSeparators().value();
  base::FilePath::StringType result;
  result.reserve(normalized.size());
  for (base::FilePath::CharType c : normalized) {
    if (c == base::FilePath::kSeparators[0] && !result.empty() &&
        result.back() == base::FilePath::kSeparators[0]) {
#if BUILDFLAG(IS_WIN)
      // Keep the leading "\\" of a UNC path.
      if (result.size() > 1) {
        continue;
      }
#else
      continue;
#endif
    }
    result.push_back(c);
  }
  return base::FilePath(result);
}

// Returns `path` with the 8.3 short names of its components replaced by their
// long names, as native file dialogs return long names. On Windows, fails
// closed with `std::nullopt` if `MakeLongFilePath()` fails, falling back to
// expanding `path.DirName()` only when `allow_nonexistent_leaf` is true (save
// dialogs). A no-op on other platforms. Touches the file system.
std::optional<base::FilePath> ExpandShortNames(const base::FilePath& path,
                                               bool allow_nonexistent_leaf) {
#if BUILDFLAG(IS_WIN)
  base::FilePath long_path = base::MakeLongFilePath(path);
  if (!long_path.empty()) {
    return long_path;
  }
  if (allow_nonexistent_leaf) {
    long_path = base::MakeLongFilePath(path.DirName());
    if (!long_path.empty()) {
      return long_path.Append(path.BaseName());
    }
  }
  return std::nullopt;
#else
  return path;
#endif
}

std::optional<std::vector<base::FilePath>> ValidatePathsForDialogType(
    ui::SelectFileDialog::Type type,
    std::vector<base::FilePath> paths) {
  if (paths.empty()) {
    return std::nullopt;
  }
  if (type != ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE &&
      paths.size() != 1) {
    return std::nullopt;
  }

  for (base::FilePath& path : paths) {
    switch (type) {
      case ui::SelectFileDialog::SELECT_FOLDER:
      case ui::SelectFileDialog::SELECT_UPLOAD_FOLDER:
      case ui::SelectFileDialog::SELECT_EXISTING_FOLDER: {
        std::optional<base::FilePath> expanded = ExpandShortNames(
            path.StripTrailingSeparators(), /*allow_nonexistent_leaf=*/false);
        if (!expanded || !base::DirectoryExists(*expanded)) {
          return std::nullopt;
        }
        path = std::move(*expanded);
        break;
      }
      case ui::SelectFileDialog::SELECT_OPEN_FILE:
      case ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE: {
        if (path.EndsWithSeparator()) {
          return std::nullopt;
        }
        std::optional<base::FilePath> expanded =
            ExpandShortNames(path, /*allow_nonexistent_leaf=*/false);
        if (!expanded || !base::PathExists(*expanded) ||
            base::DirectoryExists(*expanded)) {
          return std::nullopt;
        }
        path = std::move(*expanded);
        break;
      }
      case ui::SelectFileDialog::SELECT_SAVEAS_FILE: {
        if (path.EndsWithSeparator()) {
          return std::nullopt;
        }
        std::optional<base::FilePath> expanded =
            ExpandShortNames(path, /*allow_nonexistent_leaf=*/true);
        if (!expanded || base::DirectoryExists(*expanded) ||
            !base::DirectoryExists(expanded->DirName())) {
          return std::nullopt;
        }
        path = std::move(*expanded);
        break;
      }
      case ui::SelectFileDialog::SELECT_NONE:
        return std::nullopt;
    }
  }
  return paths;
}

std::vector<blink::mojom::FileChooserFileInfoPtr> ToNativeFileInfoList(
    const std::vector<base::FilePath>& paths) {
  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  files.reserve(paths.size());
  for (const base::FilePath& path : paths) {
    files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
        blink::mojom::NativeFileInfo::New(path,
                                          /*display_name=*/std::u16string(),
                                          std::vector<std::u16string>())));
  }
  return files;
}

void DeliverDevToolsFileChooserResult(
    scoped_refptr<FileSelectListener> listener,
    blink::mojom::FileChooserParams::Mode mode,
    base::FilePath base_dir,
    std::optional<std::vector<base::FilePath>> paths) {
  if (!paths) {
    listener->FileSelectionCanceled();
    return;
  }
  listener->FileSelected(ToNativeFileInfoList(*paths), base_dir, mode);
}

}  // namespace

base::expected<base::FilePath, std::string> ParseDevToolsFileChooserPath(
    std::string_view utf8_path) {
  if (std::ranges::contains(utf8_path, '\0')) {
    return base::unexpected("Paths must not contain null characters");
  }
  const base::FilePath path =
      NormalizeSeparators(base::FilePath::FromUTF8Unsafe(utf8_path));
  if (!path.IsAbsolute()) {
    return base::unexpected("Paths must be absolute");
  }
#if BUILDFLAG(IS_WIN)
  if (path.value().starts_with(L"\\\\?\\") ||
      path.value().starts_with(L"\\\\.\\")) {
    return base::unexpected("Paths must not start with '\\\\?\\' or '\\\\.\\'");
  }
#endif
  const std::vector<base::FilePath::StringType> components =
      path.GetComponents();
  if (path.ReferencesParent() ||
      std::ranges::contains(
          components,
          base::FilePath::StringViewType(base::FilePath::kCurrentDirectory))) {
    return base::unexpected("Paths must not contain '.' or '..' components");
  }
#if BUILDFLAG(IS_WIN)
  for (size_t i = 0; i < components.size(); ++i) {
    const base::FilePath::StringType& component = components[i];
    const bool is_drive_letter = i == 0 && component.size() == 2 &&
                                 base::IsAsciiAlpha(component[0]) &&
                                 component[1] == L':';
    if (is_drive_letter) {
      continue;
    }
    if (component.find(L':') != base::FilePath::StringType::npos) {
      return base::unexpected(
          "Paths must not contain ':' outside of the drive letter");
    }
    if (component.back() == L'.' || component.back() == L' ') {
      return base::unexpected(
          "Paths must not contain components that end with '.' or ' '");
    }
  }
#endif
  return path;
}

void ValidateDevToolsFileChooserPaths(
    ui::SelectFileDialog::Type type,
    std::vector<base::FilePath> paths,
    base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>
        callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&ValidatePathsForDialogType, type, std::move(paths)),
      std::move(callback));
}

void EnumerateDevToolsFileChooserDirectory(
    base::FilePath directory,
    base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>
        callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(
          [](base::FilePath dir) -> std::optional<std::vector<base::FilePath>> {
            std::vector<base::FilePath> paths;
            int file_type = base::FileEnumerator::FILES;
#if BUILDFLAG(IS_POSIX)
            file_type |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
            base::FileEnumerator enumerator(
                dir, /*recursive=*/true, file_type,
                base::FilePath::StringType(),
                base::FileEnumerator::FolderSearchPolicy::MATCH_ONLY,
                base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
            for (base::FilePath path = enumerator.Next(); !path.empty();
                 path = enumerator.Next()) {
#if BUILDFLAG(IS_POSIX)
              if (!S_ISREG(enumerator.GetInfo().stat().st_mode)) {
                continue;
              }
#elif BUILDFLAG(IS_WIN)
              if (base::IsLink(path)) {
                continue;
              }
#endif
              paths.push_back(std::move(path));
            }
            if (enumerator.GetError() != base::File::FILE_OK) {
              return std::nullopt;
            }
            return paths;
          },
          std::move(directory)),
      std::move(callback));
}

ui::SelectFileDialog::Type ToSelectFileDialogType(
    blink::mojom::FileChooserParams::Mode mode) {
  switch (mode) {
    case blink::mojom::FileChooserParams::Mode::kOpen:
      return ui::SelectFileDialog::SELECT_OPEN_FILE;
    case blink::mojom::FileChooserParams::Mode::kOpenMultiple:
      return ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE;
    case blink::mojom::FileChooserParams::Mode::kUploadFolder:
      return ui::SelectFileDialog::SELECT_UPLOAD_FOLDER;
    case blink::mojom::FileChooserParams::Mode::kOpenDirectory:
      return ui::SelectFileDialog::SELECT_FOLDER;
    case blink::mojom::FileChooserParams::Mode::kSave:
      return ui::SelectFileDialog::SELECT_SAVEAS_FILE;
  }
}

void OnDevToolsFileChooserResultForListener(
    scoped_refptr<FileSelectListener> listener,
    blink::mojom::FileChooserParams::Mode mode,
    std::optional<std::vector<base::FilePath>> paths) {
  if (!paths || paths->empty()) {
    listener->FileSelectionCanceled();
    return;
  }
  if (mode == blink::mojom::FileChooserParams::Mode::kUploadFolder) {
    base::FilePath base_dir = (*paths)[0];
    EnumerateDevToolsFileChooserDirectory(
        base_dir, base::BindOnce(&DeliverDevToolsFileChooserResult,
                                 std::move(listener), mode, base_dir));
    return;
  }
  DeliverDevToolsFileChooserResult(std::move(listener), mode, base::FilePath(),
                                   std::move(paths));
}

}  // namespace content::protocol
