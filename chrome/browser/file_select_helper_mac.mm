// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_select_helper.h"

#include <Cocoa/Cocoa.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>

#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/check_is_test.h"
#include "base/containers/flat_map.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/posix/eintr_wrapper.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/zlib/google/zip.h"
#include "ui/shell_dialogs/selected_file_info.h"

namespace {

std::string_view AsStringPiece(NSString* str) {
  const char* data = [str fileSystemRepresentation];
  return data ? std::string_view(data) : std::string_view();
}

// Given the |path| of a package, returns the destination that the package
// should be zipped to. Returns an empty path on any errors.
base::FilePath ZipDestination(const base::FilePath& path) {
  base::FilePath dest;

  if (!base::GetTempDir(&dest)) {
    // Couldn't get the temporary directory.
    return base::FilePath();
  }

  // TMPDIR/<bundleID>/zip_cache/<guid>

  NSString* bundleID = [[NSBundle mainBundle] bundleIdentifier];
  dest = dest.Append(AsStringPiece(bundleID));

  dest = dest.Append("zip_cache");

  NSString* guid = [[NSProcessInfo processInfo] globallyUniqueString];
  dest = dest.Append(AsStringPiece(guid));

  return dest;
}

struct DirCloser {
  void operator()(DIR* dir) const { closedir(dir); }
};
using ScopedDIR = std::unique_ptr<DIR, DirCloser>;

// A `zip::FileAccessor` that confines all filesystem reads strictly beneath a
// macOS package directory and prevents symlink/FIFO TOCTOU races during upload
// zipping (https://crbug.com/497842821, https://crbug.com/581354531).
//
// Security invariants:
// 1. The package root is opened once with O_DIRECTORY | O_NOFOLLOW into
//    `root_fd_`, and its canonical path `real_root_` is queried directly from
//    that descriptor via F_GETPATH (avoiding any root-swap TOCTOU).
// 2. Every file and directory open is performed relative to `root_fd_` with
//    O_NOFOLLOW_ANY and O_NONBLOCK (preventing a FIFO from stalling the zip
//    thread), followed by fstat type verification.
// 3. Special files (FIFOs, sockets, device nodes) and symlinks pointing outside
//    the package (or broken symlinks) are skipped during `List()`.
// 4. Valid internal symlinks (needed so macOS app/framework bundles remain
//    functional) have their canonical package-relative target resolved once in
//    `List()` and recorded in `symlink_targets_`. `Open()` and `GetInfo()`
//    never follow symlinks: they open either the direct relative path (for
//    regular entries) or the pre-resolved canonical target (for internal
//    symlinks) with O_NOFOLLOW_ANY.
// 5. If any validated file or directory is replaced by a symlink, FIFO, or
//    incompatible file type before `Open()` / `GetInfo()`, access fails closed
//    and aborts archive creation.
class PackageFileAccessor : public zip::FileAccessor {
 public:
  static std::unique_ptr<PackageFileAccessor> Create(
      const base::FilePath& package) {
    // Strip trailing separators before open(O_NOFOLLOW): on POSIX/macOS, a
    // trailing slash forces symlink resolution even when O_NOFOLLOW is set.
    const base::FilePath clean_package = package.StripTrailingSeparators();
    const base::FilePath package_name = clean_package.BaseName();
    if (clean_package.empty() || package_name.empty() ||
        package_name.IsAbsolute() ||
        package_name.value() == base::FilePath::kCurrentDirectory ||
        package_name.value() == base::FilePath::kParentDirectory) {
      return nullptr;
    }

    // Reject packages where the root itself is a symbolic link.
    // When a user selects a file or package through the standard file picker
    // (NSOpenPanel), AppKit's `resolvesAliases` property is enabled by default,
    // resolving both Finder aliases and symlinks to their target directory
    // before reaching this code. Therefore, legitimate user selections through
    // the dialog already have their targets resolved. A raw symlink only
    // arrives here if the selection bypassed NSOpenPanel (such as via
    // drag-and-drop onto an <input type="file">). Following a root symlink in
    // that case is dangerous (e.g. a dropped "Fake.app -> /Users/victim" would
    // cause the entire target directory to be considered part of the package
    // and zipped).
    //
    // Note: O_NOFOLLOW checks only the final component (`clean_package`), so
    // symlinked system ancestors (such as /var -> /private/var) still work.
    base::ScopedFD root_fd(
        HANDLE_EINTR(open(clean_package.value().c_str(),
                          O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)));
    if (!root_fd.is_valid()) {
      return nullptr;
    }

    // Query the canonical path of the already-opened directory vnode via
    // F_GETPATH rather than calling realpath() on `package` separately. This
    // avoids a TOCTOU between opening `root_fd` and learning its canonical
    // path, and produces the same canonical form as realpath(3) (resolving
    // /var -> /private/var while preserving APFS firmlinks like /Users/...).
    std::array<char, PATH_MAX> real_root_buf{};
    if (fcntl(root_fd.get(), F_GETPATH, real_root_buf.data()) != 0) {
      return nullptr;
    }
    real_root_buf.back() = '\0';
    const base::FilePath real_root =
        base::FilePath(real_root_buf.data()).StripTrailingSeparators();
    if (real_root.empty()) {
      return nullptr;
    }

    base::stat_wrapper_t root_st;
    if (base::File::Fstat(root_fd.get(), &root_st) != 0 ||
        !S_ISDIR(root_st.st_mode)) {
      return nullptr;
    }
    base::File::Info root_file_info;
    root_file_info.FromStat(root_st);
    const Info root_info{
        .is_directory = true,
        .last_modified = root_file_info.last_modified,
    };

    return base::WrapUnique(new PackageFileAccessor(
        std::move(root_fd), real_root, package_name, root_info));
  }

