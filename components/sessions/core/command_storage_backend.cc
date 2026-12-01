// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sessions/core/command_storage_backend.h"

#include <stdint.h>

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/features.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/default_clock.h"
#include "build/build_config.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/sessions/core/session_constants.h"
#include "components/sessions/core/session_service_commands.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

namespace sessions {

namespace {

using SessionType = CommandStorageManager::SessionType;

// File version numbers:
// kFileVersion1 = 1; No longer supported. Used in production prior to commit
//   223e5cd on 2021-05-25.
// kEncryptedFileVersion = 2; No longer supported. Never used in production, but
//   possible prior to commit 223e5cd on 2021-05-25.
constexpr int32_t kFileVersionWithMarker = 3;
// kEncryptedFileVersionWithMarker = 4; Never used in production, but possible
//   from early 2021 through early 2026.
constexpr int32_t kFileVersionEncryptedWithOSCrypt = 5;
// NEXT_VERSION = 6

// The signature at the beginning of the file = SSNS (Sessions).
constexpr int32_t kFileSignature = 0x53534E53;

// The file header is the first bytes written to the file,
// and is used to identify the file as one written by us.
struct FileHeader {
  int32_t signature;
  int32_t version;
};

// See CommandStorageBackend for details.
const SessionCommand::id_type kInitialStateMarkerCommandId = 255;

base::FilePath::StringType TimestampToString(const base::Time time) {
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  return base::NumberToString(time.ToDeltaSinceWindowsEpoch().InMicroseconds());
#elif BUILDFLAG(IS_WIN)
  return base::NumberToWString(
      time.ToDeltaSinceWindowsEpoch().InMicroseconds());
#endif
}

base::FilePath::StringType GetSessionBaseName(SessionType type) {
  switch (type) {
    case SessionType::kAppRestore:
      return kAppSessionFileNamePrefix;
    case SessionType::kTabRestore:
      return kTabSessionFileNamePrefix;
    case SessionType::kSessionRestore:
      return kSessionFileNamePrefix;
  }
}

base::FilePath::StringType GetSessionFilename(
    SessionType type,
    const base::FilePath::StringType& timestamp_str) {
  return base::JoinString({GetSessionBaseName(type), timestamp_str},
                          kTimestampSeparator);
}

// Helper for UMA metrics.
std::string GetHistogramName(SessionType type,
                             bool encrypted,
                             std::string_view operation,
                             std::string_view slice,
                             std::string_view metric) {
  std::string_view session_type_str;
  switch (type) {
    case SessionType::kAppRestore:
      session_type_str = "AppRestore";
      break;
    case SessionType::kSessionRestore:
      session_type_str = "SessionRestore";
      break;
    case SessionType::kTabRestore:
      session_type_str = "TabRestore";
      break;
  }
  std::string_view encrypted_str = encrypted ? "Encrypted" : "Cleartext";
  std::vector<std::string_view> histogram_parts = {
      "Session", "CommandStorageBackend", session_type_str, encrypted_str,
      operation};
  if (!slice.empty()) {
    histogram_parts.push_back(slice);
  }
  histogram_parts.push_back(metric);
  return base::JoinString(histogram_parts, ".");
}

}  // namespace

// SessionFileReader ----------------------------------------------------------

// SessionFileReader is responsible for reading the set of SessionCommands that
// describe a Session back from a file. SessionFileRead does minimal error
// checking on the file (pretty much only that the header is valid).

class SessionFileReader {
 public:
  typedef sessions::SessionCommand::id_type id_type;
  typedef sessions::SessionCommand::size_type size_type;
  using ReadStatus = CommandStorageReadStatus;

  SessionFileReader(const SessionFileReader&) = delete;
  SessionFileReader& operator=(const SessionFileReader&) = delete;

  // Returns true if the header is valid. If false, the file does not contain
  // a valid sessions file.
  static bool IsHeaderValidForTest(const base::FilePath& path) {
    // The header of the file is not encrypted.
    SessionFileReader reader(path, /*encryptor=*/nullptr);
    return reader.IsHeaderValid();
  }

  static ReadStatus GetMarkerStatus(
      const base::FilePath& path,
      scoped_refptr<os_crypt_async::Encryptor> encryptor) {
    SessionFileReader reader(path, encryptor);
    if (!reader.IsHeaderValid()) {
      return reader.read_status_;
    }
    return reader.ReadToMarker();
  }

