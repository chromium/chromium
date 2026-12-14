// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/disk_cache/simple/simple_test_util.h"

#include <ostream>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/task/sequenced_task_runner.h"
#include "net/base/hash_value.h"
#include "net/disk_cache/cache_file.h"
#include "net/disk_cache/simple/simple_entry_format.h"
#include "net/disk_cache/simple/simple_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace disk_cache::simple_util {

namespace {

class RecordingCacheFile : public CacheFile {
 public:
  RecordingCacheFile(std::string filename,
                     std::unique_ptr<CacheFile> inner,
                     scoped_refptr<RecordingFileOpsState> state)
      : filename_(std::move(filename)),
        inner_(std::move(inner)),
        state_(std::move(state)) {}
  RecordingCacheFile(const RecordingCacheFile&) = delete;
  RecordingCacheFile& operator=(const RecordingCacheFile&) = delete;

  // CacheFile:
  bool IsValid() const override { return inner_->IsValid(); }
  base::File::Error error_details() const override {
    return inner_->error_details();
  }
  std::optional<size_t> Read(int64_t offset,
                             base::span<uint8_t> data) override {
    state_->RecordRead(filename_, offset);
    return inner_->Read(offset, data);
  }
  std::optional<size_t> Write(int64_t offset,
                              base::span<const uint8_t> data) override {
    return RecordWrite(offset, data) ? inner_->Write(offset, data)
                                     : std::nullopt;
  }
  bool GetInfo(base::File::Info* file_info) override {
    return inner_->GetInfo(file_info);
  }
  int64_t GetLength() override { return inner_->GetLength(); }
  bool SetLength(int64_t length) override {
    RecordedFileOp op{filename_, RecordedFileOp::Kind::kSetLength, length, {}};
    return state_->RecordAndCheck(std::move(op), inner_.get()) &&
           inner_->SetLength(length);
  }
  bool ReadAndCheck(int64_t offset, base::span<uint8_t> data) override {
    state_->RecordRead(filename_, offset);
    return inner_->ReadAndCheck(offset, data);
  }
  bool WriteAndCheck(int64_t offset, base::span<const uint8_t> data) override {
    return RecordWrite(offset, data) && inner_->WriteAndCheck(offset, data);
  }

 private:
  bool RecordWrite(int64_t offset, base::span<const uint8_t> data) {
    RecordedFileOp op{filename_,
                      RecordedFileOp::Kind::kWrite,
                      offset,
                      {data.begin(), data.end()}};
    return state_->RecordAndCheck(std::move(op), inner_.get());
  }

  const std::string filename_;
  std::unique_ptr<CacheFile> inner_;
  const scoped_refptr<RecordingFileOpsState> state_;
};

class RecordingFileOperations : public TrivialFileOperations {
 public:
  explicit RecordingFileOperations(scoped_refptr<RecordingFileOpsState> state)
      : state_(std::move(state)) {}
  RecordingFileOperations(const RecordingFileOperations&) = delete;
  RecordingFileOperations& operator=(const RecordingFileOperations&) = delete;

  // TrivialFileOperations:
  std::unique_ptr<CacheFile> OpenFile(const base::FilePath& path,
                                      uint32_t flags) override {
    state_->RecordOpen(path);
    return std::make_unique<RecordingCacheFile>(
        path.BaseName().AsUTF8Unsafe(),
        TrivialFileOperations::OpenFile(path, flags), state_);
  }
  bool DeleteFile(const base::FilePath& path, DeleteFileMode mode) override {
    state_->RecordDelete(path);
    return TrivialFileOperations::DeleteFile(path, mode);
  }
  std::unique_ptr<UnboundBackendFileOperations> Unbind() override;

 private:
  const scoped_refptr<RecordingFileOpsState> state_;
};

class UnboundRecordingFileOperations : public UnboundBackendFileOperations {
 public:
  explicit UnboundRecordingFileOperations(
      scoped_refptr<RecordingFileOpsState> state)
      : state_(std::move(state)) {}
  UnboundRecordingFileOperations(const UnboundRecordingFileOperations&) =
      delete;
  UnboundRecordingFileOperations& operator=(
      const UnboundRecordingFileOperations&) = delete;

  // UnboundBackendFileOperations:
  std::unique_ptr<BackendFileOperations> Bind(
      scoped_refptr<base::SequencedTaskRunner> task_runner) override {
    return std::make_unique<RecordingFileOperations>(state_);
  }

 private:
  const scoped_refptr<RecordingFileOpsState> state_;
};

std::unique_ptr<UnboundBackendFileOperations>
RecordingFileOperations::Unbind() {
  return std::make_unique<UnboundRecordingFileOperations>(state_);
}

}  // namespace

using base::File;
using base::FilePath;