  PackageFileAccessor(const PackageFileAccessor&) = delete;
  PackageFileAccessor& operator=(const PackageFileAccessor&) = delete;
  ~PackageFileAccessor() override = default;

  // zip::FileAccessor:

  bool Open(zip::Paths paths, std::vector<base::File>* files) override {
    opened_file_info_.clear();
    files->reserve(files->size() + paths.size());

    for (const base::FilePath& path : paths) {
      std::optional<base::FilePath> target_rel =
          ResolveTargetRelativePath(path);
      if (!target_rel) {
        return false;
      }

      // Open without following any symlinks anywhere along `target_rel`.
      // - If `path` was a regular file during List(), `target_rel` is its
      //   direct relative path, so replacing the file or any ancestor directory
      //   with a symlink fails with ELOOP.
      // - If `path` was a validated internal symlink during List(),
      //   `target_rel` is the pre-resolved canonical in-package target path, so
      //   swapping the symlink itself has no effect and swapping its target
      //   with a symlink fails with ELOOP.
      base::stat_wrapper_t st;
      base::ScopedFD fd = OpenNoFollow(*target_rel, /*require_dir=*/false, &st);
      if (!fd.is_valid()) {
        return false;
      }

      // Cache metadata from fstat() on the exact descriptor we opened so the
      // subsequent GetInfo() call in ZipWriter::AddFileEntry() does not re-stat
      // by pathname.
      base::File::Info file_info;
      file_info.FromStat(st);
      opened_file_info_.insert_or_assign(
          path, Info{
                    .is_directory = false,
                    .last_modified = file_info.last_modified,
                });
      files->emplace_back(std::move(fd));
    }

    return true;
  }