  struct ReadResult {
    // This struct is different from CommandStorageBackend::ReadCommandsResult
    // in that it also contains an indication of what type of error occurred.
    // This is useful for reporting and debugging.
    std::vector<std::unique_ptr<sessions::SessionCommand>> commands;
    CommandStorageReadStatus status = ReadStatus::kUnknown;
  };

  // Reads the state of commands from the specified file.
  static ReadResult Read(const base::FilePath& path,
                         scoped_refptr<os_crypt_async::Encryptor> encryptor) {
    SessionFileReader reader(path, std::move(encryptor));
    return reader.Read();
  }

 private:
  SessionFileReader(const base::FilePath& path,
                    scoped_refptr<os_crypt_async::Encryptor> encryptor)
      : buffer_(CommandStorageBackend::kFileReadBufferSize, 0),
        encryptor_(encryptor) {
    file_ = std::make_unique<base::File>(
        path, base::File::FLAG_OPEN | base::File::FLAG_READ);
    read_status_ = ReadHeader();
    DCHECK_NE(read_status_, ReadStatus::kUnknown);
  }

  // Returns true if the file has a valid header and a supported version.
  bool IsHeaderValid() const {
    return read_status_ == ReadStatus::kSuccess &&
           (version_ == kFileVersionWithMarker ||
            version_ == kFileVersionEncryptedWithOSCrypt);
  }

  // Reads the contents of the file specified in the constructor.
  ReadResult Read();

  // Parses the header.
  ReadStatus ReadHeader();

  // Reads commands until the marker is found, or no more commands.
  ReadStatus ReadToMarker();

  // Reads a single command. If the command returned in the structure is empty,
  // there are no more commands.
  ReadResult ReadCommand();

  // Creates a command from the previously written value.
  std::unique_ptr<sessions::SessionCommand> CreateCommand(
      base::span<const uint8_t> data);

  // Shifts the unused portion of buffer_ to the beginning and fills the
  // remaining portion with data from the file. Returns false if the buffer
  // couldn't be filled or there was an error reading the file.
  bool FillBuffer();

  // Returns the read (but not yet processed) data in the buffer.
  base::span<const uint8_t> GetBufferedData() const {
    return base::span(buffer_).subspan(buffer_position_, available_count_);
  }

  // Returns the first `count` bytes of the buffered data and updates the buffer
  // position and available count accordingly.
  base::span<const uint8_t> ConsumeBufferedData(size_t count) {
    const base::span<const uint8_t> data = GetBufferedData().first(count);
    available_count_ -= data.size();
    buffer_position_ += data.size();
    return data;
  }

  ReadStatus read_status_ = ReadStatus::kUnknown;

  // As we read from the file, data goes here.
  std::vector<uint8_t> buffer_;

  // The file.
  std::unique_ptr<base::File> file_;

  // The number of bytes successfully read from `file_`.
  int bytes_read_ = 0;

  // Position in buffer_ of the data.
  size_t buffer_position_ = 0;

  // Number of available bytes; relative to buffer_position_.
  size_t available_count_ = 0;

  bool did_check_header_ = false;

  // This encryptor is owned by the caller (CommandStorageBackend).
  scoped_refptr<os_crypt_async::Encryptor> encryptor_;

