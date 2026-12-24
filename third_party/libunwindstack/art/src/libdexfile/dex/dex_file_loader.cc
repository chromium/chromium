/*
 * Copyright (C) 2017 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "dex_file_loader.h"

#include <android-base/parseint.h>
#include <sys/stat.h>

#include <memory>
#include <optional>

#include "android-base/stringprintf.h"
#include "base/bit_utils.h"
#include "base/casts.h"
#include "base/file_magic.h"
#include "base/mem_map.h"
#include "base/os.h"
#include "base/stl_util.h"
#include "base/unix_file/fd_file.h"
#include "dex_file.h"
#include "dex_file_verifier.h"
#include "standard_dex_file.h"

namespace art {

namespace {

using android::base::StringPrintf;

class MemoryDexStorage : public DexStorage {
 public:
  MemoryDexStorage(const uint8_t* begin, const uint8_t* end) : begin_(begin), end_(end) {}
  MemoryDexStorage(const uint8_t* begin, size_t size) : begin_(begin), end_(begin + size) {}
  bool IsReadOnly() const override { return true; }
  bool EnableWrite() override { return false; }
  bool DisableWrite() override { return false; }
  const uint8_t* Begin() const override { return begin_; }
  const uint8_t* End() const override { return end_; }

 private:
  const uint8_t* const begin_;
  const uint8_t* const end_;
  DISALLOW_COPY_AND_ASSIGN(MemoryDexStorage);
};

class VectorDexStorage : public DexStorage {
 public:
  explicit VectorDexStorage(std::vector<uint8_t>&& vector) : vector_(std::move(vector)) {}
  ~VectorDexStorage() override {}

  bool IsReadOnly() const override { return true; }

  bool EnableWrite() override { return true; }

  bool DisableWrite() override { return false; }

  const uint8_t* Begin() const override { return vector_.data(); }

  const uint8_t* End() const override { return vector_.data() + vector_.size(); }

 private:
  std::vector<uint8_t> vector_;
  DISALLOW_COPY_AND_ASSIGN(VectorDexStorage);
};

class MemMapDexStorage : public DexStorage {
 public:
  explicit MemMapDexStorage(MemMap&& mem_map, bool is_file_map = false)
      : mem_map_(std::move(mem_map)), is_file_map_(is_file_map) {}

  int GetPermissions() const {
    if (!mem_map_.IsValid()) {
      return 0;
    } else {
      return mem_map_.GetProtect();
    }
  }

  bool IsReadOnly() const override { return GetPermissions() == PROT_READ; }

  bool EnableWrite() override {
    if (!IsReadOnly()) {
      // We can already write to the storage.
      // This method may be called multiple times by tests if DexFiles share storage.
      return true;
    }
    if (!mem_map_.IsValid()) {
      return false;
    } else {
      return mem_map_.Protect(PROT_READ | PROT_WRITE);
    }
  }

  bool DisableWrite() override {
    CHECK(!IsReadOnly());
    if (!mem_map_.IsValid()) {
      return false;
    } else {
      return mem_map_.Protect(PROT_READ);
    }
  }

  const uint8_t* Begin() const override { return mem_map_.Begin(); }

  const uint8_t* End() const override { return mem_map_.End(); }

  bool IsFileMap() const override { return is_file_map_; }

 protected:
  MemMap mem_map_;
  bool is_file_map_;
  DISALLOW_COPY_AND_ASSIGN(MemMapDexStorage);
};

}  // namespace

bool DexFileLoader::IsMagicValid(uint32_t magic) {
  return IsMagicValid(reinterpret_cast<uint8_t*>(&magic));
}

bool DexFileLoader::IsMagicValid(const uint8_t* magic) {
  return StandardDexFile::IsMagicValid(magic);
}

bool DexFileLoader::IsVersionAndMagicValid(const uint8_t* magic) {
  return StandardDexFile::IsMagicValid(magic) && StandardDexFile::IsVersionValid(magic);
}

std::string DexFileLoader::GetMultiDexZipEntryName(size_t index) {
  return (index == 0) ? "classes.dex" : StringPrintf("classes%zu.dex", index + 1);
}

std::shared_ptr<DexStorage> DexFileLoader::CreateMemoryDexStorage(const uint8_t* begin,
                                                                  size_t size) {
  return std::make_shared<MemoryDexStorage>(begin, size);
}

std::shared_ptr<DexStorage> DexFileLoader::CreateMemoryDexStorage(const uint8_t* begin,
                                                                  const uint8_t* end) {
  return std::make_shared<MemoryDexStorage>(begin, end);
}

bool DexFileLoader::GetMultiDexChecksums(const std::string& base_location,
                                         /*out*/ std::vector<uint32_t>* checksums,
                                         /*out*/ std::string* error_msg,
                                         /*out*/ bool* only_contains_uncompressed_dex) {
  uint32_t magic;
  if (!InitAndReadMagic(base_location, /*header_offset=*/0, &magic, error_msg)) {
    return false;
  }

  if (IsZipMagic(magic)) {
    return false;
  }
  if (!MapRootStorage(error_msg)) {
    return false;
  }
  const uint8_t* begin = root_storage_->Begin();
  const uint8_t* end = root_storage_->End();
  for (const uint8_t* ptr = begin; ptr < end;) {
    const auto* header = reinterpret_cast<const DexFile::Header*>(ptr);
    size_t size = dchecked_integral_cast<size_t>(end - ptr);
    if (size < sizeof(*header) || !IsMagicValid(ptr)) {
      *error_msg = StringPrintf("Invalid dex header: '%s'", filename_.c_str());
      return false;
    }
    if (size < header->file_size_) {
      *error_msg = StringPrintf("Truncated dex file: '%s'", filename_.c_str());
      return false;
    }
    checksums->emplace_back(header->checksum_);
    ptr += header->file_size_;
    if (header->HeaderOffset() + header->file_size_ >= header->ContainerSize()) {
      DCHECK_EQ(ptr, end) << "Unexpected data after dex file: " << filename_;
      break;  // Stop if we reached the end of the container.
    }
  }
  return true;
}

