// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/prefs/json_pref_store.h"

#include <stddef.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_file_value_serializer.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/histogram.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/time/default_clock.h"
#include "base/trace_event/trace_event.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/prefs/pref_filter.h"

#if !BUILDFLAG(IS_WIN)
namespace prefs {

// Skips scanning the parent directory for leftover `ImportantFileWriter` temp
// files when reading a missing JSON pref file. On POSIX platforms, rename(2)
// is atomic and cannot unlink an existing target file on failure, so scanning
// the directory for recovery candidates on missing pref files adds unnecessary
// blocking I/O during startup.
BASE_FEATURE(kSkipRestoreMissingPrefFile, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace prefs
#endif

// Result returned from internal read tasks.
struct JsonPrefStore::ReadResult {
 public:
  ReadResult();
  ~ReadResult();
  ReadResult(const ReadResult&) = delete;
  ReadResult& operator=(const ReadResult&) = delete;

  std::unique_ptr<base::Value> value;
  PrefReadError error = PersistentPrefStore::PREF_READ_ERROR_NONE;
  bool no_dir = false;
  size_t num_bytes_read = 0u;
};

JsonPrefStore::ReadResult::ReadResult() = default;
JsonPrefStore::ReadResult::~ReadResult() = default;

namespace {

// Some extensions we'll tack on to copies of the Preferences files.
const base::FilePath::CharType kBadExtension[] = FILE_PATH_LITERAL("bad");

bool BackupPrefsFile(const base::FilePath& path) {
  const base::FilePath bad = path.ReplaceExtension(kBadExtension);
  const bool bad_existed = base::PathExists(bad);
  base::Move(path, bad);
  return bad_existed;
}

PersistentPrefStore::PrefReadError HandleReadErrors(
    const base::Value* value,
    const base::FilePath& path,
    int error_code,
    const std::string& error_msg) {
  if (!value) {
    DVLOG(1) << "Error while loading JSON file: " << error_msg
             << ", file: " << path.value();
    switch (error_code) {
      case JSONFileValueDeserializer::JSON_ACCESS_DENIED:
        return PersistentPrefStore::PREF_READ_ERROR_ACCESS_DENIED;
      case JSONFileValueDeserializer::JSON_CANNOT_READ_FILE:
        return PersistentPrefStore::PREF_READ_ERROR_FILE_OTHER;
      case JSONFileValueDeserializer::JSON_FILE_LOCKED:
        return PersistentPrefStore::PREF_READ_ERROR_FILE_LOCKED;
      case JSONFileValueDeserializer::JSON_NO_SUCH_FILE:
        return PersistentPrefStore::PREF_READ_ERROR_NO_FILE;
      default:
        // JSON errors indicate file corruption of some sort.
        // Since the file is corrupt, move it to the side and continue with
        // empty preferences.  This will result in them losing their settings.
        // We keep the old file for possible support and debugging assistance
        // as well as to detect if they're seeing these errors repeatedly.
        // TODO(erikkay) Instead, use the last known good file.
        // If they've ever had a parse error before, put them in another bucket.
        // TODO(erikkay) if we keep this error checking for very long, we may
        // want to differentiate between recent and long ago errors.
        const bool bad_existed = BackupPrefsFile(path);
        return bad_existed ? PersistentPrefStore::PREF_READ_ERROR_JSON_REPEAT
                           : PersistentPrefStore::PREF_READ_ERROR_JSON_PARSE;
    }
  }
  if (!value->is_dict())
    return PersistentPrefStore::PREF_READ_ERROR_JSON_TYPE;
  return PersistentPrefStore::PREF_READ_ERROR_NONE;
}

// Returns the a histogram suffix for a few allowlisted JsonPref files.
const char* GetHistogramSuffix(const base::FilePath& path) {
  std::string spaceless_basename;
  base::ReplaceChars(path.BaseName().MaybeAsASCII(), " ", "_",
                     &spaceless_basename);
  // Entries here should be reflected in the ImportantFileClients variant in
  // histograms.xml.
  static constexpr std::array<const char*, 4> kAllowList{
      "Secure_Preferences", "Preferences", "Local_State", "AccountPreferences"};
  auto it = std::ranges::find(kAllowList, spaceless_basename);
  return it != kAllowList.end() ? *it : "";
}

bool ShouldRestoreMissingFile() {
#if BUILDFLAG(IS_WIN)
  return true;
#else
  // Local State is loaded before `FeatureList` is initialized. Avoid early
  // `FeatureList` access during bootstrap.
  if (!base::FeatureList::GetInstance()) {
    return true;
  }
  return !base::FeatureList::IsEnabled(prefs::kSkipRestoreMissingPrefFile);
#endif
}

std::unique_ptr<JsonPrefStore::ReadResult> ReadPrefsFromDisk(
    const base::FilePath& path,
    bool restore_missing_file) {
  if (restore_missing_file) {
    base::ImportantFileWriter::RestoreMissingFileIfNeeded(
        path, GetHistogramSuffix(path));
  }

  int error_code;
  std::string error_msg;
  auto read_result = std::make_unique<JsonPrefStore::ReadResult>();
  JSONFileValueDeserializer deserializer(path);
  read_result->value = deserializer.Deserialize(&error_code, &error_msg);
  read_result->error =
      HandleReadErrors(read_result->value.get(), path, error_code, error_msg);
  read_result->no_dir = !base::PathExists(path.DirName());
  read_result->num_bytes_read = deserializer.get_last_read_size();

  return read_result;
}

std::optional<std::string> DoSerialize(base::ValueView value,
                                       const base::FilePath& path) {
  std::string output;
  if (!base::JSONWriter::Write(value, &output)) {
    // Failed to serialize prefs file. Backup the existing prefs file and
    // crash.
    BackupPrefsFile(path);
    NOTREACHED() << "Failed to serialize preferences : " << path
                 << "\nBacked up under "
                 << path.ReplaceExtension(kBadExtension);
  }
  return output;
}

// Strictly read-only preload helper. Returns nullptr on missing, unreadable,
// or non-dict files so `ReadPrefs()` falls back to `ReadPrefsFromDisk()` for
// recovery (`RestoreMissingFileIfNeeded`), `.bad` backup, error reporting, and
// restore histograms.
std::unique_ptr<JsonPrefStore::ReadResult> TryPreloadPrefsFromDisk(
    const base::FilePath& path) {
  int error_code;
  std::string error_msg;
  JSONFileValueDeserializer deserializer(path);
  std::unique_ptr<base::Value> value =
      deserializer.Deserialize(&error_code, &error_msg);
  if (!value || !value->is_dict()) {
    return nullptr;
  }
  auto read_result = std::make_unique<JsonPrefStore::ReadResult>();
  read_result->value = std::move(value);
  read_result->error = PersistentPrefStore::PREF_READ_ERROR_NONE;
  read_result->no_dir = false;
  read_result->num_bytes_read = deserializer.get_last_read_size();
  return read_result;
}

// Tracks one in-flight or completed background preload for a single pref file.
// Ref-counted so the worker task and a consumer (or `ClearPreloadedPrefs()`)
// can drop their references in either order without use-after-free.
struct PreloadedEntry : public base::RefCountedThreadSafe<PreloadedEntry> {
  // State transitions (single-shot CAS from kPending):
  //   kPending -> kRunning   : worker began reading the file.
  //   kPending -> kCancelled : consumer, ClearPreloadedPrefs(), or task drop
  //                            claimed/aborted the entry before it started.
  // Distinguishing kPending from kRunning prevents a deadlock when ReadPrefs()
  // runs while a ScopedThreadPoolExecutionFence blocks queued tasks from
  // starting (e.g. BrowserMainRunnerImpl during Android startup): a kPending
  // entry is cancelled and skipped instead of blocking on `done.Wait()`.
  enum class State { kPending, kRunning, kCancelled };

  // Transitions `kPending -> kRunning`, reads and parses `path`, and signals
  // `done`. No-op if the entry was already cancelled.
  void TryPreload(const base::FilePath& path) {
    State expected = State::kPending;
    if (!state.compare_exchange_strong(expected, State::kRunning,
                                       std::memory_order_acq_rel)) {
      return;
    }
    result = TryPreloadPrefsFromDisk(path);
    done.Signal();
  }

  void TryCancel() {
    State expected = State::kPending;
    state.compare_exchange_strong(expected, State::kCancelled,
                                  std::memory_order_acq_rel);
  }

  // Cancels the entry if the worker has not started it yet; otherwise waits for
  // the in-flight worker to finish writing `result`. Returns true iff the
  // worker ran (so `result` may be populated).
  bool WaitIfRunning() {
    State expected = State::kPending;
    if (state.compare_exchange_strong(expected, State::kCancelled,
                                      std::memory_order_acq_rel) ||
        expected != State::kRunning) {
      return false;
    }
    TRACE_EVENT0("startup", "JsonPrefStore::WaitForPreload");
    done.Wait();
    return true;
  }

  std::atomic<State> state{State::kPending};
  base::WaitableEvent done;
  // Written by the worker before `done.Signal()`; read by the single consumer
  // after `done.Wait()`.
  std::unique_ptr<JsonPrefStore::ReadResult> result;

 private:
  friend class base::RefCountedThreadSafe<PreloadedEntry>;
  ~PreloadedEntry() = default;
};

// Move-only item owned by the background preload task. Its destructor cancels
// and signals `entry` so that if PostTask() fails or the ThreadPool drops the
// CONTINUE_ON_SHUTDOWN task before running it, no waiter can hang on `done`.
struct PreloadWorkItem {
  PreloadWorkItem(base::FilePath path, scoped_refptr<PreloadedEntry> entry)
      : path(std::move(path)), entry(std::move(entry)) {}
  PreloadWorkItem(PreloadWorkItem&&) = default;
  PreloadWorkItem& operator=(PreloadWorkItem&&) = delete;
  ~PreloadWorkItem() {
    if (entry) {
      entry->TryCancel();
      entry->done.Signal();
    }
  }

  void Run() {
    entry->TryPreload(path);
    // Clear `entry` so `~PreloadWorkItem()` does not signal a second time.
    entry.reset();
  }

  base::FilePath path;
  scoped_refptr<PreloadedEntry> entry;
};

// Process-wide map of preloaded pref files keyed by path. Entries are removed
// on first consumption by `ReadPrefs()` or by `ClearPreloadedPrefs()`. Any
// entry that is never consumed (and not cleared) is intentionally leaked for
// the lifetime of the process.
struct PreloadCache {
  base::Lock lock;
  std::map<base::FilePath, scoped_refptr<PreloadedEntry>> entries
      GUARDED_BY(lock);
};

PreloadCache& GetPreloadCache() {
  static base::NoDestructor<PreloadCache> cache;
  return *cache;
}

// Pops any preloaded entry for `path` and waits for it if already running.
// Returns nullptr on cache miss, cancellation, or read failure.
std::unique_ptr<JsonPrefStore::ReadResult> TakePreloadedReadResult(
    const base::FilePath& path) {
  scoped_refptr<PreloadedEntry> entry;
  {
    PreloadCache& cache = GetPreloadCache();
    base::AutoLock auto_lock(cache.lock);
    auto it = cache.entries.find(path);
    if (it == cache.entries.end()) {
      return nullptr;
    }
    // Remove under lock so at most one consumer can take ownership of `result`,
    // then release the lock before potentially waiting on `done`.
    entry = std::move(it->second);
    cache.entries.erase(it);
  }
  if (!entry->WaitIfRunning()) {
    return nullptr;
  }
  return std::move(entry->result);
}

}  // namespace

// static
void JsonPrefStore::PreloadPrefs(std::vector<base::FilePath> paths) {
  base::ThreadPoolInstance* thread_pool = base::ThreadPoolInstance::Get();
  if (!thread_pool || !thread_pool->WasStarted() || paths.empty()) {
    return;
  }

  std::vector<PreloadWorkItem> items;
  items.reserve(paths.size());
  {
    PreloadCache& cache = GetPreloadCache();
    base::AutoLock auto_lock(cache.lock);
    for (base::FilePath& path : paths) {
      // Skip paths already queued so duplicate calls do not perform redundant
      // disk reads or overwrite an existing entry.
      if (cache.entries.contains(path)) {
        continue;
      }
      auto entry = base::MakeRefCounted<PreloadedEntry>();
      cache.entries.emplace(path, entry);
      items.emplace_back(std::move(path), std::move(entry));
    }
  }
  if (items.empty()) {
    return;
  }

  // USER_BLOCKING so the preload finishes before startup reaches ReadPrefs();
  // CONTINUE_ON_SHUTDOWN so an unconsumed preload never delays shutdown.
  if (!base::ThreadPool::PostTask(
          FROM_HERE,
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
          base::BindOnce(
              [](std::vector<PreloadWorkItem> work) {
                TRACE_EVENT0("startup", "JsonPrefStore::PreloadPrefs");
                for (PreloadWorkItem& item : work) {
                  item.Run();
                }
              },
              std::move(items)))) {
    // ThreadPool may leak rejected closures without running `~PreloadWorkItem`,
    // so entries stay `kPending` until `ClearPreloadedPrefs()` (or a concurrent
    // `WaitIfRunning()`) cancels them without blocking on `done`.
    ClearPreloadedPrefs();
  }
}

// static
void JsonPrefStore::ClearPreloadedPrefs() {
  PreloadCache& cache = GetPreloadCache();
  base::AutoLock auto_lock(cache.lock);
  for (const auto& [path, entry] : cache.entries) {
    entry->TryCancel();
  }
  cache.entries.clear();
}

JsonPrefStore::JsonPrefStore(
    const base::FilePath& pref_filename,
    std::unique_ptr<PrefFilter> pref_filter,
    scoped_refptr<base::SequencedTaskRunner> file_task_runner,
    bool read_only)
    : path_(pref_filename),
      file_task_runner_(std::move(file_task_runner)),
      read_only_(read_only),
      writer_(pref_filename,
              file_task_runner_,
              GetHistogramSuffix(pref_filename)),
      pref_filter_(std::move(pref_filter)),
      initialized_(false),
      filtering_in_progress_(false),
      pending_lossy_write_(false),
      read_error_(PREF_READ_ERROR_NONE),
      has_pending_write_reply_(false) {
  DCHECK(!path_.empty());
}

bool JsonPrefStore::GetValue(std::string_view key,
                             const base::Value** result) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const base::Value* tmp = prefs_.FindByDottedPath(key);
  if (!tmp)
    return false;

  if (result)
    *result = tmp;
  return true;
}

base::DictValue JsonPrefStore::GetValues() const {
  return prefs_.Clone();
}

void JsonPrefStore::AddObserver(PrefStore::Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  observers_.AddObserver(observer);
}

void JsonPrefStore::RemoveObserver(PrefStore::Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  observers_.RemoveObserver(observer);
}

bool JsonPrefStore::HasObservers() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return !observers_.empty();
}

