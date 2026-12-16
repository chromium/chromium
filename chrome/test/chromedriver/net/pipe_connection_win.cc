// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/net/pipe_connection_win.h"

#include <windows.h>

#include <io.h>
#include <stdlib.h>

#include <list>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/synchronization/atomic_flag.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "chrome/test/chromedriver/net/cdp_session_demux.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "net/base/io_buffer.h"

namespace {

const size_t kWritePacketSize = 1 << 16;
const int kMinReadBufferCapacity = 4096;
const int kMaxReadBufferCapacity = 100 * 1024 * 1024;  // 100Mb

// The interval between two attempts to cancel the pipe operation of a pipe
// thread during the shutdown.
constexpr base::TimeDelta kCancelIoRetryInterval = base::Milliseconds(10);

// Cancels the synchronous pipe operation of the thread of `task_runner` and
// waits until that thread is idle. Then the thread can run the deletion task
// of `pipe_io`. `pipe_io` is a PipeReader or a PipeWriter that has its
// shutdown flag set.
//
// CancelIoEx() cancels only an operation that is already pending. The pipe
// thread can start one more ReadFile() or WriteFile() call after it reads the
// shutdown flag and before this function calls CancelIoEx(). That call can
// block forever. Therefore this function repeats the cancellation until the
// pipe thread runs the task that signals `idle`. The pipe thread starts no
// pipe operation after that task, because it reads the shutdown flag before
// each ReadFile() or WriteFile() call.
//
// The session thread does not close the pipe handle. CloseHandle() blocks
// while a different thread has a pending synchronous operation for the handle.
// The pipe thread closes the handle when it deletes `pipe_io`.
template <typename PipeIo>
void CancelIoUntilIdle(base::SingleThreadTaskRunner* task_runner,
                       PipeIo* pipe_io) {
  base::WaitableEvent idle{base::WaitableEvent::ResetPolicy::MANUAL,
                           base::WaitableEvent::InitialState::NOT_SIGNALED};
  // base::Unretained is safe: this function returns only after the task ran.
  if (!task_runner->PostTask(FROM_HERE,
                             base::BindOnce(&base::WaitableEvent::Signal,
                                            base::Unretained(&idle)))) {
    return;
  }
  do {
    pipe_io->CancelPendingIo();
  } while (!idle.TimedWait(kCancelIoRetryInterval));
}

}  // namespace

class PipeReader {
 public:
  explicit PipeReader(base::WeakPtr<PipeConnectionWin> pipe_connection)
      : pipe_connection_(std::move(pipe_connection)),
        owning_sequence_(base::SequencedTaskRunner::GetCurrentDefault()),
        read_buffer_(base::MakeRefCounted<net::GrowableIOBuffer>()),
        thread_(std::make_unique<base::Thread>("PipeConnectionWinReadThread")) {
    DETACH_FROM_THREAD(io_thread_checker_);
    read_buffer_->SetCapacity(kMinReadBufferCapacity);
    // base::Unretained is safe: Shutdown() detaches the handle before the
    // destruction of this object.
    abort_handle_ = base::MakeRefCounted<ReceiveAbortHandle>(
        base::BindRepeating(&PipeReader::Abort, base::Unretained(this)));
  }

  ~PipeReader() = default;