  // The version the file was written with. Should only be used if
  // IsHeaderValid() returns true.
  int32_t version_ = 0;
};

SessionFileReader::ReadResult SessionFileReader::Read() {
  if (!IsHeaderValid()) {
    DCHECK_NE(read_status_, ReadStatus::kUnknown);
    return {{}, read_status_};
  }

  ReadResult full_result;  // All commands that were successfully read.
  ReadResult next_result = ReadCommand();
  for (; !next_result.commands.empty(); next_result = ReadCommand()) {
    if (next_result.commands.front()->id() != kInitialStateMarkerCommandId) {
      full_result.commands.push_back(std::move(next_result.commands.front()));
    }
  }

  LOG_IF(ERROR, IsCommandStorageReadError(next_result.status))
      << "Commands successfully read before error: "
      << full_result.commands.size()
      << ", bytes successfully read from file before error: " << bytes_read_;

  full_result.status = next_result.status;
  DCHECK_NE(full_result.status, ReadStatus::kUnknown);
  return full_result;
}

CommandStorageReadStatus SessionFileReader::ReadHeader() {
  // This function advances |file| and should only be called once.
  DCHECK(!did_check_header_);
  did_check_header_ = true;

  if (!file_->IsValid()) {
    // It's unclear how this would occur - a bug in FindLastSessionFile or
    // GetSessionFilesSortedByReverseTimestamp?
    return ReadStatus::kFileInvalid;
  }
  FileHeader header;
  CHECK_EQ(0, bytes_read_);
  std::optional<size_t> read_count =
      file_->ReadAtCurrentPos(base::byte_span_from_ref(header));
  if (!read_count) {
    VLOG(1) << "SessionFileReader::ReadHeader, failed to read header. "
               "Attempted to read "
            << sizeof(header)
            << " bytes into buffer but encountered file read error: "
            << base::File::ErrorToString(base::File::GetLastFileError());
    return ReadStatus::kFileInvalid;
  }
  if (*read_count == 0) {
    return ReadStatus::kFileEmpty;
  }
  if (*read_count != sizeof(header) || header.signature != kFileSignature) {
    VLOG(1) << "SessionFileReader::ReadHeader, failed to read header. "
               "Attempted to read "
            << sizeof(header) << " bytes into buffer but got " << *read_count
            << " bytes instead.";
    return ReadStatus::kInvalidHeader;
  }
  bytes_read_ += *read_count;
  version_ = header.version;
  switch (version_) {
    case kFileVersionWithMarker:
      return ReadStatus::kSuccess;
    case kFileVersionEncryptedWithOSCrypt:
      return encryptor_ ? ReadStatus::kSuccess
                        : ReadStatus::kUnsupportedVersion;
    default:
      // Older versions are no longer supported - see the comments above the
      // `kFileVersionWithMarker` constant for details.
      return ReadStatus::kUnsupportedVersion;
  }
}

CommandStorageReadStatus SessionFileReader::ReadToMarker() {
  // It's expected this is only called if the marker is supported.
  DCHECK(IsHeaderValid());

  ReadResult result = ReadCommand();
  for (; !result.commands.empty(); result = ReadCommand()) {
    if (result.commands.front()->id() == kInitialStateMarkerCommandId) {
      return ReadStatus::kSuccess;
    }
  }

  return IsCommandStorageReadError(result.status) ? result.status
                                                  : ReadStatus::kFileInvalid;
}

SessionFileReader::ReadResult SessionFileReader::ReadCommand() {
  SessionFileReader::ReadResult result;
  bool encrypted = version_ == kFileVersionEncryptedWithOSCrypt;
  if (encrypted) {
    if (!encryptor_) {
      // This condition is also checked in ReadHeader(), so unlikely to occur.
      result.status = ReadStatus::kUnsupportedVersion;
      return result;
    }
    if (!encryptor_->IsDecryptionAvailable()) {
      result.status = ReadStatus::kDecryptionUnavailable;
      return result;
    }
  }

  std::optional<size_t> total_size =
      SessionCommand::GetSerializedSize(GetBufferedData(), encrypted);

  // Make sure there is enough in the buffer for the size of the next command.
  if (!total_size) {
    if (!FillBuffer()) {
      if (available_count_ == 0) {
        result.status = ReadStatus::kSuccess;
      } else {
        result.status = ReadStatus::kInvalidCommand;
      }
      return result;
    }
    total_size =
        SessionCommand::GetSerializedSize(GetBufferedData(), encrypted);
    if (!total_size) {
      VLOG(1) << "SessionFileReader::ReadCommand, file incomplete";
      // Still couldn't read a valid size for the command, assume write was
      // incomplete and return null.
      result.status = ReadStatus::kInvalidCommand;
      return result;
    }
  }

  // Make sure buffer has the complete contents of the command.
  if (*total_size > available_count_) {
    if (*total_size > buffer_.size()) {
      buffer_.resize((*total_size / 1024 + 1) * 1024, 0);
    }
    if (!FillBuffer() || *total_size > available_count_) {
      // Again, assume the file was ok, and just the last chunk was lost.
      VLOG(1) << "SessionFileReader::ReadCommand, last chunk lost";
      result.status = ReadStatus::kInvalidCommand;
      return result;
    }
  }
  std::unique_ptr<SessionCommand> command = SessionCommand::Deserialize(
      ConsumeBufferedData(*total_size), encrypted ? encryptor_.get() : nullptr);
  if (!command) {
    if (encrypted && encryptor_ && !encryptor_->IsDecryptionAvailable()) {
      result.status = ReadStatus::kDecryptionUnavailable;
    } else {
      result.status = ReadStatus::kInvalidCommand;
    }
    return result;
  }
  result.commands.push_back(std::move(command));
  result.status = ReadStatus::kSuccess;
  return result;
}

bool SessionFileReader::FillBuffer() {
  if (available_count_ > 0 && buffer_position_ > 0) {
    // Shift buffer to beginning.
    base::span(buffer_).copy_prefix_from(
        base::span(buffer_).subspan(buffer_position_, available_count_));
  }
  buffer_position_ = 0;
  DCHECK(buffer_position_ + available_count_ < buffer_.size());
  base::span<uint8_t> buffer_subspan =
      base::span(buffer_).subspan(available_count_);
  const std::optional<size_t> read_count =
      file_->ReadAtCurrentPos(buffer_subspan);
  if (!read_count) {
    VLOG(1) << "SessionFileReader::FillBuffer, failed to read header. "
               "Attempted to read "
            << buffer_subspan.size()
            << " bytes into buffer but encountered file read error: "
            << base::File::ErrorToString(base::File::GetLastFileError())
            << "\nRead " << bytes_read_
            << " bytes successfully from file before error.";
    return false;
  }
  if (read_count == 0) {
    return false;
  }
  bytes_read_ += *read_count;
  available_count_ += *read_count;
  return true;
}

CommandStorageBackend::ReadCommandsResult::ReadCommandsResult() = default;
CommandStorageBackend::ReadCommandsResult::ReadCommandsResult(
    CommandStorageBackend::ReadCommandsResult&& other) = default;
CommandStorageBackend::ReadCommandsResult&
CommandStorageBackend::ReadCommandsResult::operator=(
    CommandStorageBackend::ReadCommandsResult&& other) = default;
CommandStorageBackend::ReadCommandsResult::~ReadCommandsResult() = default;

// CommandStorageBackend
// -------------------------------------------------------------

CommandStorageBackend::OpenFile::OpenFile() = default;
CommandStorageBackend::OpenFile::~OpenFile() = default;

// static
const int CommandStorageBackend::kFileReadBufferSize = 1024;

CommandStorageBackend::CommandStorageBackend(
    scoped_refptr<base::SequencedTaskRunner> owning_task_runner,
    const base::FilePath& path,
    SessionType type,
    scoped_refptr<os_crypt_async::Encryptor> encryptor,
    base::Clock* clock)
    : RefCountedDeleteOnSequence(owning_task_runner),
      type_(type),
      supplied_path_(path),
      callback_task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()),
      clock_(clock ? clock : base::DefaultClock::GetInstance()),
      encryptor_(std::move(encryptor)) {
  // This is invoked on the main thread, don't do file access here.
}