bool JsonPrefStore::IsInitializationComplete() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return initialized_;
}

bool JsonPrefStore::GetMutableValue(std::string_view key,
                                    base::Value** result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::Value* tmp = prefs_.FindByDottedPath(key);
  if (!tmp)
    return false;

  if (result)
    *result = tmp;
  return true;
}

void JsonPrefStore::SetValue(std::string_view key,
                             base::Value value,
                             uint32_t flags) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::Value* old_value = prefs_.FindByDottedPath(key);
  if (!old_value || value != *old_value) {
    prefs_.SetByDottedPath(key, std::move(value));
    ReportValueChanged(key, flags);
  }
}

void JsonPrefStore::SetValueSilently(std::string_view key,
                                     base::Value value,
                                     uint32_t flags) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::Value* old_value = prefs_.FindByDottedPath(key);
  if (!old_value || value != *old_value) {
    prefs_.SetByDottedPath(key, std::move(value));
    ScheduleWrite(flags);
  }
}

void JsonPrefStore::RemoveValue(std::string_view key, uint32_t flags) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (prefs_.RemoveByDottedPath(key)) {
    ReportValueChanged(key, flags);
  }
}

void JsonPrefStore::RemoveValueSilently(std::string_view key, uint32_t flags) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  prefs_.RemoveByDottedPath(key);
  ScheduleWrite(flags);
}