  void RegisterCdpSessionHandler(std::string cdp_session_id,
                                 SyncWebSocket::MessageCallback callback) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    demux_.RegisterHandler(std::move(cdp_session_id), std::move(callback));
  }

  void UnregisterCdpSessionHandler(const std::string& cdp_session_id) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    demux_.UnregisterHandler(cdp_session_id);
  }

  // Thread-safe. Sets the closed flag and wakes ReceiveNextMessage().
  void Abort() {
    base::AutoLock lock(lock_);
    aborted_ = true;
    on_update_event_.Signal();
  }

  base::RepeatingClosure GetAbortCallback() {
    return abort_handle_->GetCallback();
  }

  bool Start(base::ScopedPlatformFile read_file) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    base::Thread::Options options;
    options.message_pump_type = base::MessagePumpType::IO;
    is_connected_ = true;
    read_file_ = std::move(read_file);
    if (!thread_->StartWithOptions(std::move(options))) {
      is_connected_ = false;
      // After a failed start, base::Thread still returns a task runner, but
      // no thread runs its tasks. Delete the object, so that the other
      // methods find no thread and do not wait for a posted task.
      thread_.reset();
      return false;
    }
    thread_->task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&PipeReader::ReadLoopOnIOThread,
                                  base::Unretained(this)));
    return true;
  }

  bool IsConnected() const {
    base::AutoLock lock(lock_);
    return is_connected_ && !aborted_;
  }

  void SetNotificationCallback(base::RepeatingClosure callback) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    base::AutoLock lock(lock_);
    notify_ = std::move(callback);
  }

  bool HasNextMessage() const {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    base::AutoLock lock(lock_);
    return !aborted_ && !received_queue_.empty();
  }

  SyncWebSocket::StatusCode ReceiveNextMessage(std::string* message,
                                               const Timeout& timeout) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    base::AutoLock lock(lock_);
    while (received_queue_.empty() && is_connected_ && !aborted_) {
      base::TimeDelta next_wait = timeout.GetRemainingTime();
      if (next_wait <= base::TimeDelta()) {
        return SyncWebSocket::StatusCode::kTimeout;
      }
      on_update_event_.TimedWait(next_wait);
    }
    if (aborted_) {
      return SyncWebSocket::StatusCode::kDisconnected;
    }
    if (!received_queue_.empty()) {
      *message = received_queue_.front();
      received_queue_.pop_front();
      return SyncWebSocket::StatusCode::kOk;
    }
    DCHECK(!is_connected_);
    return SyncWebSocket::StatusCode::kDisconnected;
  }

  void ReadLoopOnIOThread() {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
    while (true) {
      if (read_buffer_->RemainingCapacity() == 0) {
        if (read_buffer_->capacity() >= kMaxReadBufferCapacity) {
          VLOG(logging::LOGGING_ERROR)
              << "Connection closed, not enough capacity";
          break;
        }
        read_buffer_->SetCapacity(2 * read_buffer_->capacity());
      }

      size_t bytes_read = ReadBytes(read_buffer_->data(),
                                    read_buffer_->RemainingCapacity(), false);
      if (!bytes_read) {
        break;
      }
      const auto old_offset =
          base::checked_cast<size_t>(read_buffer_->offset());
      const size_t new_offset =
          base::CheckAdd(old_offset, bytes_read).ValueOrDie();
      read_buffer_->set_offset(base::checked_cast<int>(new_offset));

      // Go over the last read chunk, look for \0, extract messages.
      size_t offset = 0;
      for (size_t i = old_offset; i < new_offset; ++i) {
        if (read_buffer_->everything()[i] == '\0') {
          OnMessageReceivedOnIOThread(
              std::string(base::as_string_view(read_buffer_->everything())
                              .substr(offset, i - offset)));
          offset = i + 1;
        }
      }
      if (offset) {
        base::span<const uint8_t> subspan =
            read_buffer_->span_before_offset().subspan(offset);
        read_buffer_->everything().copy_prefix_from(subspan);
        read_buffer_->set_offset(subspan.size());
        int new_capacity = std::max(
            kMinReadBufferCapacity,
            std::min(read_buffer_->offset() * 2, read_buffer_->capacity()));
        if (new_capacity != read_buffer_->capacity()) {
          read_buffer_->SetCapacity(new_capacity);
        }
      }
    }
    owning_sequence_->PostTask(
        FROM_HERE,
        base::BindOnce(&PipeConnectionWin::Shutdown, pipe_connection_));
  }

  size_t ReadBytes(char* buffer, size_t size, bool exact_size) {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
    size_t bytes_read = 0;
    base::PlatformFile file = base::kInvalidPlatformFile;
    {
      base::AutoLock lock(lock_);
      file = read_file_.get();
    }
    while (bytes_read < size) {
      // Do not start a new read after the start of the shutdown.
      if (shutting_down_.IsSet()) {
        return 0;
      }
      DWORD size_read = 0;
      bool had_error = !ReadFile(file, UNSAFE_TODO(buffer + bytes_read),
                                 size - bytes_read, &size_read, nullptr);
      if (had_error) {
        if (!shutting_down_.IsSet()) {
          VLOG(logging::LOGGING_ERROR)
              << "Connection terminated while reading from pipe";
          base::AutoLock lock(lock_);
          is_connected_ = false;
          on_update_event_.Signal();
        }
        return 0;
      }
      bytes_read += size_read;
      if (!exact_size) {
        break;
      }
    }
    return bytes_read;
  }

  void OnMessageReceivedOnIOThread(std::string message) {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

    // Parse the message before taking `lock_`, so that the session thread
    // does not wait for the JSON parser.
    if (demux_.Route(message) != CdpSessionDemux::Recipient::kChromeDriver) {
      // Either a CDP session handler has the message now, or the message is a
      // response to a command of a remote client. Do not add the message to
      // `received_queue_` and do not wake the session thread.
      return;
    }

    base::AutoLock lock(lock_);

    bool notification_is_needed = received_queue_.empty();
    received_queue_.push_back(std::move(message));
    on_update_event_.Signal();

    // The notification can be emitted sporadically but we explicitly allow
    // this.
    if (notification_is_needed && notify_) {
      owning_sequence_->PostTask(FROM_HERE, notify_);
    }
  }

  static void Shutdown(std::unique_ptr<PipeReader> pipe_io) {
    if (!pipe_io) {
      return;
    }
    auto thread = std::move(pipe_io->thread_);
    pipe_io->shutting_down_.Set();
    // The abort callbacks that other threads hold do nothing from now on.
    pipe_io->abort_handle_->Detach();
    // `thread` is null if Start() failed.
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        thread ? thread->task_runner() : nullptr;
    if (!task_runner) {
      // The reader thread does not run.
      pipe_io.reset();
      return;
    }
    CancelIoUntilIdle(task_runner.get(), pipe_io.get());
    // Post self destruction on the reader thread. The destructor closes the
    // pipe handle there.
    task_runner->DeleteSoon(FROM_HERE, std::move(pipe_io));
  }

  // Cancels the pending synchronous read of the reader thread. Thread-safe.
  void CancelPendingIo() {
    base::AutoLock lock(lock_);
    if (read_file_.is_valid()) {
      CancelIoEx(read_file_.get(), nullptr);
    }
  }

 protected:
  mutable base::Lock lock_;
  // Protected by |lock_|.
  bool is_connected_ = false;
  // Protected by `lock_`.
  // Abort() sets this flag. The flag is never reset.
  bool aborted_ = false;
  // Routes the messages of the registered CDP sessions to their handlers.
  CdpSessionDemux demux_;
  // Lets other threads call Abort() while this object exists.
  scoped_refptr<ReceiveAbortHandle> abort_handle_;
  base::AtomicFlag shutting_down_;
  THREAD_CHECKER(session_thread_checker_);
  THREAD_CHECKER(io_thread_checker_);
  base::WeakPtr<PipeConnectionWin> pipe_connection_;
  // Sequence where the instance was created.
  // The notifications about new data are emitted in this sequence.
  scoped_refptr<base::SequencedTaskRunner> owning_sequence_;
  base::ScopedPlatformFile read_file_;
  // Protected by |lock_|.
  std::list<std::string> received_queue_;
  // Protected by |lock_|.
  // Signaled when the pipe closes or a message is received.
  base::ConditionVariable on_update_event_{&lock_};
  // Protected by |lock_|.
  // Notifies that the queue is not empty.
  base::RepeatingClosure notify_;
  scoped_refptr<net::GrowableIOBuffer> read_buffer_;
  // Thread is the last member, to be destroyed first.
  // This ensures that there will be no races in the destructor.
  std::unique_ptr<base::Thread> thread_;
};