bool CreateCorruptFileForTests(const std::string& key,
                               const FilePath& cache_path) {
  FilePath entry_file_path = cache_path.AppendASCII(
      disk_cache::simple_util::GetFilenameFromKeyAndFileIndex(key, 0));
  int flags = File::FLAG_CREATE_ALWAYS | File::FLAG_WRITE;
  File entry_file(entry_file_path, flags);

  if (!entry_file.IsValid())
    return false;

  return entry_file.WriteAndCheck(0, base::byte_span_from_cstring("d"));
}

bool RemoveKeySHA256FromEntry(const std::string& key,
                              const FilePath& cache_path) {
  FilePath entry_file_path = cache_path.AppendASCII(
      disk_cache::simple_util::GetFilenameFromKeyAndFileIndex(key, 0));
  int flags = File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE;
  File entry_file(entry_file_path, flags);
  if (!entry_file.IsValid())
    return false;
  int64_t file_length = entry_file.GetLength();
  SimpleFileEOF eof_record;
  if (file_length < static_cast<int64_t>(sizeof(eof_record)))
    return false;
  if (!entry_file.ReadAndCheck(file_length - sizeof(eof_record),
                               base::byte_span_from_ref(eof_record))) {
    return false;
  }
  if (eof_record.final_magic_number != disk_cache::kSimpleFinalMagicNumber ||
      (eof_record.flags & SimpleFileEOF::FLAG_HAS_KEY_SHA256) !=
          SimpleFileEOF::FLAG_HAS_KEY_SHA256) {
    return false;
  }
  // Remove the key SHA256 flag, and rewrite the header on top of the
  // SHA256. Truncate the file afterwards, and we have an identical entry
  // lacking a key SHA256.
  eof_record.flags &= ~SimpleFileEOF::FLAG_HAS_KEY_SHA256;
  if (!entry_file.WriteAndCheck(
          file_length - sizeof(eof_record) - sizeof(net::SHA256HashValue),
          base::byte_span_from_ref(eof_record))) {
    return false;
  }
  if (!entry_file.SetLength(file_length - sizeof(net::SHA256HashValue))) {
    return false;
  }
  return true;
}

bool CorruptKeySHA256FromEntry(const std::string& key,
                               const base::FilePath& cache_path) {
  FilePath entry_file_path = cache_path.AppendASCII(
      disk_cache::simple_util::GetFilenameFromKeyAndFileIndex(key, 0));
  int flags = File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE;
  File entry_file(entry_file_path, flags);
  if (!entry_file.IsValid())
    return false;
  int64_t file_length = entry_file.GetLength();
  SimpleFileEOF eof_record;
  if (file_length < static_cast<int64_t>(sizeof(eof_record)))
    return false;
  if (!entry_file.ReadAndCheck(file_length - sizeof(eof_record),
                               base::byte_span_from_ref(eof_record))) {
    return false;
  }
  if (eof_record.final_magic_number != disk_cache::kSimpleFinalMagicNumber ||
      (eof_record.flags & SimpleFileEOF::FLAG_HAS_KEY_SHA256) !=
          SimpleFileEOF::FLAG_HAS_KEY_SHA256) {
    return false;
  }

  const char corrupt_data[] = "corrupt data";
  static_assert(sizeof(corrupt_data) <= sizeof(net::SHA256HashValue),
                "corrupt data should not be larger than a SHA-256");
  if (!entry_file.WriteAndCheck(
          file_length - sizeof(eof_record) - sizeof(net::SHA256HashValue),
          base::byte_span_with_nul_from_cstring(corrupt_data))) {
    return false;
  }
  return true;
}

bool CorruptStream0LengthFromEntry(const std::string& key,
                                   const base::FilePath& cache_path) {
  FilePath entry_file_path = cache_path.AppendASCII(
      disk_cache::simple_util::GetFilenameFromKeyAndFileIndex(key, 0));
  int flags = File::FLAG_OPEN | File::FLAG_READ | File::FLAG_WRITE;
  File entry_file(entry_file_path, flags);
  if (!entry_file.IsValid())
    return false;
  int64_t file_length = entry_file.GetLength();
  SimpleFileEOF eof_record;
  if (file_length < static_cast<int64_t>(sizeof(eof_record)))
    return false;
  if (!entry_file.ReadAndCheck(file_length - sizeof(eof_record),
                               base::byte_span_from_ref(eof_record))) {
    return false;
  }
  if (eof_record.final_magic_number != disk_cache::kSimpleFinalMagicNumber)
    return false;

  // Set the stream size to a clearly invalidly large value.
  eof_record.stream_size = std::numeric_limits<uint32_t>::max() - 50;
  if (!entry_file.WriteAndCheck(file_length - sizeof(eof_record),
                                base::byte_span_from_ref(eof_record))) {
    return false;
  }
  return true;
}

RecordedFileOp::RecordedFileOp() = default;
RecordedFileOp::RecordedFileOp(std::string filename,
                               Kind kind,
                               int64_t offset_or_length,
                               std::vector<uint8_t> data)
    : filename(std::move(filename)),
      kind(kind),
      offset_or_length(offset_or_length),
      data(std::move(data)) {}