void JsonPrefStore::RemoveValuesByPrefixSilently(std::string_view prefix) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  RemoveValueSilently(prefix, /*flags*/ 0);
}

bool JsonPrefStore::ReadOnly() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return read_only_;
}

PersistentPrefStore::PrefReadError JsonPrefStore::GetReadError() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return read_error_;
}

PersistentPrefStore::PrefReadError JsonPrefStore::ReadPrefs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::unique_ptr<ReadResult> read_result = TakePreloadedReadResult(path_);
  if (!read_result) {
    read_result = ReadPrefsFromDisk(path_, ShouldRestoreMissingFile());
  }
  OnFileRead(std::move(read_result));
  return filtering_in_progress_ ? PREF_READ_ERROR_ASYNCHRONOUS_TASK_INCOMPLETE
                                : read_error_;
}

void JsonPrefStore::ReadPrefsAsync(ReadErrorDelegate* error_delegate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  initialized_ = false;
  error_delegate_.emplace(error_delegate);

  // Weakly binds the read task so that it doesn't kick in during shutdown.
  file_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&ReadPrefsFromDisk, path_, ShouldRestoreMissingFile()),
      base::BindOnce(&JsonPrefStore::OnFileRead,
                     weak_ptr_factory_.GetWeakPtr()));
}