bool DexFileLoader::GetMultiDexChecksum(const std::string& base_location,
                                        std::optional<uint32_t>* checksum,
                                        std::string* error_msg,
                                        bool* only_contains_uncompressed_dex) {
  CHECK(checksum != nullptr);
  checksum->reset();  // Return nullopt for an empty zip archive.

  std::vector<uint32_t> checksums;
  if (!GetMultiDexChecksums(base_location, &checksums, error_msg, only_contains_uncompressed_dex)) {
    return false;
  }
  for (const auto c : checksums) {
    *checksum = checksum->value_or(kEmptyMultiDexChecksum) ^ c;
  }
  return true;
}

std::string DexFileLoader::GetDexCanonicalLocation(const char* dex_location) {
  CHECK_NE(dex_location, static_cast<const char*>(nullptr));
  std::string base_location(DexLocation::Base(dex_location));
  const char* suffix = dex_location + base_location.size();
  DCHECK(suffix[0] == 0 || suffix[0] == kMultiDexSeparator);
#ifdef _WIN32
  // Warning: No symbolic link processing here.
  PLOG(WARNING) << "realpath is unsupported on Windows.";
#else
  // Warning: Bionic implementation of realpath() allocates > 12KB on the stack.
  // Do not run this code on a small stack, e.g. in signal handler.
  UniqueCPtr<const char[]> path(realpath(base_location.c_str(), nullptr));
  if (path != nullptr && path.get() != base_location) {
    return std::string(path.get()) + suffix;
  }
#endif
  if (suffix[0] == 0) {
    return base_location;
  } else {
    return dex_location;
  }
}

// All of the implementations here should be independent of the runtime.