// static
bool CommandStorageBackend::IsValidFileForTest(const base::FilePath& path) {
  return SessionFileReader::IsHeaderValidForTest(path);
}

void CommandStorageBackend::AppendCommands(
    std::vector<std::unique_ptr<SessionCommand>> commands,
    bool truncate,
    base::OnceClosure error_callback) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitIfNecessary();

  // `kInitialStateMarkerCommandId` is reserved for use by this class.
#if DCHECK_IS_ON()
  for (const auto& command : commands) {
    DCHECK_NE(kInitialStateMarkerCommandId, command->id());
  }
#endif

  // The consumer must call this with `truncate` set to true to indicate the
  // initial state has been supplied. To do otherwise would mean the file never
  // contains the marker, and would not be considered
  // valid. This includes first time through.
  if (!truncate && !open_file_) {
    return;
  }

  if (truncate) {
    CloseFile();
    commands.push_back(
        std::make_unique<SessionCommand>(kInitialStateMarkerCommandId, 0));
  }

  // Make sure and check `open_file_`, if opening the file failed `open_file_`
  // will be null.
  if (truncate || !open_file_) {
    TruncateOrOpenFile();
  }

  // Check `open_file_` again as TruncateOrOpenFile() may fail.
  WriteStatus status = WriteStatus::kUnknown;
  if (open_file_) {
    status = AppendCommandsToFile(open_file_->file.get(), commands);
    if (IsError(status)) {
      CloseFile();
    }
  }

  if (truncate && open_file_) {
    // When `truncate` is true, a new file should be created, which means
    // `did_write_marker` should be false.
    DCHECK(!open_file_->did_write_marker);
    open_file_->did_write_marker = true;
    if (second_to_last_path_with_valid_marker_) {
      // `last_or_current_path_with_valid_marker_` is only set after a
      // truncation, which signals a new path should be used and that the two
      // paths should not be equal (TruncateOrOpenFile() assigns a new path
      // every time it's called).
      CHECK_NE(*second_to_last_path_with_valid_marker_, open_file_->path);
      base::DeleteFile(*second_to_last_path_with_valid_marker_);
    }
    second_to_last_path_with_valid_marker_ =
        std::move(last_or_current_path_with_valid_marker_);
    last_or_current_path_with_valid_marker_ = open_file_->path;
  }

  if (!open_file_ && status == WriteStatus::kUnknown) {
    // Note that `IsError()` is true for `kUnknown`, so this cannot test
    // `!IsError(status)`: that would leave `status` as `kUnknown` and trip the
    // DCHECK below whenever the file could not be opened.
    status = WriteStatus::kFileNotOpened;
  }
  DCHECK_NE(status, WriteStatus::kUnknown);

  std::string_view slice = truncate ? "Truncate" : "Append";
  base::UmaHistogramEnumeration(
      GetHistogramName("AppendCommands", slice, "Status"), status);
  base::UmaHistogramTimes(GetHistogramName("AppendCommands", slice, "Duration"),
                          base::TimeTicks::Now() - start_time);
  if (open_file_) {
    int64_t file_size = open_file_->file->GetLength();
    if (file_size >= 0) {
      base::UmaHistogramCounts10M(
          GetHistogramName("AppendCommands", slice, "FileSize"), file_size);
    }
  }

  if (IsError(status) && error_callback) {
    callback_task_runner_->PostTask(FROM_HERE, std::move(error_callback));
  }
}