void JsonPrefStore::CommitPendingWrite(
    base::OnceClosure reply_callback,
    base::OnceClosure synchronous_done_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Schedule a write for any lossy writes that are outstanding to ensure that
  // they get flushed when this function is called.
  SchedulePendingLossyWrites();

  if (writer_.HasPendingWrite() && !read_only_)
    writer_.DoScheduledWrite();

  // Since disk operations occur on |file_task_runner_|, the reply of a task
  // posted to |file_task_runner_| will run after currently pending disk
  // operations. Also, by definition of PostTaskAndReply(), the reply (in the
  // |reply_callback| case will run on the current sequence.

  if (synchronous_done_callback) {
    file_task_runner_->PostTask(FROM_HERE,
                                std::move(synchronous_done_callback));
  }

  if (reply_callback) {
    file_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                        std::move(reply_callback));
  }
}

void JsonPrefStore::SchedulePendingLossyWrites() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (read_only_) {
    return;
  }
  if (pending_lossy_write_) {
    writer_.ScheduleWriteWithBackgroundDataSerializer(this);
  }
}

void JsonPrefStore::ReportValueChanged(std::string_view key, uint32_t flags) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (pref_filter_)
    pref_filter_->FilterUpdate(key);

  observers_.NotifyAllowReentrancy(&PrefStore::Observer::OnPrefValueChanged,
                                   key);

  ScheduleWrite(flags);
}