  bool List(const base::FilePath& path,
            std::vector<base::FilePath>* files,
            std::vector<base::FilePath>* subdirs) override {
    // ZipWriter starts at the empty root path. Yield `package_name_` as the
    // sole top-level directory so all archive entries are rooted at
    // `<PackageName>/...`.
    if (path.empty()) {
      subdirs->push_back(package_name_);
      return true;
    }

    // Do not recurse into internal symlinked directories. ZipWriter has already
    // emitted the directory entry via GetInfo(); returning empty contents here
    // matches prior FileEnumerator behavior and prevents both symlink cycles
    // and duplicating framework subtrees.
    if (symlink_targets_.contains(path)) {
      return true;
    }

    base::ScopedFD dir_fd;
    if (path == package_name_) {
      // Open "." relative to `root_fd_` rather than dup()ing it so fdopendir()
      // gets an independent open file description positioned at offset 0.
      dir_fd.reset(HANDLE_EINTR(
          openat(root_fd_.get(), ".",
                 O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY | O_CLOEXEC)));
    } else {
      std::optional<base::FilePath> rel = ExtractRelativeToPackage(path);
      if (!rel) {
        return false;
      }
      dir_fd = OpenNoFollow(*rel, /*require_dir=*/true, /*st_out=*/nullptr);
    }
    if (!dir_fd.is_valid()) {
      return false;
    }

    ScopedDIR dir(fdopendir(dir_fd.get()));
    if (!dir) {
      return false;
    }
    // Ownership of `dir_fd` transfers to `dir` only after fdopendir() succeeds.
    std::ignore = dir_fd.release();

    while (dirent* entry = readdir(dir.get())) {
      const std::string_view name(entry->d_name);
      if (name == "." || name == "..") {
        continue;
      }

      base::stat_wrapper_t st;
      if (HANDLE_EINTR(fstatat(dirfd(dir.get()), entry->d_name, &st,
                               AT_SYMLINK_NOFOLLOW)) != 0) {
        continue;
      }

      const base::FilePath child_path = path.Append(name);
      if (S_ISREG(st.st_mode)) {
        files->push_back(child_path);
      } else if (S_ISDIR(st.st_mode)) {
        subdirs->push_back(child_path);
      } else if (S_ISLNK(st.st_mode)) {
        if (std::optional<ResolvedSymlink> resolved =
                ResolveInternalSymlink(child_path)) {
          symlink_targets_.emplace(child_path, std::move(resolved->target_rel));
          (resolved->is_directory ? subdirs : files)->push_back(child_path);
        }
      }
      // Special files (FIFOs, sockets, char/block devices) are silently skipped
      // without ever opening them.
    }

    return true;
  }

  bool GetInfo(const base::FilePath& path, Info* info) override {
    // Fast path for files just opened by Open(): return the fstat() metadata
    // captured from the opened file descriptor.
    if (auto it = opened_file_info_.find(path); it != opened_file_info_.end()) {
      *info = it->second;
      opened_file_info_.erase(it);
      return true;
    }

    if (path == package_name_) {
      *info = root_info_;
      return true;
    }

    // Remaining GetInfo() calls from ZipWriter are for directory entries
    // discovered during List(). Re-verify containment with O_DIRECTORY and
    // O_NOFOLLOW_ANY so a directory replaced with a symlink or non-directory
    // fails closed.
    std::optional<base::FilePath> target_rel = ResolveTargetRelativePath(path);
    base::stat_wrapper_t st;
    if (!target_rel ||
        !OpenNoFollow(*target_rel, /*require_dir=*/true, &st).is_valid()) {
      return false;
    }

    base::File::Info file_info;
    file_info.FromStat(st);
    info->is_directory = true;
    info->last_modified = file_info.last_modified;
    return true;
  }

 private:
  PackageFileAccessor(base::ScopedFD root_fd,
                      base::FilePath real_root,
                      base::FilePath package_name,
                      Info root_info)
      : root_fd_(std::move(root_fd)),
        real_root_(std::move(real_root)),
        package_name_(std::move(package_name)),
        root_info_(root_info) {}

  // Converts a ZIP entry path (`<package_name_>/a/b`) to a strict relative path
  // beneath the package root (`a/b`).
  std::optional<base::FilePath> ExtractRelativeToPackage(
      const base::FilePath& entry_path) const {
    base::FilePath rel;
    if (!package_name_.AppendRelativePath(entry_path, &rel) || rel.empty() ||
        rel.IsAbsolute() || rel.ReferencesParent()) {
      return std::nullopt;
    }
    return rel;
  }

  struct ResolvedSymlink {
    base::FilePath target_rel;
    bool is_directory = false;
  };