// static
bool CommandStorageBackend::TimestampFromPath(const base::FilePath& path,
                                              base::Time& timestamp_result) {
  auto parts =
      base::SplitString(path.BaseName().value(), kTimestampSeparator,
                        base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (parts.size() != 2u) {
    return false;
  }

  int64_t result = 0u;
  if (!base::StringToInt64(parts[1], &result)) {
    return false;
  }

  timestamp_result =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(result));
  return true;
}

CommandStorageBackend::ReadCommandsResult
CommandStorageBackend::ReadLastSessionCommands() {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitIfNecessary();

  SessionFileReader::ReadResult read_result;
  if (last_session_info_) {
    VLOG(1) << "CommandStorageBackend::ReadLastSessionCommands, reading from: "
            << last_session_info_->path << " encrypted: " << is_encrypted();
    read_result =
        SessionFileReader::Read(last_session_info_->path, encryptor_.get());
  } else {
    read_result.status = last_session_info_.error();
  }

  base::UmaHistogramEnumeration(
      GetHistogramName("ReadLastSessionCommands", "", "Status"),
      read_result.status);
  base::UmaHistogramTimes(
      GetHistogramName("ReadLastSessionCommands", "", "Duration"),
      base::TimeTicks::Now() - start_time);

  CommandStorageBackend::ReadCommandsResult result;
  result.commands = std::move(read_result.commands);
  result.status = read_result.status;
  return result;
}

void CommandStorageBackend::DeleteLastSession() {
  InitIfNecessary();
  if (last_session_info_) {
    VLOG(1)
        << "CommandStorageBackend::DeleteLastSession, deleting session file: "
        << last_session_info_->path;
    base::DeleteFile(last_session_info_->path);
  }
  last_session_info_ = base::unexpected(CommandStorageReadStatus::kNoFile);
}

void CommandStorageBackend::MoveCurrentSessionToLastSession() {
  InitIfNecessary();
  CloseFile();
  DeleteLastSession();

  // Move current session to last.
  if (last_or_current_path_with_valid_marker_) {
    last_session_info_ =
        SessionInfo{*last_or_current_path_with_valid_marker_, timestamp_};
    last_or_current_path_with_valid_marker_.reset();
  } else {
    last_session_info_ = base::unexpected(CommandStorageReadStatus::kNoFile);
  }
  VLOG(1) << "CommandStorageBackend::MoveCurrentSessionToLastSession, moved "
             "current session to: "
          << (last_session_info_ ? last_session_info_->path : base::FilePath());

  TruncateOrOpenFile();
}