void JsonPrefStore::RunOrScheduleNextSuccessfulWriteCallback(
    bool write_success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  has_pending_write_reply_ = false;
  if (!on_next_successful_write_reply_.is_null()) {
    base::OnceClosure on_successful_write =
        std::move(on_next_successful_write_reply_);
    if (write_success) {
      std::move(on_successful_write).Run();
    } else {
      RegisterOnNextSuccessfulWriteReply(std::move(on_successful_write));
    }
  }
}

// static
void JsonPrefStore::PostWriteCallback(
    base::OnceCallback<void(bool success)> on_next_write_callback,
    base::OnceCallback<void(bool success)> on_next_write_reply,
    scoped_refptr<base::SequencedTaskRunner> reply_task_runner,
    bool write_success) {
  if (!on_next_write_callback.is_null())
    std::move(on_next_write_callback).Run(write_success);

  // We can't run |on_next_write_reply| on the current thread. Bounce back to
  // the |reply_task_runner| which is the correct sequenced thread.
  reply_task_runner->PostTask(
      FROM_HERE, base::BindOnce(std::move(on_next_write_reply), write_success));
}

void JsonPrefStore::RegisterOnNextSuccessfulWriteReply(
    base::OnceClosure on_next_successful_write_reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(on_next_successful_write_reply_.is_null());

  on_next_successful_write_reply_ = std::move(on_next_successful_write_reply);

  // If there are pending callbacks, avoid erasing them; the reply will be used
  // as we set |on_next_successful_write_reply_|. Otherwise, setup a reply with
  // an empty callback.
  if (!has_pending_write_reply_) {
    has_pending_write_reply_ = true;
    writer_.RegisterOnNextWriteCallbacks(
        base::OnceClosure(),
        base::BindOnce(
            &PostWriteCallback, base::OnceCallback<void(bool success)>(),
            base::BindOnce(
                &JsonPrefStore::RunOrScheduleNextSuccessfulWriteCallback,
                weak_ptr_factory_.GetWeakPtr()),
            base::SequencedTaskRunner::GetCurrentDefault()));
  }
}

void JsonPrefStore::RegisterOnNextWriteSynchronousCallbacks(
    OnWriteCallbackPair callbacks) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  has_pending_write_reply_ = true;

  writer_.RegisterOnNextWriteCallbacks(
      std::move(callbacks.first),
      base::BindOnce(
          &PostWriteCallback, std::move(callbacks.second),
          base::BindOnce(
              &JsonPrefStore::RunOrScheduleNextSuccessfulWriteCallback,
              weak_ptr_factory_.GetWeakPtr()),
          base::SequencedTaskRunner::GetCurrentDefault()));
}