class PipeWriter {
 public:
  explicit PipeWriter(base::WeakPtr<PipeConnectionWin> pipe_connection)
      : owning_sequence_(base::SequencedTaskRunner::GetCurrentDefault()),
        pipe_connection_(std::move(pipe_connection)),
        thread_(new base::Thread("PipeConnectionWinWriteThread")) {
    DETACH_FROM_THREAD(io_thread_checker_);
    io_weak_this_ = io_weak_factory_.GetWeakPtr();
  }

  virtual ~PipeWriter() = default;

  bool IsConnected() {
    base::AutoLock lock(lock_);
    return is_connected_;
  }

  void WriteIntoPipeOnIOThread(std::string message,
                               bool* success,
                               base::WaitableEvent* event) {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
    // Trying to guess if the connection is still there
    bool is_connected = false;
    {
      base::AutoLock lock(lock_);
      is_connected = is_connected_;
    }
    *success = is_connected;
    event->Signal();
    if (!is_connected) {
      return;
    }
    // The rest is done without blocking the session thread
    WriteMessageOnIOThread(message);
  }

  // Writes a message that PostMessage() or the callback of
  // GetPostMessageCallback() posted. Nobody waits for this task.
  void PostedWriteOnIOThread(std::string message) {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
    if (!IsConnected()) {
      return;
    }
    WriteMessageOnIOThread(message);
  }