void CommandStorageBackend::ForceAppendCommandsToFailForTesting() {
  force_write_status_for_testing_ = WriteStatus::kFileWriteError;
}

void CommandStorageBackend::ForceAppendCommandsToFailForTesting(
    WriteStatus status) {
  force_write_status_for_testing_ = status;
}

CommandStorageBackend::WriteStatus CommandStorageBackend::AppendCommandsToFile(
    base::File* file,
    const std::vector<std::unique_ptr<sessions::SessionCommand>>& commands) {
  using WriteStatus = CommandStorageBackend::WriteStatus;
  if (force_write_status_for_testing_ != WriteStatus::kUnknown) {
    WriteStatus status = force_write_status_for_testing_;
    force_write_status_for_testing_ = WriteStatus::kUnknown;
    return status;
  }

  for (auto& command : commands) {
    WriteStatus status = AppendCommandToFile(file, *(command.get()));
    DCHECK_NE(status, WriteStatus::kUnknown);
    if (IsError(status)) {
      return status;
    }
    commands_written_++;
  }
  return WriteStatus::kSuccess;
}

CommandStorageBackend::~CommandStorageBackend() = default;

void CommandStorageBackend::InitIfNecessary() {
  if (inited_) {
    return;
  }

  inited_ = true;
  base::CreateDirectory(supplied_path_.Append(
      is_encrypted() ? kEncryptedSessionsDirectory : kSessionsDirectory));

  // TODO(sky): this is expensive. See if it can be delayed.
  last_session_info_ = FindLastSessionFile();

  // Best effort delete all sessions except the current & last.
  DeleteLastSessionFiles();
}

// static
base::FilePath CommandStorageBackend::GetFilePath(const SessionType type,
                                                  const base::FilePath& path,
                                                  base::Time time,
                                                  bool encrypted) {
  return path
      .Append(encrypted ? kEncryptedSessionsDirectory : kSessionsDirectory)
      .Append(GetSessionFilename(type, TimestampToString(time)));
}

void CommandStorageBackend::CloseFile() {
  if (!open_file_) {
    return;
  }

  // Close the file first, so that if we delete the file we won't have it open
  // for writing (which may cause deletion to fail).
  open_file_->file.reset();

  // If a marker wasn't written, no need to keep the current file.
  if (!open_file_->did_write_marker) {
    base::DeleteFile(open_file_->path);
  }

  open_file_.reset();
}

void CommandStorageBackend::TruncateOrOpenFile() {
  DCHECK(inited_);
  CloseFile();
  DCHECK(!open_file_);
  base::Time new_timestamp = clock_->Now();
  if (last_session_info_) {
    // Ensure that the last session's timestamp is before the current file's.
    // This might not be true if the system clock has changed.
    if (last_session_info_->timestamp > new_timestamp) {
      new_timestamp = last_session_info_->timestamp + base::Microseconds(1);
    }
  }
  // Ensure we don't reuse the timestamp, and that it's always increasing. If
  // we didn't do this, and the clock time goes backwards, we could potentially
  // reuse a filepath, resulting in writing on top of an existing file.
  if (new_timestamp <= timestamp_) {
    new_timestamp = timestamp_ + base::Microseconds(1);
  }
  timestamp_ = new_timestamp;
  std::unique_ptr<OpenFile> open_file = std::make_unique<OpenFile>();
  open_file->path =
      GetFilePath(type_, supplied_path_, timestamp_, is_encrypted());
  open_file->file = OpenAndWriteHeader(open_file->path);
  if (open_file->file) {
    open_file_ = std::move(open_file);
  }
  commands_written_ = 0;
}

std::unique_ptr<base::File> CommandStorageBackend::OpenAndWriteHeader(
    const base::FilePath& path) const {
  DCHECK(!path.empty());
  std::unique_ptr<base::File> file = std::make_unique<base::File>(
      path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE |
                base::File::FLAG_WIN_EXCLUSIVE_WRITE |
                base::File::FLAG_WIN_EXCLUSIVE_READ);
  if (!file->IsValid()) {
    return nullptr;
  }
  FileHeader header;
  header.signature = kFileSignature;
  header.version = is_encrypted() ? kFileVersionEncryptedWithOSCrypt
                                  : kFileVersionWithMarker;
  if (!file->WriteAtCurrentPosAndCheck(base::byte_span_from_ref(header))) {
    return nullptr;
  }
  return file;
}

