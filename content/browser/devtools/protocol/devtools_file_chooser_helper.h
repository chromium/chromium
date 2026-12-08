// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_DEVTOOLS_FILE_CHOOSER_HELPER_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_DEVTOOLS_FILE_CHOOSER_HELPER_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"
#include "content/common/content_export.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "ui/shell_dialogs/select_file_dialog.h"

namespace content {
class FileSelectListener;
}  // namespace content

namespace content::protocol {

// Converts `utf8_path`, a path that a DevTools client wants a file dialog to
// select, to a `base::FilePath`, or returns the reason why it is not accepted.
//
// Code that consumes the selected paths may compare them component-wise (e.g.
// against a blocklist) without normalizing them first, for example when a path
// does not exist yet. The result is therefore spelled the way native file
// dialogs spell paths, and paths that cannot be spelled that way without
// touching the file system are not accepted:
// - The path must be absolute, without "." or ".." components and without
//   null characters.
// - Alternate separators are replaced with the preferred one, and repeated
//   separators are collapsed.
// - On Windows, components must not end with a dot or a space, and a colon is
//   only allowed in the drive letter.
// - On Windows, the path must not start with "\\?\" or "\\.\".
//
// Does not touch the file system.
CONTENT_EXPORT base::expected<base::FilePath, std::string>
ParseDevToolsFileChooserPath(std::string_view utf8_path);

// Validates `paths` against the filesystem for `type` on the thread pool (and
// expands Windows 8.3 short names) before invoking `callback` on the calling
// sequence with the validated paths, or `std::nullopt` if `paths` cannot be
// selected for `type`.
CONTENT_EXPORT void ValidateDevToolsFileChooserPaths(
    ui::SelectFileDialog::Type type,
    std::vector<base::FilePath> paths,
    base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>
        callback);

// Recursively enumerates regular files under `directory` on the thread pool
// for `<input type="file" webkitdirectory>` and invokes `callback` on the
// calling sequence with the enumerated file paths, or `std::nullopt` on error.
CONTENT_EXPORT void EnumerateDevToolsFileChooserDirectory(
    base::FilePath directory,
    base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>
        callback);

// Maps a Blink `FileChooserParams::Mode` to the corresponding
// `ui::SelectFileDialog::Type`.
CONTENT_EXPORT ui::SelectFileDialog::Type ToSelectFileDialogType(
    blink::mojom::FileChooserParams_Mode mode);

// Delivers a DevTools file chooser result to `listener`, canceling if `paths`
// is empty or absent, and enumerating `(*paths)[0]` asynchronously for
// `kUploadFolder`. `listener` must be non-null.
CONTENT_EXPORT void OnDevToolsFileChooserResultForListener(
    scoped_refptr<FileSelectListener> listener,
    blink::mojom::FileChooserParams_Mode mode,
    std::optional<std::vector<base::FilePath>> paths);

}  // namespace content::protocol

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_DEVTOOLS_FILE_CHOOSER_HELPER_H_
