// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/disk_cache/blockfile/file.h"

#include <windows.h>

#include <limits.h>

#include <utility>

#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/message_loop/message_pump_for_io.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/task/current_thread.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/platform_thread.h"
#include "net/base/net_errors.h"
#include "net/disk_cache/disk_cache.h"

namespace disk_cache {

// Per-File ref-counted IOHandler for completion port notifications.
//
// Calls to Windows' `ReadFile()` and `WriteFile()` that complete synchronously
// still queue an IOCP completion packet for the operation's `MyOverlapped`.
// Destroying the `IOHandlerRegistration` before that packet is dequeued would
// cause `MessagePumpForIO` to ignore it and leak the `MyOverlapped`. To allow a
// `File` instance to be destroyed (closing its OS handles) after an async
// `Read()` or `Write()` completes synchronously but before the corresponding
// packet is pulled from the IOCP, each `File` has a separate
// `CompletionHandler` that bounds the lifetime of the file's registration with
// the pump's IOCP. Each I/O operation has a dedicated `MyOverlapped` that
// extends the lifetime of the file's `CompletionHandler` while its packet is
// outstanding, whereas only operations completing asynchronously continue to do
// so for the `File`.
class File::CompletionHandler final
    : public base::MessagePumpForIO::IOHandler,
      public base::RefCounted<CompletionHandler> {
 public:
  // Structure used for asynchronous operations.
  struct MyOverlapped {
    MyOverlapped(File* file,
                 scoped_refptr<CompletionHandler> completion_handler,
                 size_t offset,
                 FileIOCallback* callback)
        : file_(file),
          completion_handler_(std::move(completion_handler)),
          callback_(callback) {
      context_.GetOverlapped()->Offset = static_cast<DWORD>(offset);
    }
    ~MyOverlapped() = default;
    OVERLAPPED* overlapped() { return context_.GetOverlapped(); }

    base::MessagePumpForIO::IOContext context_;
    scoped_refptr<File> file_;
    scoped_refptr<CompletionHandler> completion_handler_;
    raw_ptr<FileIOCallback> callback_;
  };

  CompletionHandler() : base::MessagePumpForIO::IOHandler(FROM_HERE) {}

  CompletionHandler(const CompletionHandler&) = delete;
  CompletionHandler& operator=(const CompletionHandler&) = delete;

  bool Register(HANDLE file) {
    io_registration_ =
        base::CurrentIOThread::Get()->RegisterIOHandler(file, this);
    return static_cast<bool>(io_registration_);
  }

 private:
  friend class base::RefCounted<CompletionHandler>;
  ~CompletionHandler() override = default;

  // base::MessagePumpForIO::IOHandler:
  void OnIOCompleted(base::MessagePumpForIO::IOContext* context,
                     DWORD actual_bytes,
                     DWORD error) override {
    static_assert(offsetof(MyOverlapped, context_) == 0,
                  "should start with overlapped");
    // Defensively keep `this` alive until `OnIOCompleted()` returns, so
    // `delete data` cannot destroy `this` mid-method (guarding against future
    // changes after `delete data`).
    scoped_refptr<CompletionHandler> keep_alive(this);
    MyOverlapped* data = reinterpret_cast<MyOverlapped*>(context);

    if (error) {
      DCHECK(!actual_bytes);
      actual_bytes = static_cast<DWORD>(net::ERR_CACHE_READ_FAILURE);
    }

    // `callback_` may self delete while in `OnFileIOComplete`.
    if (data->callback_) {
      data->callback_.ExtractAsDangling()->OnFileIOComplete(
          static_cast<int>(actual_bytes));
    }

    delete data;
  }

  base::MessagePumpForIO::IOHandlerRegistration io_registration_;
};

File::File() : init_(false), mixed_(false) {}

File::File(bool mixed_mode) : init_(false), mixed_(mixed_mode) {}

File::File(base::File file)
    : init_(true), mixed_(true), sync_base_file_(std::move(file)) {}

bool File::Init(const base::FilePath& name) {
  DCHECK(!init_);
  if (init_)
    return false;

  DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  DWORD access = GENERIC_READ | GENERIC_WRITE | DELETE;
  // Open both handles and register the async handle before mutating members so
  // a failure partway through never leaves `File` valid without a registered
  // `completion_handler_`.
  base::File base_file(CreateFile(name.value().c_str(), access, sharing,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                                  nullptr));
  if (!base_file.IsValid()) {
    return false;
  }

  base::File sync_base_file(CreateFile(name.value().c_str(), access, sharing,
                                       nullptr, OPEN_EXISTING, 0, nullptr));
  if (!sync_base_file.IsValid()) {
    return false;
  }

  auto completion_handler = base::MakeRefCounted<CompletionHandler>();
  if (!completion_handler->Register(base_file.GetPlatformFile())) {
    return false;
  }

  base_file_ = std::move(base_file);
  sync_base_file_ = std::move(sync_base_file);
  completion_handler_ = std::move(completion_handler);
  init_ = true;
  return true;
}

bool File::IsValid() const {
  if (!init_)
    return false;
  return base_file_.IsValid() || sync_base_file_.IsValid();
}

bool File::Read(base::span<uint8_t> buffer, size_t offset) {
  DCHECK(init_);
  if (buffer.size() > ULONG_MAX || offset > LONG_MAX) {
    return false;
  }

  std::optional<size_t> ret = sync_base_file_.Read(offset, buffer);
  return ret == buffer.size();
}

bool File::Write(base::span<const uint8_t> buffer, size_t offset) {
  DCHECK(init_);
  if (buffer.size() > ULONG_MAX || offset > ULONG_MAX) {
    return false;
  }

  std::optional<size_t> ret = sync_base_file_.Write(offset, buffer);
  return ret == buffer.size();
}

bool File::Read(base::span<uint8_t> buffer,
                size_t offset,
                FileIOCallback* callback,
                bool* completed) {
  DCHECK(init_);
  if (!callback) {
    if (completed)
      *completed = true;
    return Read(buffer, offset);
  }

  if (buffer.size() > ULONG_MAX || offset > ULONG_MAX) {
    return false;
  }

  // Hold a reference to `this` via `MyOverlapped` while the async I/O is in
  // flight so the file handle stays open until the operation completes (cleared
  // below if `ReadFile()` completes synchronously).
  auto* data = new CompletionHandler::MyOverlapped(this, completion_handler_,
                                                   offset, callback);
  DWORD size = static_cast<DWORD>(buffer.size());

  DWORD actual;
  if (!ReadFile(base_file_.GetPlatformFile(), buffer.data(), size, &actual,
                data->overlapped())) {
    *completed = false;
    if (GetLastError() == ERROR_IO_PENDING)
      return true;
    delete data;
    return false;
  }

  // The operation completed already. We'll be called back anyway.
  *completed = (actual == size);
  DCHECK_EQ(size, actual);
  data->callback_ = nullptr;
  data->file_ = nullptr;  // There is no reason to hold on to this anymore.
  return *completed;
}

bool File::Write(base::span<const uint8_t> buffer,
                 size_t offset,
                 FileIOCallback* callback,
                 bool* completed) {
  DCHECK(init_);
  if (!callback) {
    if (completed)
      *completed = true;
    return Write(buffer, offset);
  }

  return AsyncWrite(buffer, offset, callback, completed);
}

File::~File() = default;

base::PlatformFile File::platform_file() const {
  DCHECK(init_);
  return base_file_.IsValid() ? base_file_.GetPlatformFile() :
                                sync_base_file_.GetPlatformFile();
}

bool File::AsyncWrite(base::span<const uint8_t> buffer,
                      size_t offset,
                      FileIOCallback* callback,
                      bool* completed) {
  DCHECK(init_);
  DCHECK(callback);
  DCHECK(completed);
  if (buffer.size() > ULONG_MAX || offset > ULONG_MAX) {
    return false;
  }

  auto* data = new CompletionHandler::MyOverlapped(this, completion_handler_,
                                                   offset, callback);
  DWORD size = static_cast<DWORD>(buffer.size());

  DWORD actual;
  if (!WriteFile(base_file_.GetPlatformFile(), buffer.data(), size, &actual,
                 data->overlapped())) {
    *completed = false;
    if (GetLastError() == ERROR_IO_PENDING)
      return true;
    delete data;
    return false;
  }

  // The operation completed already. We'll be called back anyway.
  *completed = (actual == size);
  DCHECK_EQ(size, actual);
  data->callback_ = nullptr;
  data->file_ = nullptr;  // There is no reason to hold on to this anymore.
  return *completed;
}

bool File::SetLength(size_t length) {
  DCHECK(init_);
  if (length > ULONG_MAX)
    return false;

  DWORD size = static_cast<DWORD>(length);
  HANDLE file = platform_file();
  if (INVALID_SET_FILE_POINTER ==
      SetFilePointer(file, size, nullptr, FILE_BEGIN))
    return false;

  return TRUE == SetEndOfFile(file);
}

size_t File::GetLength() {
  DCHECK(init_);
  LARGE_INTEGER size;
  HANDLE file = platform_file();
  if (!GetFileSizeEx(file, &size))
    return 0;
  if (size.HighPart)
    return ULONG_MAX;

  return static_cast<size_t>(size.LowPart);
}

// Static.
void File::WaitForPendingIOForTesting(int* num_pending_io) {
  // Spin on the burn-down count until the file IO completes.
  constexpr base::TimeDelta kMillisecond = base::Milliseconds(1);
  for (; *num_pending_io; base::PlatformThread::Sleep(kMillisecond)) {
    // This waits for callbacks running on worker threads.
    base::ThreadPoolInstance::Get()->FlushForTesting();  // IN-TEST
    // This waits for the "Reply" tasks running on the current MessageLoop.
    base::RunLoop().RunUntilIdle();
  }
}

// Static.
void File::DropPendingIO() {
}

}  // namespace disk_cache