  void WriteMessageOnIOThread(const std::string& message) {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
    bool ok = WriteBytesOnIOThread(message.data(), message.size());
    ok = ok && WriteBytesOnIOThread("\0", 1);

    // During the shutdown, WriteBytesOnIOThread() returns false for a
    // cancelled write. The shutdown is in progress, so do not post it again.
    if (!ok && !shutting_down_.IsSet()) {
      owning_sequence_->PostTask(
          FROM_HERE,
          base::BindOnce(&PipeConnectionWin::Shutdown, pipe_connection_));
    }
  }

  bool Start(base::ScopedPlatformFile write_file) {
    base::Thread::Options options;
    options.message_pump_type = base::MessagePumpType::IO;
    is_connected_ = true;
    write_file_ = std::move(write_file);
    if (!thread_->StartWithOptions(std::move(options))) {
      is_connected_ = false;
      // After a failed start, base::Thread still returns a task runner, but
      // no thread runs its tasks. Delete the object, so that the other
      // methods find no thread and do not wait for a posted task.
      thread_.reset();
      return false;
    }
    return true;
  }

  bool Write(std::string message) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    // This is mostly for the case when the thread is not yet / no longer
    // running. Otherwise PostTask would crash.
    if (!IsConnected()) {
      return false;
    }
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        thread_ ? thread_->task_runner() : nullptr;
    base::WaitableEvent event{base::WaitableEvent::ResetPolicy::AUTOMATIC,
                              base::WaitableEvent::InitialState::NOT_SIGNALED};
    bool success = false;
    if (!task_runner ||
        !task_runner->PostTask(
            FROM_HERE, base::BindOnce(&PipeWriter::WriteIntoPipeOnIOThread,
                                      base::Unretained(this),
                                      std::move(message), &success, &event))) {
      return false;
    }
    event.Wait();
    return success;
  }

  // Posts the write to the writer thread. Does not wait for the writer thread.
  void PostMessage(std::string message) {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        thread_ ? thread_->task_runner() : nullptr;
    if (!task_runner) {
      return;
    }
    task_runner->PostTask(FROM_HERE,
                          base::BindOnce(&PipeWriter::PostedWriteOnIOThread,
                                         io_weak_this_, std::move(message)));
  }

  // Returns a thread-safe callback that posts a write to the writer thread.
  // The writer thread checks the weak pointer. A write that the writer thread
  // runs after the destruction of this object does nothing.
  // Call this method on the session thread, after Start(). Before Start() the
  // writer thread does not run, and the returned callback does nothing.
  SyncWebSocket::PostMessageCallback GetPostMessageCallback() {
    DCHECK_CALLED_ON_VALID_THREAD(session_thread_checker_);
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        thread_ ? thread_->task_runner() : nullptr;
    if (!task_runner) {
      return base::DoNothing();
    }
    return base::BindPostTask(
        std::move(task_runner),
        base::BindRepeating(&PipeWriter::PostedWriteOnIOThread, io_weak_this_));
  }

  // Cancels the pending synchronous write of the writer thread. Thread-safe.
  void CancelPendingIo() {
    base::AutoLock lock(lock_);
    if (write_file_.is_valid()) {
      CancelIoEx(write_file_.get(), nullptr);
    }
  }

  bool WriteBytesOnIOThread(const char* bytes, size_t size) {
    DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
    size_t total_written = 0;
    base::PlatformFile file = base::kInvalidPlatformFile;
    {
      base::AutoLock lock(lock_);
      file = write_file_.get();
    }
    while (total_written < size) {
      // Do not start a new write after the start of the shutdown.
      if (shutting_down_.IsSet()) {
        base::AutoLock lock(lock_);
        is_connected_ = false;
        return false;
      }
      size_t length = size - total_written;
      if (length > kWritePacketSize) {
        length = kWritePacketSize;
      }
      DWORD bytes_written = 0;
      bool had_error =
          !WriteFile(file, UNSAFE_TODO(bytes + total_written),
                     static_cast<DWORD>(length), &bytes_written, nullptr);
      if (had_error) {
        if (!shutting_down_.IsSet()) {
          VLOG(logging::LOGGING_ERROR) << "Could not write into pipe";
        }
        base::AutoLock lock(lock_);
        is_connected_ = false;
        return false;
      }
      total_written += bytes_written;
    }
    return true;
  }

  static void Shutdown(std::unique_ptr<PipeWriter> pipe_io) {
    if (!pipe_io) {
      return;
    }
    auto thread = std::move(pipe_io->thread_);
    pipe_io->shutting_down_.Set();
    // `thread` is null if Start() failed.
    scoped_refptr<base::SingleThreadTaskRunner> task_runner =
        thread ? thread->task_runner() : nullptr;
    if (!task_runner) {
      // The writer thread does not run.
      pipe_io.reset();
      return;
    }
    CancelIoUntilIdle(task_runner.get(), pipe_io.get());
    // Post self destruction on the writer thread. The destructor closes the
    // pipe handle there.
    task_runner->DeleteSoon(FROM_HERE, std::move(pipe_io));
  }

 private:
  base::Lock lock_;
  // Protected by |lock_|.
  bool is_connected_ = false;
  // Sequence where the instance was created.
  // The notifications about new data are emitted in this sequence.
  scoped_refptr<base::SequencedTaskRunner> owning_sequence_;
  base::AtomicFlag shutting_down_;
  THREAD_CHECKER(session_thread_checker_);
  THREAD_CHECKER(io_thread_checker_);
  base::WeakPtr<PipeConnectionWin> pipe_connection_;
  base::ScopedPlatformFile write_file_;
  // Shutdown() moves `thread_` out of this object before it deletes the
  // object. Thus the destructor of this object never joins the thread.
  std::unique_ptr<base::Thread> thread_;
  // Weak pointer for the posted writes. It is dereferenced and invalidated
  // only on the writer thread: Shutdown() deletes this object on that thread.
  // `io_weak_factory_` must be the last member. Then the weak pointers become
  // invalid before the destruction of the other members.
  base::WeakPtr<PipeWriter> io_weak_this_;
  base::WeakPtrFactory<PipeWriter> io_weak_factory_{this};
};