RecordedFileOp::RecordedFileOp(const RecordedFileOp&) = default;
RecordedFileOp& RecordedFileOp::operator=(const RecordedFileOp&) = default;
RecordedFileOp::RecordedFileOp(RecordedFileOp&&) noexcept = default;
RecordedFileOp& RecordedFileOp::operator=(RecordedFileOp&&) noexcept = default;
RecordedFileOp::~RecordedFileOp() = default;

void PrintTo(const RecordedFileOp& op, std::ostream* os) {
  *os << "{filename=\"" << op.filename << "\", kind=";
  switch (op.kind) {
    case RecordedFileOp::Kind::kRead:
      *os << "kRead, offset=";
      break;
    case RecordedFileOp::Kind::kWrite:
      *os << "kWrite, offset=";
      break;
    case RecordedFileOp::Kind::kSetLength:
      *os << "kSetLength, length=";
      break;
  }
  *os << op.offset_or_length;
  if (op.kind == RecordedFileOp::Kind::kWrite) {
    *os << ", data.size()=" << op.data.size();
  }
  *os << "}";
}

RecordingFileOpsState::RecordingFileOpsState() = default;
RecordingFileOpsState::~RecordingFileOpsState() = default;

void RecordingFileOpsState::ClearOps() {
  base::AutoLock lock(lock_);
  ops_.clear();
  opened_names_.clear();
  deleted_names_.clear();
}

std::vector<RecordedFileOp> RecordingFileOpsState::TakeOps() {
  base::AutoLock lock(lock_);
  return std::exchange(ops_, {});
}

std::vector<std::string> RecordingFileOpsState::TakeOpenedNames() {
  base::AutoLock lock(lock_);
  return std::exchange(opened_names_, {});
}

std::vector<std::string> RecordingFileOpsState::TakeDeletedNames() {
  base::AutoLock lock(lock_);
  return std::exchange(deleted_names_, {});
}

void RecordingFileOpsState::SetFaultPredicate(FaultPredicate predicate,
                                              bool capture_snapshot) {
  base::AutoLock lock(lock_);
  fault_predicate_ = std::move(predicate);
  capture_snapshot_ = capture_snapshot;
  pre_fault_snapshot_.reset();
}

void RecordingFileOpsState::ClearFaultPredicate() {
  base::AutoLock lock(lock_);
  fault_predicate_.Reset();
  capture_snapshot_ = false;
}

std::optional<std::vector<uint8_t>>
RecordingFileOpsState::TakePreFaultSnapshot() {
  base::AutoLock lock(lock_);
  return std::exchange(pre_fault_snapshot_, {});
}

void RecordingFileOpsState::RecordOpen(const base::FilePath& path) {
  base::AutoLock lock(lock_);
  opened_names_.push_back(path.BaseName().MaybeAsASCII());
}

void RecordingFileOpsState::RecordDelete(const base::FilePath& path) {
  base::AutoLock lock(lock_);
  deleted_names_.push_back(path.BaseName().MaybeAsASCII());
}

void RecordingFileOpsState::RecordRead(std::string filename, int64_t offset) {
  base::AutoLock lock(lock_);
  RecordedFileOp op;
  op.filename = std::move(filename);
  op.kind = RecordedFileOp::Kind::kRead;
  op.offset_or_length = offset;
  ops_.push_back(std::move(op));
}

bool RecordingFileOpsState::RecordAndCheck(RecordedFileOp op,
                                           CacheFile* inner) {
  base::AutoLock lock(lock_);
  const bool should_fail = fault_predicate_ && fault_predicate_.Run(op);
  if (should_fail && capture_snapshot_) {
    capture_snapshot_ = false;
    EXPECT_TRUE(inner && inner->IsValid());
    if (inner && inner->IsValid()) {
      const int64_t length = inner->GetLength();
      EXPECT_GE(length, 0);
      if (length >= 0) {
        std::vector<uint8_t> bytes(static_cast<size_t>(length));
        if (inner->ReadAndCheck(0, bytes)) {
          pre_fault_snapshot_ = std::move(bytes);
        } else {
          ADD_FAILURE() << "Failed to capture pre-fault snapshot";
        }
      }
    }
  }
  ops_.push_back(std::move(op));
  return !should_fail;
}

RecordingFileOperationsFactory::RecordingFileOperationsFactory(
    scoped_refptr<RecordingFileOpsState> state)
    : state_(std::move(state)) {}

RecordingFileOperationsFactory::~RecordingFileOperationsFactory() = default;

std::unique_ptr<BackendFileOperations> RecordingFileOperationsFactory::Create(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  return std::make_unique<RecordingFileOperations>(state_);
}

std::unique_ptr<UnboundBackendFileOperations>
RecordingFileOperationsFactory::CreateUnbound() {
  return std::make_unique<UnboundRecordingFileOperations>(state_);
}

}  // namespace disk_cache::simple_util