void JsonPrefStore::OnStoreDeletionFromDisk() {
  if (pref_filter_)
    pref_filter_->OnStoreDeletionFromDisk();
}

void JsonPrefStore::OnFileRead(std::unique_ptr<ReadResult> read_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  DCHECK(read_result);

  base::DictValue unfiltered_prefs;

  read_error_ = read_result->error;

  bool initialization_successful = !read_result->no_dir;

  if (initialization_successful) {
    switch (read_error_) {
      case PREF_READ_ERROR_ACCESS_DENIED:
      case PREF_READ_ERROR_FILE_OTHER:
      case PREF_READ_ERROR_FILE_LOCKED:
      case PREF_READ_ERROR_JSON_TYPE:
      case PREF_READ_ERROR_FILE_NOT_SPECIFIED:
        read_only_ = true;
        break;
      case PREF_READ_ERROR_NONE:
        DCHECK(read_result->value);
        DCHECK(read_result->value->is_dict());
        writer_.set_previous_data_size(read_result->num_bytes_read);
        unfiltered_prefs = std::move(*read_result->value).TakeDict();
        break;
      case PREF_READ_ERROR_NO_FILE:
        // If the file just doesn't exist, maybe this is first run.  In any case
        // there's no harm in writing out default prefs in this case.
      case PREF_READ_ERROR_JSON_PARSE:
      case PREF_READ_ERROR_JSON_REPEAT:
        break;
      case PREF_READ_ERROR_ASYNCHRONOUS_TASK_INCOMPLETE:
        // This is a special error code to be returned by ReadPrefs when it
        // can't complete synchronously, it should never be returned by the read
        // operation itself.
      case PREF_READ_ERROR_MAX_ENUM:
        NOTREACHED();
    }
  }

  if (pref_filter_) {
    filtering_in_progress_ = true;
    PrefFilter::PostFilterOnLoadCallback post_filter_on_load_callback(
        base::BindOnce(&JsonPrefStore::FinalizeFileRead,
                       weak_ptr_factory_.GetWeakPtr(),
                       initialization_successful));
    pref_filter_->FilterOnLoad(std::move(post_filter_on_load_callback),
                               std::move(unfiltered_prefs));
  } else {
    FinalizeFileRead(initialization_successful, std::move(unfiltered_prefs),
                     false);
  }
}

JsonPrefStore::~JsonPrefStore() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CommitPendingWrite();
}

base::ImportantFileWriter::BackgroundDataProducerCallback
JsonPrefStore::GetSerializedDataProducerForBackgroundSequence() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_lossy_write_ = false;
  if (pref_filter_) {
    OnWriteCallbackPair callbacks = pref_filter_->FilterSerializeData(prefs_);
    if (!callbacks.first.is_null() || !callbacks.second.is_null()) {
      RegisterOnNextWriteSynchronousCallbacks(std::move(callbacks));
    }
  }
  return base::BindOnce(&DoSerialize, prefs_.Clone(), path_);
}

void JsonPrefStore::FinalizeFileRead(bool initialization_successful,
                                     base::DictValue prefs,
                                     bool schedule_write) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  filtering_in_progress_ = false;

  if (!initialization_successful) {
    for (PrefStore::Observer& observer : observers_)
      observer.OnInitializationCompleted(false);
    return;
  }

  prefs_ = std::move(prefs);

  initialized_ = true;

  if (schedule_write)
    ScheduleWrite(DEFAULT_PREF_WRITE_FLAGS);

  if (error_delegate_.has_value() && error_delegate_.value() &&
      read_error_ != PREF_READ_ERROR_NONE) {
    error_delegate_.value()->OnError(read_error_);
  }

  for (PrefStore::Observer& observer : observers_)
    observer.OnInitializationCompleted(true);

  return;
}

void JsonPrefStore::ScheduleWrite(uint32_t flags) {
  if (read_only_)
    return;

  if (flags & LOSSY_PREF_WRITE_FLAG) {
    pending_lossy_write_ = true;
  } else {
    writer_.ScheduleWriteWithBackgroundDataSerializer(this);
  }
}

bool JsonPrefStore::HasReadErrorDelegate() const {
  return error_delegate_.has_value();
}

PrefFilter* JsonPrefStore::GetFilter() {
  return pref_filter_.get();
}