  // Resolves a symbolic link at `entry_path` and probes its canonical target
  // beneath `root_fd_` with O_NOFOLLOW_ANY and O_NONBLOCK. Returns the
  // canonical package-relative target and type if it resides strictly inside
  // the package as a regular file or directory (preserving working bundles), or
  // std::nullopt for external, broken, root-pointing, or special-file targets.
  std::optional<ResolvedSymlink> ResolveInternalSymlink(
      const base::FilePath& entry_path) const {
    std::optional<base::FilePath> child_rel =
        ExtractRelativeToPackage(entry_path);
    if (!child_rel) {
      return std::nullopt;
    }

    // MakeAbsoluteFilePath() uses realpath(3), which resolves symlinks without
    // opening the target for reading (so it will not block on a FIFO).
    // AppendRelativePath() requires `resolved` to be a strict descendant of
    // `real_root_` (rejecting both external targets and symlinks pointing to
    // the package root itself).
    const base::FilePath resolved =
        base::MakeAbsoluteFilePath(real_root_.Append(*child_rel));
    base::FilePath target_rel;
    if (resolved.empty() ||
        !real_root_.AppendRelativePath(resolved, &target_rel) ||
        target_rel.empty() || target_rel.IsAbsolute() ||
        target_rel.ReferencesParent()) {
      return std::nullopt;
    }

    // Probe the canonical target beneath `root_fd_` with O_NOFOLLOW_ANY and
    // O_NONBLOCK to confirm it exists inside `root_fd_` as a regular file or
    // directory (rejecting special files such as FIFOs and concurrent symlink
    // replacements).
    base::ScopedFD probe_fd(HANDLE_EINTR(
        openat(root_fd_.get(), target_rel.value().c_str(),
               O_RDONLY | O_NOFOLLOW_ANY | O_NONBLOCK | O_CLOEXEC)));
    if (!probe_fd.is_valid()) {
      return std::nullopt;
    }
    base::stat_wrapper_t target_st;
    if (base::File::Fstat(probe_fd.get(), &target_st) != 0) {
      return std::nullopt;
    }
    if (S_ISREG(target_st.st_mode)) {
      return ResolvedSymlink{.target_rel = std::move(target_rel),
                             .is_directory = false};
    }
    if (S_ISDIR(target_st.st_mode)) {
      return ResolvedSymlink{.target_rel = std::move(target_rel),
                             .is_directory = true};
    }
    return std::nullopt;
  }

  // Returns the canonical package-relative path to open for `entry_path`: for
  // validated internal symlinks, this is the target path recorded during
  // List(); for regular entries, it is `entry_path` relative to
  // `package_name_`.
  std::optional<base::FilePath> ResolveTargetRelativePath(
      const base::FilePath& entry_path) const {
    if (auto it = symlink_targets_.find(entry_path);
        it != symlink_targets_.end()) {
      return it->second;
    }
    return ExtractRelativeToPackage(entry_path);
  }

  // Opens `rel_to_root` relative to `root_fd_` with O_NOFOLLOW_ANY and
  // O_NONBLOCK, ensuring the XNU kernel rejects any symbolic link at any
  // component of `rel_to_root` and never blocks on a FIFO. Verifies the opened
  // descriptor's type via fstat().
  //
  // If `st_out` is non-null, the result of the stat is returned in it.
  //
  // Returns an invalid `base::ScopedFD` on any error.
  //
  // No blocking I/O occurs.
  base::ScopedFD OpenNoFollow(const base::FilePath& rel_to_root,
                              bool require_dir,
                              base::stat_wrapper_t* st_out) const {
    if (rel_to_root.empty() || rel_to_root.IsAbsolute() ||
        rel_to_root.ReferencesParent() ||
        rel_to_root.value() == base::FilePath::kCurrentDirectory) {
      return {};
    }

    int flags = O_RDONLY | O_NOFOLLOW_ANY | O_NONBLOCK | O_CLOEXEC;
    if (require_dir) {
      flags |= O_DIRECTORY;
    }

    base::ScopedFD fd(HANDLE_EINTR(
        openat(root_fd_.get(), rel_to_root.value().c_str(), flags)));
    if (!fd.is_valid()) {
      return {};
    }

    base::stat_wrapper_t st;
    if (base::File::Fstat(fd.get(), &st) != 0) {
      return {};
    }
    if (require_dir ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode)) {
      return {};
    }

    if (!require_dir) {
      // Clear O_NONBLOCK now that fstat() confirmed this is a regular file so
      // subsequent reads from base::File use standard blocking semantics.
      const int fl = fcntl(fd.get(), F_GETFL);
      if (fl == -1 ||
          ((fl & O_NONBLOCK) &&
           HANDLE_EINTR(fcntl(fd.get(), F_SETFL, fl & ~O_NONBLOCK)) == -1)) {
        return {};
      }
    }

