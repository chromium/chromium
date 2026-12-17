// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_UTILS_H_
#define COMPONENTS_UPDATE_CLIENT_UTILS_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/update_client/update_client.h"

class GURL;

namespace update_client {

struct CrxComponent;

inline constexpr char kArchAmd64[] = "x86_64";
inline constexpr char kArchIntel[] = "x86";
inline constexpr char kArchArm64[] = "arm64";
inline constexpr char kUrlFetcherPartialDir[] = "url_fetcher_partial";
inline constexpr base::FilePath::CharType kPartialPayloadFileName[] =
    FILE_PATH_LITERAL("payload.part");
inline constexpr base::TimeDelta kPartialDownloadTtl = base::Days(7);

// Defines a name-value pair that represents an installer attribute.
// Installer attributes are component-specific metadata, which may be serialized
// in an update check request.
using InstallerAttribute = std::pair<std::string, std::string>;

// Returns true if the |status_code| represents a server error 5xx.
bool IsHttpServerError(int status_code);

// Returns true if the `status_code` represents a client error 4xx.
bool IsHttpClientError(int status_code);

// Returns the milliseconds elapsed since `start`, rounded down, or 0 if `start`
// is later than now.
uint64_t ElapsedMillisecondsSince(base::TimeTicks start);

// Deletes the file and its directory, if the directory is empty. If the
// parent directory is not empty, the function ignores deleting the directory.
// Returns true if the file and the empty directory are deleted,
// or if the file was deleted and the directory was not empty.
bool DeleteFileAndEmptyParentDirectory(const base::FilePath& filepath);

// Deletes the given directory, if the directory is empty. If the
// directory is not empty, the function ignores deleting the directory.
// Returns true if the directory is not empty or if the directory was empty
// and successfully deleted.
bool DeleteEmptyDirectory(const base::FilePath& filepath);

// Returns the component id of the |component|. The component id is either the
// app_id, if the member is set, or a string value derived from the public
// key hash with a format similar with the format of an extension id.
std::string GetCrxComponentID(const CrxComponent& component);

// Returns a CRX id from a public key hash.
std::string GetCrxIdFromPublicKeyHash(base::span<const uint8_t> pk_hash);

// Returns true if the actual SHA-256 hash of the |filepath| matches the
// |expected_hash|. Does not follow symbolic links.
bool VerifyFileHash256(const base::FilePath& filepath,
                       const std::string& expected_hash);

// Returns true if the |brand| parameter matches ^[a-zA-Z]{4}?$ .
bool IsValidBrand(const std::string& brand);

// Returns true if the name part of the |attr| parameter matches
// ^[-_a-zA-Z0-9]{1,256}$ and the value part of the |attr| parameter
// matches ^[-.,;+_=$a-zA-Z0-9]{0,256}$ .
bool IsValidInstallerAttribute(const InstallerAttribute& attr);

// Removes the unsecure urls in the |urls| parameter.
void RemoveUnsecureUrls(std::vector<GURL>* urls);

// Adapter function for the old definitions of CrxInstaller::Install until the
// component installer code is migrated to use a Result instead of bool.
CrxInstaller::Result InstallFunctionWrapper(
    base::OnceCallback<bool()> callback);

// Deserializes the CRX manifest. The top level must be a dictionary.
// Returns a base::DictValue object of type dictionary on success, or nullopt
// on failure.
std::optional<base::DictValue> ReadManifest(const base::FilePath& unpack_path);

// Returns a string representation of the processor architecture. Uses
// `base::win::OSInfo::IsWowX86OnARM64` and
// `base::win::OSInfo::IsWowAMD64OnARM64` if available on Windows (more
// accurate).
// If not, or not Windows, falls back to
// `base::SysInfo().OperatingSystemArchitecture`.
std::string GetArchitecture();

// Retries the given `file_operation` on the given path `tries` times, sleeping
// for `time_between_tries` between successive tries. Returns true if
// successful, false otherwise. This function is used with file delete
// operations when there is a likelihood that the file(s) in `path` can be
// locked temporarily, such as by antivirus software.
bool RetryFileOperation(
    base::FunctionRef<bool(const base::FilePath&)> file_operation,
    const base::FilePath& path,
    size_t tries = 5,
    base::TimeDelta time_between_tries = base::Seconds(1));

// Returns the parent directory where `CreateTempDirectory()` allocates
// temporary directories, without creating anything on disk. Returns
// `std::nullopt` if the directory cannot be determined.
std::optional<base::FilePath> GetTempDirectory();

// Creates a temporary directory, with platform specific overrides
// for ChromeOS where `/tmp` can have insufficient space.
bool CreateTempDirectory(const base::FilePath::StringType& prefix,
                         base::FilePath* new_temp_path);

// UTF8 conversions between `std::string` and the `StringType` type found in
// the `base::FilePath` and `base::CommandLine` classes.
#if BUILDFLAG(IS_WIN)
base::FilePath::StringType UTF8ToStringType(const std::string& utf8);
std::string StringTypeToUTF8(const base::FilePath::StringType& stringtype);
#else   // BUILDFLAG(IS_WIN)
constexpr base::FilePath::StringType UTF8ToStringType(const std::string& utf8) {
  return utf8;
}
constexpr std::string StringTypeToUTF8(
    const base::FilePath::StringType& stringtype) {
  return stringtype;
}
#endif  // BUILDFLAG(IS_WIN)

// Perform a best-effort cleanup up of directories under `dir` that match
// `matcher` and are `older_than`.
void CleanupDirectoriesOlderThan(const base::FilePath& dir,
                                 const base::FilePath::StringType& matcher,
                                 base::TimeDelta older_than);

// Returns `<cache_root>/url_fetcher_partial/<sha256_prefix(app_id)>` (a 32-char
// lowercase hex prefix of SHA-256 of `app_id`), or an empty path if
// `cache_root` or `app_id` is empty.
base::FilePath GetPartialDownloadAppDir(const base::FilePath& cache_root,
                                        const std::string& app_id);

// Returns `<cache_root>/url_fetcher_partial/<sha256_prefix(app_id)>/
// <lowercase_hash>`, or an empty path if `cache_root` or `app_id` is empty,
// or if `expected_hash` is not a 64-character hexadecimal SHA-256 string.
base::FilePath GetPartialDownloadDir(const base::FilePath& cache_root,
                                     const std::string& app_id,
                                     std::string_view expected_hash);

// Deletes the directory returned by `GetPartialDownloadAppDir(cache_root,
// app_id)` and prunes `url_fetcher_partial` if empty. Does nothing if
// `url_fetcher_partial` is a link, and removes a linked app directory without
// following it. Callers must serialize this with partial downloads under
// `cache_root` (e.g., on the same sequence or when no downloads are in flight).
// `cache_root` must not be writable by less-privileged users.
void PurgePartialDownloads(const base::FilePath& cache_root,
                           const std::string& app_id);

// Deletes stale or invalid partial download entries under `cache_root` and
// prunes empty app directories and `url_fetcher_partial`. A download directory
// is stale when the last-modified time of `payload.part` (or of the directory
// itself, if `payload.part` is missing) is older than `cutoff`; fresh
// directories without `payload.part` are kept. Links under
// `url_fetcher_partial` are removed without being followed, and nothing is done
// if `cache_root` is empty or `url_fetcher_partial` itself is a link. Callers
// must serialize this with partial downloads under `cache_root` (e.g., on the
// downloads are in flight). `cache_root` must not be writable by
// less-privileged users.
void CleanupStalePartialDownloads(const base::FilePath& cache_root,
                                  base::Time cutoff);

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_UTILS_H_