PipeConnectionWin::PipeConnectionWin(base::ScopedPlatformFile read_file,
                                     base::ScopedPlatformFile write_file)
    : read_file_(std::move(read_file)), write_file_(std::move(write_file)) {
  pipe_reader_ = std::make_unique<PipeReader>(weak_factory_.GetWeakPtr());
  pipe_writer_ = std::make_unique<PipeWriter>(weak_factory_.GetWeakPtr());
  pipe_reader_->SetNotificationCallback(base::BindRepeating(
      &PipeConnectionWin::SendNotification, weak_factory_.GetWeakPtr()));
}

PipeConnectionWin::~PipeConnectionWin() {
  notify_ = base::RepeatingClosure();
  Shutdown();
}

bool PipeConnectionWin::IsConnected() {
  return pipe_reader_ && pipe_reader_->IsConnected() && pipe_writer_ &&
         pipe_writer_->IsConnected();
}

bool PipeConnectionWin::Connect(const GURL& url) {
  if (connection_requested_) {
    return IsConnected();
  }
  connection_requested_ = true;
  if (!pipe_reader_ || !pipe_writer_) {
    return false;
  }
  bool reader_started = pipe_reader_->Start(std::move(read_file_));
  bool writer_started = pipe_writer_->Start(std::move(write_file_));
  if (!reader_started || !writer_started) {
    Shutdown();
    return false;
  }
  return true;
}