    if (st_out) {
      *st_out = st;
    }
    return fd;
  }

  // Pinned directory descriptor for the package root.
  const base::ScopedFD root_fd_;
  // Canonical filesystem path of `root_fd_` (from F_GETPATH).
  const base::FilePath real_root_;
  // Top-level directory name used as the root prefix inside the ZIP archive.
  const base::FilePath package_name_;
  // Cached metadata for `package_name_` from fstat(root_fd_).
  const Info root_info_;

  // Maps ZIP entry paths that were valid internal symlinks during List() to
  // their resolved canonical paths relative to `root_fd_`.
  base::flat_map<base::FilePath, base::FilePath> symlink_targets_;

  // Metadata from fstat() for the current batch of files opened by Open(),
  // consumed by ZipWriter's subsequent GetInfo() calls.
  base::flat_map<base::FilePath, Info> opened_file_info_;
};

base::FilePath ZipPackageImpl(const base::FilePath& path,
                              base::RepeatingClosure on_progress_for_testing) {
  std::unique_ptr<PackageFileAccessor> accessor =
      PackageFileAccessor::Create(path);
  if (!accessor) {
    return base::FilePath();
  }

  base::FilePath dest(ZipDestination(path));
  if (dest.empty()) {
    return dest;
  }

  if (!base::CreateDirectory(dest.DirName())) {
    return base::FilePath();
  }

  base::File file(dest, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  if (!file.IsValid()) {
    return base::FilePath();
  }

  zip::ZipParams params{
      .file_accessor = accessor.get(),
      .dest_fd = file.GetPlatformFile(),
  };
  if (on_progress_for_testing) {
    CHECK_IS_TEST();
    params.progress_callback = base::BindRepeating(
        [](const base::RepeatingClosure& callback,
           const zip::Progress& progress) {
          if (progress.files > 0) {
            callback.Run();
          }
          return true;
        },
        std::move(on_progress_for_testing));
  }

  const bool success = zip::Zip(params);
  if (success && fchmod(file.GetPlatformFile(), S_IRUSR) >= 0) {
    return dest;
  }

  // Fail closed and remove any partially written archive.
  file.Close();
  base::DeleteFile(dest);
  return base::FilePath();
}

}  // namespace

base::FilePath FileSelectHelper::ZipPackage(const base::FilePath& path) {
  return ZipPackageImpl(path, base::RepeatingClosure());
}

base::FilePath FileSelectHelper::ZipPackageForTesting(
    const base::FilePath& path,
    base::RepeatingClosure on_progress) {
  return ZipPackageImpl(path, std::move(on_progress));
}

void FileSelectHelper::ProcessSelectedFilesMac(
    const std::vector<ui::SelectedFileInfo>& files) {
  // Make a mutable copy of the input files.
  std::vector<ui::SelectedFileInfo> files_out(files);
  std::vector<base::FilePath> temporary_files;

  for (auto& file_info : files_out) {
    NSString* filename = base::apple::FilePathToNSString(file_info.local_path);
    BOOL isPackage =
        [[NSWorkspace sharedWorkspace] isFilePackageAtPath:filename];
    if (isPackage && base::DirectoryExists(file_info.local_path)) {
      base::FilePath result = ZipPackage(file_info.local_path);

      if (!result.empty()) {
        temporary_files.push_back(result);
        file_info.local_path = result;
        file_info.file_path = result;
        file_info.display_name.append(".zip");
      }
    }
  }

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&FileSelectHelper::ProcessSelectedFilesMacOnUIThread, this,
                     files_out, temporary_files));
}

void FileSelectHelper::ProcessSelectedFilesMacOnUIThread(
    const std::vector<ui::SelectedFileInfo>& files,
    const std::vector<base::FilePath>& temporary_files) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (!temporary_files.empty()) {
    temporary_files_.insert(
        temporary_files_.end(), temporary_files.begin(), temporary_files.end());

    // Typically, |temporary_files| are deleted after |web_contents_| is
    // destroyed. If |web_contents_| is already NULL, then the temporary files
    // need to be deleted now.
    if (!web_contents_) {
      DeleteTemporaryFiles();
      RunFileChooserEnd();
      return;
    }
  }

  ConvertToFileChooserFileInfoList(files);
}