CommandStorageBackend::WriteStatus CommandStorageBackend::AppendCommandToFile(
    base::File* file,
    const sessions::SessionCommand& command) {
  using WriteStatus = CommandStorageBackend::WriteStatus;
  const std::vector<uint8_t> serialized = command.Serialize(encryptor_.get());
  if (serialized.empty()) {
    if (encryptor_ && !encryptor_->IsEncryptionAvailable()) {
      return WriteStatus::kEncryptionUnavailable;
    }
    return WriteStatus::kSerializationError;
  }
  if (!file->WriteAtCurrentPosAndCheck(serialized)) {
    DVLOG(1) << "error writing";
    return WriteStatus::kFileWriteError;
  }
  if (command.contents().size() > SessionCommand::kMaxContentSize) {
    base::UmaHistogramSparse(
        GetHistogramName("AppendCommands", "", "TruncatedCommandId"),
        command.id());
  }
  return WriteStatus::kSuccess;
}

base::expected<CommandStorageBackend::SessionInfo, CommandStorageReadStatus>
CommandStorageBackend::FindLastSessionFile() const {
  // Determine the session with the most recent timestamp. This is called
  // at startup, before a file has been opened for writing.
  DCHECK(!open_file_);
  int files_read = 0;
  CommandStorageReadStatus invalid_file_status =
      CommandStorageReadStatus::kNoFile;
  for (const SessionInfo& session : GetSessionFilesSortedByReverseTimestamp()) {
    ++files_read;
    const CommandStorageReadStatus marker_status =
        SessionFileReader::GetMarkerStatus(session.path, encryptor_.get());
    if (marker_status == CommandStorageReadStatus::kSuccess) {
      base::UmaHistogramCounts100(
          GetHistogramName("FindLastSessionFile", "Found", "FilesRead"),
          files_read);
      return session;
    }
    if (invalid_file_status == CommandStorageReadStatus::kNoFile) {
      invalid_file_status = marker_status;
    }
  }
  base::UmaHistogramCounts100(
      GetHistogramName("FindLastSessionFile", "NotFound", "FilesRead"),
      files_read);
  return base::unexpected(invalid_file_status);
}

void CommandStorageBackend::DeleteLastSessionFiles() const {
  // Delete session files whose paths do not match the last session path. This
  // is called at startup, before a file has been opened for writing.
  DCHECK(!open_file_);
  for (const SessionInfo& session : GetSessionFilesSortedByReverseTimestamp()) {
    if (!last_session_info_ || session.path != last_session_info_->path) {
      base::DeleteFile(session.path);
    }
  }
}

// static
std::vector<CommandStorageBackend::SessionInfo>
CommandStorageBackend::GetSessionFilesSortedByReverseTimestamp(
    const base::FilePath& path,
    SessionType type,
    bool encrypted) {
  std::vector<SessionInfo> sessions;
  base::FileEnumerator file_enum(
      path.Append(encrypted ? kEncryptedSessionsDirectory : kSessionsDirectory),
      false, base::FileEnumerator::FILES,
      GetSessionFilename(type, FILE_PATH_LITERAL("*")));
  for (base::FilePath name = file_enum.Next(); !name.empty();
       name = file_enum.Next()) {
    base::Time file_time;
    if (TimestampFromPath(name, file_time)) {
      sessions.push_back(SessionInfo{name, file_time});
    }
  }
  std::sort(sessions.begin(), sessions.end(), CompareSessionInfoTimestamps);
  return sessions;
}

std::string CommandStorageBackend::GetHistogramNameForTesting(
    CommandStorageManager::SessionType type,
    bool encrypted,
    std::string_view operation,
    std::string_view slice,
    std::string_view metric) {
  return sessions::GetHistogramName(type, encrypted, operation, slice, metric);
}

std::string CommandStorageBackend::GetHistogramName(
    std::string_view operation,
    std::string_view slice,
    std::string_view metric) const {
  return sessions::GetHistogramName(type_, is_encrypted(), operation, slice,
                                    metric);
}

}  // namespace sessions