DexFileLoader::DexFileLoader(const uint8_t* base, size_t size)
    : DexFileLoader(std::make_shared<MemoryDexStorage>(base, base + size)) {}

DexFileLoader::DexFileLoader(std::vector<uint8_t>&& memory)
    : DexFileLoader(std::make_shared<VectorDexStorage>(std::move(memory))) {}

DexFileLoader::DexFileLoader(MemMap&& mem_map)
    : DexFileLoader(std::make_shared<MemMapDexStorage>(std::move(mem_map))) {}

std::unique_ptr<const DexFile> DexFileLoader::OpenOne(const DexLocation& location,
                                                      size_t header_offset,
                                                      uint32_t location_checksum,
                                                      const OatDexFile* oat_dex_file,
                                                      bool verify,
                                                      bool verify_checksum,
                                                      std::string* error_msg) {
  uint32_t magic;
  if (!InitAndReadMagic(location.ToString(), header_offset, &magic, error_msg) ||
      !MapRootStorage(error_msg)) {
    DCHECK(!error_msg->empty());
    return {};
  }
  DCHECK(root_storage_ != nullptr);
  DCHECK_LE(header_offset, root_storage_->Size());
  std::unique_ptr<const DexFile> dex_file = OpenCommon(root_storage_,
                                                       root_storage_->Begin() + header_offset,
                                                       root_storage_->Size() - header_offset,
                                                       location,
                                                       location_checksum,
                                                       oat_dex_file,
                                                       verify,
                                                       verify_checksum,
                                                       error_msg,
                                                       nullptr);
  return dex_file;
}

bool DexFileLoader::InitAndReadMagic(const std::string& base_location,
                                     size_t header_offset,
                                     uint32_t* magic,
                                     std::string* error_msg) {
  if (root_storage_ != nullptr) {
    if (root_storage_->Size() < header_offset ||
        root_storage_->Size() - header_offset < sizeof(uint32_t)) {
      *error_msg = StringPrintf("Unable to open '%s' : Size is too small", base_location.c_str());
      return false;
    }
    *magic = *reinterpret_cast<const uint32_t*>(root_storage_->Begin() + header_offset);
  } else {
    // Open the file if we have not been given the file-descriptor directly before.
    if (!file_ || !file_->IsValid()) {
      CHECK(!filename_.empty());
      owned_file_ = File(filename_, O_RDONLY, /* check_usage= */ false);
      if (!owned_file_->IsValid()) {
        *error_msg = StringPrintf("Unable to open '%s' : %s", filename_.c_str(), strerror(errno));
        return false;
      }
      file_ = &owned_file_.value();
    }
    CHECK_EQ(header_offset, 0u);  // We always expect to read from the start of physical file.
    if (!ReadMagicAndReset(file_->Fd(), magic, error_msg)) {
      return false;
    }
  }
  return true;
}

bool DexFileLoader::MapRootStorage(std::string* error_msg) {
  if (root_storage_ != nullptr) {
    return true;
  }

  CHECK(MemMap::IsInitialized());
  CHECK(file_ && file_->IsValid());
  struct stat sbuf;
  memset(&sbuf, 0, sizeof(sbuf));
  if (fstat(file_->Fd(), &sbuf) == -1) {
    *error_msg = StringPrintf("DexFile: fstat '%s' failed: %s", filename_.c_str(), strerror(errno));
    return false;
  }
  if (S_ISDIR(sbuf.st_mode)) {
    *error_msg = StringPrintf("Attempt to mmap directory '%s'", filename_.c_str());
    return false;
  }
  MemMap map = MemMap::MapFile(sbuf.st_size,
                               PROT_READ,
                               MAP_PRIVATE,
                               file_->Fd(),
                               0,
                               /*low_4gb=*/false,
                               filename_.c_str(),
                               error_msg);
  if (!map.IsValid()) {
    DCHECK(!error_msg->empty());
    return false;
  }
  root_storage_ = std::make_shared<MemMapDexStorage>(std::move(map), /*is_file_map=*/true);
  return true;
}

