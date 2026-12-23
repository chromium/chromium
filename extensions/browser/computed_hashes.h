// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_BROWSER_COMPUTED_HASHES_H_
#define EXTENSIONS_BROWSER_COMPUTED_HASHES_H_

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/heap_array.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "extensions/browser/content_verifier/content_verifier_utils.h"

namespace extensions {

using IsCancelledCallback = base::RepeatingCallback<bool(void)>;
using ShouldComputeHashesCallback =
    base::RepeatingCallback<bool(const base::FilePath& relative_path)>;
using CanonicalRelativePath = content_verifier_utils::CanonicalRelativePath;

// A class for storage and serialization of a set of SHA256 block hashes
// computed over the files inside an extension.
class ComputedHashes {
 public:
  // Status of reading computed hashes from file: either success or error type.
  enum class Status {
    // Status is undefined.
    UNKNOWN,

    // Failed to read file.
    READ_FAILED,

    // File read successfully, but failed to parse the contents.
    PARSE_FAILED,

    // No error.
    SUCCESS,
  };

  // Hashes data for relative paths.
  // System specific path canonicalization is taken care of inside this class.
  class Data {
   public:
    class HashInfo {
     public:
      ~HashInfo();

      HashInfo(const HashInfo&) = delete;
      HashInfo& operator=(const HashInfo&) = delete;
      HashInfo(HashInfo&&);
      HashInfo& operator=(HashInfo&&);

      // Size in bytes of the blocks used to compute the hashes.
      size_t block_size() const { return block_size_; }
      // Number of stored SHA-256 digests.
      size_t hash_count() const;
      // Returns a view of the digest at `index` into the packed storage.
      std::string_view GetHash(size_t index) const;
      // Returns owning copies of all digests in block order.
      std::vector<std::string> CopyHashes() const;
      // Returns the original relative path with forward-slash separators.
      base::FilePath GetRelativeUnixPath(
          const CanonicalRelativePath& canonical_path) const;

     private:
      friend class Data;

      HashInfo(size_t block_size,
               std::vector<std::string> hashes,
               const base::FilePath& relative_unix_path,
               const CanonicalRelativePath& canonical_path);

      size_t block_size_;
      base::HeapArray<uint8_t> packed_hashes_;
      // Retain the original spelling only if it differs from the map key.
      // TODO(crbug.com/40555482#c28): Consider removing this once
      // ContentVerifier::ShouldVerifyAnyPaths works with canonicalized relative
      // paths.
      base::FilePath noncanonical_unix_path_;
    };
    using Items = std::map<CanonicalRelativePath, HashInfo>;

    Data();
    ~Data();

    Data(const Data&) = delete;
    Data& operator=(const Data&) = delete;
    Data(Data&&);
    Data& operator=(Data&&);

    // For `relative_path`, adds hash information with `block_size` and
    // `hashes`. Each hash must be a SHA-256 digest.
    // Note that `relative_path` will be canonicalized.
    void Add(const base::FilePath& relative_path,
             size_t block_size,
             std::vector<std::string> hashes);

    // Removes the item that corresponds to `relative_path`.
    void Remove(const base::FilePath& relative_path);

    // Returns HashInfo* for `relative_path` or nullptr if not found.
    const HashInfo* GetItem(const base::FilePath& relative_path) const;

    const Items& items() const;

   private:
    // All items, stored by canonicalized FilePath::StringType key.
    Items items_;
  };

  explicit ComputedHashes(Data&& data);
  ComputedHashes(const ComputedHashes&) = delete;
  ComputedHashes& operator=(const ComputedHashes&) = delete;
  ComputedHashes(ComputedHashes&&);
  ComputedHashes& operator=(ComputedHashes&&);
  ~ComputedHashes();

  // Reads computed hashes from the computed_hashes.json file, stores read
  // success/failure status to `status`. Returns nullopt upon any failure (i.e.
  // `status` != Status::SUCCESS).
  static std::optional<ComputedHashes> CreateFromFile(
      const base::FilePath& path,
      Status* status);

  // Computes hashes for files in `extension_root`. Returns nullopt upon any
  // failure. Callback `should_compute_hashes_for` is used to determine whether
  // we need hashes for a resource or not.
  // TODO(https://crbug.com/40555482#c24) To support per-file block size instead
  // of passing `block_size` as an argument make callback
  // `should_compute_hashes_for` return optional<int>: nullopt if hashes are not
  // needed for this file, block size for this file otherwise.
  static std::optional<ComputedHashes::Data> Compute(
      const base::FilePath& extension_root,
      size_t block_size,
      const IsCancelledCallback& is_cancelled,
      const ShouldComputeHashesCallback& should_compute_hashes_for_resource);

  // Saves computed hashes to given file, returns false upon any failure (and
  // true on success).
  bool WriteToFile(const base::FilePath& path) const;

  // Gets hash info for `relative_path`. The block size and hashes for
  // `relative_path` will be copied into the out parameters. Returns false if
  // resource was not found (and true on success).
  bool GetHashes(const base::FilePath& relative_path,
                 size_t* block_size,
                 std::vector<std::string>* hashes) const;

  // Returns the SHA256 hash of each `block_size` chunk in `contents`.
  static std::vector<std::string> GetHashesForContent(
      const std::string& contents,
      size_t block_size);

 private:
  // Builds hashes for one resource and checks them against
  // verified_contents.json if needed. Returns nullopt if nothing should be
  // added to computed_hashes.json for this resource.
  static std::optional<std::vector<std::string>> ComputeAndCheckResourceHash(
      const base::FilePath& full_path,
      size_t block_size);

  Data data_;
};

}  // namespace extensions

#endif  // EXTENSIONS_BROWSER_COMPUTED_HASHES_H_