bool PipeConnectionWin::Send(const std::string& message) {
  // If the remote reading end is closed the local end should stop sending
  // messages.
  if (!pipe_writer_ || !pipe_writer_->IsConnected()) {
    return false;
  }
  // If the remote writing end is closed, this is a signal for the local end
  // for shutting down the communication.
  if (pipe_reader_ && !pipe_reader_->IsConnected()) {
    Shutdown();
    return false;
  }
  return pipe_writer_->Write(message);
}

void PipeConnectionWin::PostMessage(std::string message) {
  // pipe_writer_ is nullptr only after Shutdown
  if (!pipe_writer_) {
    return;
  }
  pipe_writer_->PostMessage(std::move(message));
}

SyncWebSocket::PostMessageCallback PipeConnectionWin::GetPostMessageCallback() {
  if (!pipe_writer_) {
    return base::DoNothing();
  }
  return pipe_writer_->GetPostMessageCallback();
}

SyncWebSocket::StatusCode PipeConnectionWin::ReceiveNextMessage(
    std::string* message,
    const Timeout& timeout) {
  if (!pipe_reader_) {
    return SyncWebSocket::StatusCode::kDisconnected;
  }
  return pipe_reader_->ReceiveNextMessage(message, timeout);
}

bool PipeConnectionWin::HasNextMessage() {
  if (!pipe_reader_) {
    return false;
  }
  return pipe_reader_->HasNextMessage();
}

void PipeConnectionWin::SetNotificationCallback(
    base::RepeatingClosure callback) {
  notify_ = std::move(callback);
}

void PipeConnectionWin::RegisterCdpSessionHandler(std::string cdp_session_id,
                                                  MessageCallback callback) {
  if (!pipe_reader_) {
    return;
  }
  pipe_reader_->RegisterCdpSessionHandler(std::move(cdp_session_id),
                                          std::move(callback));
}

void PipeConnectionWin::UnregisterCdpSessionHandler(
    const std::string& cdp_session_id) {
  if (!pipe_reader_) {
    return;
  }
  pipe_reader_->UnregisterCdpSessionHandler(cdp_session_id);
}

base::RepeatingClosure PipeConnectionWin::GetAbortCallback() {
  if (!pipe_reader_) {
    return base::DoNothing();
  }
  return pipe_reader_->GetAbortCallback();
}

void PipeConnectionWin::Shutdown() {
  if (shutting_down_) {
    return;
  }
  shutting_down_ = true;

  PipeWriter::Shutdown(std::move(pipe_writer_));
  PipeReader::Shutdown(std::move(pipe_reader_));
  if (notify_) {
    notify_.Run();
  }
}

bool PipeConnectionWin::IsNull() const {
  return !pipe_reader_ && !pipe_writer_;
}

void PipeConnectionWin::SendNotification() {
  if (shutting_down_ || !notify_) {
    return;
  }
  notify_.Run();
}