bool DexFileLoader::Open(const std::string& base_location,
                         bool verify,
                         bool verify_checksum,
                         bool allow_no_dex_files,
                         DexFileLoaderErrorCode* error_code,
                         std::string* error_msg,
                         std::vector<std::unique_ptr<const DexFile>>* dex_files) {
  DCHECK(dex_files != nullptr) << "DexFile::Open: out-param is nullptr";

  uint32_t magic;
  if (!InitAndReadMagic(base_location, /*header_offset=*/0, &magic, error_msg)) {
    return false;
  }

  if (IsZipMagic(magic)) {
    return false;
  }
  if (IsMagicValid(magic)) {
    if (!MapRootStorage(error_msg)) {
      return false;
    }
    DCHECK(root_storage_ != nullptr);
    size_t header_offset = 0;
    std::optional<uint32_t> container_size;
    for (size_t i = 0;; i++) {
      DexLocation multidex_location(base_location, i);
      std::unique_ptr<const DexFile> dex_file =
          OpenCommon(root_storage_,
                     root_storage_->Begin() + header_offset,
                     root_storage_->Size() - header_offset,
                     multidex_location,
                     /*location_checksum*/ {},  // Use default checksum from dex header.
                     /*oat_dex_file=*/nullptr,
                     verify,
                     verify_checksum,
                     error_msg,
                     error_code);
      if (dex_file == nullptr) {
        return false;
      }
      container_size = container_size.value_or(dex_file->GetHeader().ContainerSize());
      if (dex_file->GetHeader().HeaderOffset() != header_offset ||
          dex_file->GetHeader().ContainerSize() != *container_size) {
        *error_msg = StringPrintf(
            "Inconsistent container header for %s: HeaderOffset()=%u (expected %zu), "
            "ContainerSize()=%u (expected %u)",
            dex_file->GetLocation().c_str(),
            dex_file->GetHeader().HeaderOffset(),
            header_offset,
            dex_file->GetHeader().ContainerSize(),
            *container_size);
        *error_code = DexFileLoaderErrorCode::kDexFileError;
        return false;
      }
      size_t file_size = dex_file->GetHeader().file_size_;
      dex_files->push_back(std::move(dex_file));
      CHECK_LE(file_size, root_storage_->Size() - header_offset);
      header_offset += file_size;
      if (dex_files->back()->IsDexContainerLastEntry()) {
        break;
      }
    }
    return true;
  }
  *error_msg = StringPrintf("Expected valid zip or dex file");
  return false;
}

std::unique_ptr<DexFile> DexFileLoader::OpenCommon(std::shared_ptr<DexStorage> storage,
                                                   const uint8_t* base,
                                                   size_t app_compat_size,
                                                   const DexLocation& location,
                                                   std::optional<uint32_t> location_checksum,
                                                   const OatDexFile* oat_dex_file,
                                                   bool verify,
                                                   bool verify_checksum,
                                                   std::string* error_msg,
                                                   DexFileLoaderErrorCode* error_code) {
  if (storage == nullptr) {
    // We should never pass null here, but use reasonable default for app compat anyway.
    storage = std::make_shared<MemoryDexStorage>(base, app_compat_size);
  }
  CHECK_GE(base, storage->Begin());
  CHECK_LE(base, storage->End());
  const size_t size = storage->End() - base;
  if (error_code != nullptr) {
    *error_code = DexFileLoaderErrorCode::kDexFileError;
  }
  std::unique_ptr<DexFile> dex_file;
  auto header = reinterpret_cast<const DexFile::Header*>(base);
  if (size >= sizeof(StandardDexFile::Header) && StandardDexFile::IsMagicValid(base)) {
    uint32_t checksum = location_checksum.value_or(header->checksum_);
    dex_file.reset(new StandardDexFile(base, location, checksum, oat_dex_file, storage));
  } else {
    *error_msg = StringPrintf("Invalid or truncated dex file '%s'", location.c_str());
  }
  if (dex_file == nullptr) {
    *error_msg =
        StringPrintf("Failed to open dex file '%s': %s", location.c_str(), error_msg->c_str());
    return nullptr;
  }
  if (!dex_file->Init(error_msg)) {
    dex_file.reset();
    return nullptr;
  }
  if (verify) {
    if (!dex::Verify(dex_file.get(), location.c_str(), verify_checksum, error_msg)) {
      if (error_code != nullptr) {
        *error_code = DexFileLoaderErrorCode::kVerifyError;
      }
      return nullptr;
    }
  }
  if (error_code != nullptr) {
    *error_code = DexFileLoaderErrorCode::kNoError;
  }
  return dex_file;
}

std::unique_ptr<DexFile> DexFileLoader::OpenCommon(std::shared_ptr<DexStorage> storage,
                                                   const uint8_t* base,
                                                   size_t app_compat_size,
                                                   const std::string& location,
                                                   std::optional<uint32_t> location_checksum,
                                                   const OatDexFile* oat_dex_file,
                                                   bool verify,
                                                   bool verify_checksum,
                                                   std::string* error_msg,
                                                   DexFileLoaderErrorCode* error_code) {
  return OpenCommon(std::move(storage),
                    base,
                    app_compat_size,
                    DexLocation(location),
                    location_checksum,
                    oat_dex_file,
                    verify,
                    verify_checksum,
                    error_msg,
                    error_code);
}

bool DexFileLoader::OpenFromZipEntry(const ZipArchive& zip_archive,
                                     const char* entry_name,
                                     const DexLocation& location,
                                     bool verify,
                                     bool verify_checksum,
                                     size_t* multidex_count,
                                     DexFileLoaderErrorCode* error_code,
                                     std::string* error_msg,
                                     std::vector<std::unique_ptr<const DexFile>>* dex_files) const {
  return false;
}

std::unique_ptr<const DexFile> DexFileLoader::Open(
    const uint8_t* base,
    size_t size,
    const std::string& location,
    uint32_t location_checksum,
    const OatDexFile* oat_dex_file,
    bool verify,
    bool verify_checksum,
    std::string* error_msg,
    std::unique_ptr<DexFileContainer> container) const {
  return OpenCommon(base,
                    size,
                    /*data_base=*/nullptr,
                    /*data_size=*/0,
                    location,
                    location_checksum,
                    oat_dex_file,
                    verify,
                    verify_checksum,
                    error_msg,
                    std::move(container),
                    /*verify_result=*/nullptr);
}

std::unique_ptr<DexFile> DexFileLoader::OpenCommon(const uint8_t* base,
                                                   size_t size,
                                                   const uint8_t* data_base,
                                                   size_t data_size,
                                                   const std::string& location,
                                                   uint32_t location_checksum,
                                                   const OatDexFile* oat_dex_file,
                                                   bool verify,
                                                   bool verify_checksum,
                                                   std::string* error_msg,
                                                   std::unique_ptr<DexFileContainer> old_storage,
                                                   VerifyResult* verify_result) {
  CHECK(data_base == base || data_base == nullptr);
  CHECK(data_size == size || data_size == 0);
  CHECK(verify_result == nullptr);

  // The provided storage probably does implement the new API.
  // We don't use it, but let's at least call its destructor.
  struct NewStorage : public MemoryDexStorage {
    using MemoryDexStorage::MemoryDexStorage;  // ctor.
    std::unique_ptr<DexStorage> old_storage_ = nullptr;
  };
  auto new_storage = std::make_shared<NewStorage>(base, size);
  new_storage->old_storage_ = std::move(old_storage);

  return OpenCommon(std::move(new_storage),
                    base,
                    size,
                    DexLocation(location),
                    location_checksum,
                    oat_dex_file,
                    verify,
                    verify_checksum,
                    error_msg,
                    /*error_code=*/nullptr);
}

}  // namespace art
