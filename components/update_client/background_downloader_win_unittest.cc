// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/background_downloader_win.h"

#include <windows.h>

#include <bits.h>
#include <bits5_0.h>
#include <bitsmsg.h>
#include <stddef.h>
#include <stdint.h>
#include <winerror.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/task/execution_fence.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_waitable_event.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/pass_key.h"
#include "base/win/shlwapi.h"
#include "base/win/windows_types.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace update_client {
namespace {

constexpr base::FilePath::CharType kTestDirPrefix[] =
    FILE_PATH_LITERAL("BackgroundDownloaderWinTest_chrome_BITS_(test)_");
constexpr base::FilePath::CharType kTestDirMatcher[] =
    FILE_PATH_LITERAL("BackgroundDownloaderWinTest_chrome_BITS_(test)_*");
constexpr wchar_t kTestDownloadFilename[] = L"test_file.txt";
constexpr char kTestDownloadContent[] = "Hello, World!";

template <typename EnumInterface, typename ElementInterface, typename ItemType>
class FakeComEnumerator final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          EnumInterface> {
 public:
  explicit FakeComEnumerator(
      std::vector<Microsoft::WRL::ComPtr<ItemType>> items)
      : items_(std::move(items)) {}

  // EnumInterface:
  IFACEMETHODIMP Next(ULONG count,
                      ElementInterface** elements,
                      ULONG* fetched) override;
  IFACEMETHODIMP Skip(ULONG) override;
  IFACEMETHODIMP Reset() override;
  IFACEMETHODIMP Clone(EnumInterface**) override;
  IFACEMETHODIMP GetCount(ULONG* count_out) override;

 private:
  ~FakeComEnumerator() override = default;

  const std::vector<Microsoft::WRL::ComPtr<ItemType>> items_;
  size_t index_ = 0;
};

template <typename EnumInterface, typename ElementInterface, typename ItemType>
IFACEMETHODIMP
FakeComEnumerator<EnumInterface, ElementInterface, ItemType>::Next(
    ULONG count,
    ElementInterface** elements,
    ULONG* fetched) {
  if (count == 0) {
    if (fetched) {
      *fetched = 0;
    }
    return S_OK;
  }
  if (!elements) {
    return E_POINTER;
  }
  if (count != 1) {
    return E_NOTIMPL;
  }
  if (index_ >= items_.size()) {
    if (fetched) {
      *fetched = 0;
    }
    return S_FALSE;
  }
  *elements = items_[index_].Get();
  items_[index_]->AddRef();
  ++index_;
  if (fetched) {
    *fetched = 1;
  }
  return S_OK;
}

template <typename EnumInterface, typename ElementInterface, typename ItemType>
IFACEMETHODIMP
FakeComEnumerator<EnumInterface, ElementInterface, ItemType>::Skip(
    ULONG /*count*/) {
  return E_NOTIMPL;
}

template <typename EnumInterface, typename ElementInterface, typename ItemType>
IFACEMETHODIMP
FakeComEnumerator<EnumInterface, ElementInterface, ItemType>::Reset() {
  return E_NOTIMPL;
}

template <typename EnumInterface, typename ElementInterface, typename ItemType>
IFACEMETHODIMP
FakeComEnumerator<EnumInterface, ElementInterface, ItemType>::Clone(
    EnumInterface** /*enum_out*/) {
  return E_NOTIMPL;
}

template <typename EnumInterface, typename ElementInterface, typename ItemType>
IFACEMETHODIMP
FakeComEnumerator<EnumInterface, ElementInterface, ItemType>::GetCount(
    ULONG* count_out) {
  if (!count_out) {
    return E_POINTER;
  }
  *count_out = base::checked_cast<ULONG>(items_.size());
  return S_OK;
}

class FakeBitsFile final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IBackgroundCopyFile> {
 public:
  FakeBitsFile(std::wstring remote_name, std::wstring local_name)
      : remote_name_(std::move(remote_name)),
        local_name_(std::move(local_name)) {}

  const std::wstring& local_name() const { return local_name_; }

  // IBackgroundCopyFile:
  IFACEMETHODIMP GetRemoteName(wchar_t** remote_name) override;
  IFACEMETHODIMP GetLocalName(wchar_t** local_name) override;
  IFACEMETHODIMP GetProgress(BG_FILE_PROGRESS* progress) override;

 private:
  ~FakeBitsFile() override = default;

  const std::wstring remote_name_;
  const std::wstring local_name_;
};

IFACEMETHODIMP FakeBitsFile::GetRemoteName(wchar_t** remote_name) {
  return ::SHStrDupW(remote_name_.c_str(), remote_name);
}

IFACEMETHODIMP FakeBitsFile::GetLocalName(wchar_t** local_name) {
  return ::SHStrDupW(local_name_.c_str(), local_name);
}

IFACEMETHODIMP FakeBitsFile::GetProgress(BG_FILE_PROGRESS* progress) {
  if (!progress) {
    return E_POINTER;
  }
  *progress = {};
  return S_OK;
}

class FakeBitsError final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IBackgroundCopyError> {
 public:
  explicit FakeBitsError(HRESULT error_code) : error_code_(error_code) {}

  // IBackgroundCopyError:
  IFACEMETHODIMP GetError(BG_ERROR_CONTEXT* context, HRESULT* error) override;
  IFACEMETHODIMP GetFile(IBackgroundCopyFile**) override;
  IFACEMETHODIMP GetErrorDescription(DWORD, wchar_t**) override;
  IFACEMETHODIMP GetErrorContextDescription(DWORD, wchar_t**) override;
  IFACEMETHODIMP GetProtocol(wchar_t**) override;

 private:
  ~FakeBitsError() override = default;

  const HRESULT error_code_;
};

IFACEMETHODIMP FakeBitsError::GetError(BG_ERROR_CONTEXT* context,
                                       HRESULT* error) {
  if (!context || !error) {
    return E_POINTER;
  }
  *context = BG_ERROR_CONTEXT_NONE;
  *error = error_code_;
  return S_OK;
}

IFACEMETHODIMP FakeBitsError::GetFile(IBackgroundCopyFile** /*file*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsError::GetErrorDescription(
    DWORD /*language_id*/,
    wchar_t** /*error_description*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsError::GetErrorContextDescription(
    DWORD /*language_id*/,
    wchar_t** /*context_description*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsError::GetProtocol(wchar_t** /*protocol*/) {
  return E_NOTIMPL;
}

class FakeBitsJob final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::ChainInterfaces<IBackgroundCopyJob5,
                                          IBackgroundCopyJob4,
                                          IBackgroundCopyJob3,
                                          IBackgroundCopyJob2,
                                          IBackgroundCopyJob>> {
 public:
  FakeBitsJob(std::wstring display_name, GUID id)
      : display_name_(std::move(display_name)),
        id_(id),
        creation_time_(base::Time::Now().ToFileTime()) {}

  void SetState(BG_JOB_STATE state) {
    base::AutoLock lock(lock_);
    state_ = state;
  }

  void SetError(std::optional<HRESULT> error_code) {
    base::AutoLock lock(lock_);
    error_code_ = error_code;
  }

  void SetProgress(uint64_t bytes_transferred, uint64_t bytes_total) {
    base::AutoLock lock(lock_);
    progress_.BytesTransferred = bytes_transferred;
    progress_.BytesTotal = bytes_total;
  }

  std::optional<DWORD> cost_flags() const {
    base::AutoLock lock(lock_);
    return cost_flags_;
  }

  int suspend_count() const {
    base::AutoLock lock(lock_);
    return suspend_count_;
  }

  int resume_count() const {
    base::AutoLock lock(lock_);
    return resume_count_;
  }

  int cancel_count() const {
    base::AutoLock lock(lock_);
    return cancel_count_;
  }

  int get_state_count() const {
    base::AutoLock lock(lock_);
    return get_state_count_;
  }

  base::FilePath first_local_path() const {
    base::AutoLock lock(lock_);
    return files_.empty() ? base::FilePath()
                          : base::FilePath(files_.front()->local_name());
  }

  // IBackgroundCopyJob:
  IFACEMETHODIMP AddFileSet(ULONG, BG_FILE_INFO*) override;
  IFACEMETHODIMP AddFile(const wchar_t* remote_url,
                         const wchar_t* local_name) override;
  IFACEMETHODIMP EnumFiles(IEnumBackgroundCopyFiles** enum_files) override;
  IFACEMETHODIMP Suspend() override;
  IFACEMETHODIMP Resume() override;
  IFACEMETHODIMP Cancel() override;
  IFACEMETHODIMP Complete() override;
  IFACEMETHODIMP GetId(GUID* id) override;
  IFACEMETHODIMP GetType(BG_JOB_TYPE* type) override;
  IFACEMETHODIMP GetProgress(BG_JOB_PROGRESS* progress) override;
  IFACEMETHODIMP GetTimes(BG_JOB_TIMES* times) override;
  IFACEMETHODIMP GetState(BG_JOB_STATE* state) override;
  IFACEMETHODIMP GetError(IBackgroundCopyError** error) override;
  IFACEMETHODIMP GetOwner(wchar_t**) override;
  IFACEMETHODIMP SetDisplayName(const wchar_t* display_name) override;
  IFACEMETHODIMP GetDisplayName(wchar_t** display_name) override;
  IFACEMETHODIMP SetDescription(const wchar_t*) override;
  IFACEMETHODIMP GetDescription(wchar_t** description) override;
  IFACEMETHODIMP SetPriority(BG_JOB_PRIORITY) override;
  IFACEMETHODIMP GetPriority(BG_JOB_PRIORITY*) override;
  IFACEMETHODIMP SetNotifyFlags(ULONG) override;
  IFACEMETHODIMP GetNotifyFlags(ULONG*) override;
  IFACEMETHODIMP SetNotifyInterface(IUnknown*) override;
  IFACEMETHODIMP GetNotifyInterface(IUnknown**) override;
  IFACEMETHODIMP SetMinimumRetryDelay(ULONG) override;
  IFACEMETHODIMP GetMinimumRetryDelay(ULONG*) override;
  IFACEMETHODIMP SetNoProgressTimeout(ULONG) override;
  IFACEMETHODIMP GetNoProgressTimeout(ULONG*) override;
  IFACEMETHODIMP GetErrorCount(ULONG*) override;
  IFACEMETHODIMP SetProxySettings(BG_JOB_PROXY_USAGE,
                                  const wchar_t*,
                                  const wchar_t*) override;
  IFACEMETHODIMP GetProxySettings(BG_JOB_PROXY_USAGE*,
                                  wchar_t**,
                                  wchar_t**) override;
  IFACEMETHODIMP TakeOwnership() override;

  // IBackgroundCopyJob2:
  IFACEMETHODIMP SetNotifyCmdLine(const wchar_t*, const wchar_t*) override;
  IFACEMETHODIMP GetNotifyCmdLine(wchar_t**, wchar_t**) override;
  IFACEMETHODIMP GetReplyProgress(BG_JOB_REPLY_PROGRESS*) override;
  IFACEMETHODIMP GetReplyData(byte**, UINT64*) override;
  IFACEMETHODIMP SetReplyFileName(const wchar_t*) override;
  IFACEMETHODIMP GetReplyFileName(wchar_t**) override;
  IFACEMETHODIMP SetCredentials(BG_AUTH_CREDENTIALS*) override;
  IFACEMETHODIMP RemoveCredentials(BG_AUTH_TARGET, BG_AUTH_SCHEME) override;

  // IBackgroundCopyJob3:
  IFACEMETHODIMP ReplaceRemotePrefix(const wchar_t*, const wchar_t*) override;
  IFACEMETHODIMP AddFileWithRanges(const wchar_t*,
                                   const wchar_t*,
                                   DWORD,
                                   BG_FILE_RANGE[]) override;
  IFACEMETHODIMP SetFileACLFlags(DWORD) override;
  IFACEMETHODIMP GetFileACLFlags(DWORD*) override;

  // IBackgroundCopyJob4:
  IFACEMETHODIMP SetPeerCachingFlags(DWORD) override;
  IFACEMETHODIMP GetPeerCachingFlags(DWORD*) override;
  IFACEMETHODIMP GetOwnerIntegrityLevel(ULONG*) override;
  IFACEMETHODIMP GetOwnerElevationState(BOOL*) override;
  IFACEMETHODIMP SetMaximumDownloadTime(ULONG) override;
  IFACEMETHODIMP GetMaximumDownloadTime(ULONG*) override;

  // IBackgroundCopyJob5:
  IFACEMETHODIMP SetProperty(BITS_JOB_PROPERTY_ID property_id,
                             BITS_JOB_PROPERTY_VALUE property_value) override;
  IFACEMETHODIMP GetProperty(BITS_JOB_PROPERTY_ID property_id,
                             BITS_JOB_PROPERTY_VALUE* property_value) override;

 private:
  ~FakeBitsJob() override = default;

  mutable base::Lock lock_;
  std::wstring display_name_ GUARDED_BY(lock_);
  const GUID id_;
  const FILETIME creation_time_;
  std::vector<Microsoft::WRL::ComPtr<FakeBitsFile>> files_ GUARDED_BY(lock_);
  BG_JOB_STATE state_ GUARDED_BY(lock_) = BG_JOB_STATE_SUSPENDED;
  std::optional<HRESULT> error_code_ GUARDED_BY(lock_);
  BG_JOB_PROGRESS progress_ GUARDED_BY(lock_) = {};
  std::optional<DWORD> cost_flags_ GUARDED_BY(lock_);
  int suspend_count_ GUARDED_BY(lock_) = 0;
  int resume_count_ GUARDED_BY(lock_) = 0;
  int cancel_count_ GUARDED_BY(lock_) = 0;
  int get_state_count_ GUARDED_BY(lock_) = 0;
};

IFACEMETHODIMP FakeBitsJob::AddFileSet(ULONG /*file_count*/,
                                       BG_FILE_INFO* /*file_set*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::AddFile(const wchar_t* remote_url,
                                    const wchar_t* local_name) {
  base::AutoLock lock(lock_);
  files_.push_back(Microsoft::WRL::Make<FakeBitsFile>(
      remote_url ? remote_url : L"", local_name ? local_name : L""));
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::EnumFiles(IEnumBackgroundCopyFiles** enum_files) {
  if (!enum_files) {
    return E_POINTER;
  }
  std::vector<Microsoft::WRL::ComPtr<FakeBitsFile>> files_copy;
  {
    base::AutoLock lock(lock_);
    files_copy = files_;
  }
  auto enumerator = Microsoft::WRL::Make<FakeComEnumerator<
      IEnumBackgroundCopyFiles, IBackgroundCopyFile, FakeBitsFile>>(
      std::move(files_copy));
  *enum_files = enumerator.Detach();
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::Suspend() {
  base::AutoLock lock(lock_);
  ++suspend_count_;
  state_ = BG_JOB_STATE_SUSPENDED;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::Resume() {
  base::AutoLock lock(lock_);
  ++resume_count_;
  if (state_ == BG_JOB_STATE_SUSPENDED || state_ == BG_JOB_STATE_ERROR) {
    state_ = BG_JOB_STATE_QUEUED;
  }
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::Cancel() {
  base::AutoLock lock(lock_);
  ++cancel_count_;
  state_ = BG_JOB_STATE_CANCELLED;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::Complete() {
  base::AutoLock lock(lock_);
  state_ = BG_JOB_STATE_ACKNOWLEDGED;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetId(GUID* id) {
  if (!id) {
    return E_POINTER;
  }
  *id = id_;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetType(BG_JOB_TYPE* type) {
  if (!type) {
    return E_POINTER;
  }
  *type = BG_JOB_TYPE_DOWNLOAD;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetProgress(BG_JOB_PROGRESS* progress) {
  if (!progress) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  *progress = progress_;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetTimes(BG_JOB_TIMES* times) {
  if (!times) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  *times = {};
  times->CreationTime = creation_time_;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetState(BG_JOB_STATE* state) {
  if (!state) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  ++get_state_count_;
  *state = state_;
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetError(IBackgroundCopyError** error) {
  if (!error) {
    return E_POINTER;
  }
  std::optional<HRESULT> error_code;
  {
    base::AutoLock lock(lock_);
    error_code = error_code_;
  }
  if (!error_code) {
    return E_FAIL;
  }
  *error = Microsoft::WRL::Make<FakeBitsError>(*error_code).Detach();
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetOwner(wchar_t** /*owner*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetDisplayName(const wchar_t* display_name) {
  base::AutoLock lock(lock_);
  display_name_ = display_name ? display_name : L"";
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetDisplayName(wchar_t** display_name) {
  base::AutoLock lock(lock_);
  return ::SHStrDupW(display_name_.c_str(), display_name);
}

IFACEMETHODIMP FakeBitsJob::SetDescription(const wchar_t* /*description*/) {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetDescription(wchar_t** description) {
  return ::SHStrDupW(L"", description);
}

IFACEMETHODIMP FakeBitsJob::SetPriority(BG_JOB_PRIORITY /*priority*/) {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetPriority(BG_JOB_PRIORITY* /*priority*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetNotifyFlags(ULONG /*flags*/) {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetNotifyFlags(ULONG* /*flags*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetNotifyInterface(IUnknown* /*notify_interface*/) {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetNotifyInterface(
    IUnknown** /*notify_interface*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetMinimumRetryDelay(ULONG /*seconds*/) {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetMinimumRetryDelay(ULONG* /*seconds*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetNoProgressTimeout(ULONG /*seconds*/) {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetNoProgressTimeout(ULONG* /*seconds*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetErrorCount(ULONG* /*errors*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetProxySettings(
    BG_JOB_PROXY_USAGE /*proxy_usage*/,
    const wchar_t* /*proxy_list*/,
    const wchar_t* /*proxy_bypass_list*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetProxySettings(
    BG_JOB_PROXY_USAGE* /*proxy_usage*/,
    wchar_t** /*proxy_list*/,
    wchar_t** /*proxy_bypass_list*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::TakeOwnership() {
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::SetNotifyCmdLine(const wchar_t* /*program*/,
                                             const wchar_t* /*parameters*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetNotifyCmdLine(wchar_t** /*program*/,
                                             wchar_t** /*parameters*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetReplyProgress(
    BG_JOB_REPLY_PROGRESS* /*progress*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetReplyData(byte** /*buffer*/,
                                         UINT64* /*length*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetReplyFileName(
    const wchar_t* /*reply_file_name*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetReplyFileName(wchar_t** /*reply_file_name*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetCredentials(
    BG_AUTH_CREDENTIALS* /*credentials*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::RemoveCredentials(BG_AUTH_TARGET /*target*/,
                                              BG_AUTH_SCHEME /*scheme*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::ReplaceRemotePrefix(const wchar_t* /*old_prefix*/,
                                                const wchar_t* /*new_prefix*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::AddFileWithRanges(const wchar_t* /*remote_url*/,
                                              const wchar_t* /*local_name*/,
                                              DWORD /*range_count*/,
                                              BG_FILE_RANGE /*ranges*/[]) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetFileACLFlags(DWORD /*flags*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetFileACLFlags(DWORD* /*flags*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetPeerCachingFlags(DWORD /*flags*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetPeerCachingFlags(DWORD* /*flags*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetOwnerIntegrityLevel(ULONG* /*level*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetOwnerElevationState(BOOL* /*elevated*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetMaximumDownloadTime(ULONG /*timeout*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::GetMaximumDownloadTime(ULONG* /*timeout*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsJob::SetProperty(
    BITS_JOB_PROPERTY_ID property_id,
    BITS_JOB_PROPERTY_VALUE property_value) {
  base::AutoLock lock(lock_);
  if (property_id == BITS_JOB_PROPERTY_ID_COST_FLAGS) {
    cost_flags_ = property_value.Dword;
  }
  return S_OK;
}

IFACEMETHODIMP FakeBitsJob::GetProperty(
    BITS_JOB_PROPERTY_ID property_id,
    BITS_JOB_PROPERTY_VALUE* property_value) {
  if (!property_value) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  if (property_id == BITS_JOB_PROPERTY_ID_COST_FLAGS) {
    property_value->Dword =
        cost_flags_.value_or(BITS_COST_STATE_TRANSFER_STANDARD);
    return S_OK;
  }
  return E_FAIL;
}

class FakeBitsManager final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IBackgroundCopyManager> {
 public:
  void SetCreateJobHr(HRESULT hr) {
    base::AutoLock lock(lock_);
    create_job_hr_ = hr;
  }

  // Retains `started` and `release` until `ClearCreateJobHooks()` is called.
  void SetBlockCreateJob(base::TestWaitableEvent* started,
                         base::TestWaitableEvent* release) {
    base::AutoLock lock(lock_);
    create_job_started_ = started;
    create_job_release_ = release;
  }

  void ClearCreateJobHooks() {
    base::AutoLock lock(lock_);
    create_job_started_ = nullptr;
    create_job_release_ = nullptr;
  }

  std::vector<Microsoft::WRL::ComPtr<FakeBitsJob>> jobs() const {
    base::AutoLock lock(lock_);
    return jobs_;
  }

  int create_job_calls() const {
    base::AutoLock lock(lock_);
    return create_job_calls_;
  }

  // IBackgroundCopyManager:
  IFACEMETHODIMP CreateJob(const wchar_t* display_name,
                           BG_JOB_TYPE,
                           GUID* job_id,
                           IBackgroundCopyJob** job) override;
  IFACEMETHODIMP GetJob(REFGUID, IBackgroundCopyJob**) override;
  IFACEMETHODIMP EnumJobs(DWORD, IEnumBackgroundCopyJobs** enum_jobs) override;
  IFACEMETHODIMP GetErrorDescription(HRESULT, DWORD, wchar_t**) override;

 private:
  ~FakeBitsManager() override = default;

  mutable base::Lock lock_;
  std::vector<Microsoft::WRL::ComPtr<FakeBitsJob>> jobs_ GUARDED_BY(lock_);
  HRESULT create_job_hr_ GUARDED_BY(lock_) = S_OK;
  int create_job_calls_ GUARDED_BY(lock_) = 0;
  raw_ptr<base::TestWaitableEvent> create_job_started_ GUARDED_BY(lock_) =
      nullptr;
  raw_ptr<base::TestWaitableEvent> create_job_release_ GUARDED_BY(lock_) =
      nullptr;
};

IFACEMETHODIMP FakeBitsManager::CreateJob(const wchar_t* display_name,
                                          BG_JOB_TYPE /*type*/,
                                          GUID* job_id,
                                          IBackgroundCopyJob** job_out) {
  base::TestWaitableEvent* started = nullptr;
  base::TestWaitableEvent* release = nullptr;
  HRESULT hr = S_OK;
  int job_num = 0;
  {
    base::AutoLock lock(lock_);
    job_num = ++create_job_calls_;
    started = create_job_started_;
    release = create_job_release_;
    hr = create_job_hr_;
  }
  if (started) {
    started->Signal();
  }
  if (release) {
    release->Wait();
  }
  if (FAILED(hr)) {
    return hr;
  }
  GUID id = {};
  id.Data1 = base::checked_cast<unsigned long>(job_num);
  if (job_id) {
    *job_id = id;
  }
  Microsoft::WRL::ComPtr<FakeBitsJob> job =
      Microsoft::WRL::Make<FakeBitsJob>(display_name ? display_name : L"", id);
  {
    base::AutoLock lock(lock_);
    jobs_.push_back(job);
  }
  *job_out = job.Detach();
  return S_OK;
}

IFACEMETHODIMP FakeBitsManager::GetJob(REFGUID /*job_id*/,
                                       IBackgroundCopyJob** /*job*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeBitsManager::EnumJobs(DWORD /*flags*/,
                                         IEnumBackgroundCopyJobs** enum_jobs) {
  if (!enum_jobs) {
    return E_POINTER;
  }
  std::vector<Microsoft::WRL::ComPtr<FakeBitsJob>> active_jobs;
  {
    base::AutoLock lock(lock_);
    for (const Microsoft::WRL::ComPtr<FakeBitsJob>& job : jobs_) {
      if (job->cancel_count() == 0) {
        active_jobs.push_back(job);
      }
    }
  }
  auto enumerator =
      Microsoft::WRL::Make<FakeComEnumerator<IEnumBackgroundCopyJobs,
                                             IBackgroundCopyJob, FakeBitsJob>>(
          std::move(active_jobs));
  *enum_jobs = enumerator.Detach();
  return S_OK;
}

IFACEMETHODIMP FakeBitsManager::GetErrorDescription(
    HRESULT /*hr*/,
    DWORD /*language_id*/,
    wchar_t** /*error_description*/) {
  return E_NOTIMPL;
}

class RecordingSuccessorDownloader final : public CrxDownloader {
 public:
  RecordingSuccessorDownloader() = default;

  const std::vector<GURL>& urls() const { return urls_; }

 private:
  ~RecordingSuccessorDownloader() override = default;

  // CrxDownloader:
  CancelCallback DoStartDownload(const GURL& url) override;

  std::vector<GURL> urls_;
};

CancelCallback RecordingSuccessorDownloader::DoStartDownload(const GURL& url) {
  urls_.push_back(url);
  OnDownloadComplete(
      /*is_handled=*/false,
      {.error = std::to_underlying(CrxDownloaderError::GENERIC_ERROR)},
      {.url = url,
       .downloader = DownloadMetrics::kNone,
       .error = std::to_underlying(CrxDownloaderError::GENERIC_ERROR)});
  return base::DoNothing();
}

}  // namespace

class BackgroundDownloaderWinTest : public testing::Test {
 protected:
  // testing::Test:
  void TearDown() override;

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<BackgroundDownloader> downloader_ =
      base::MakeRefCounted<BackgroundDownloader>(
          nullptr,
          "BackgroundDownloaderWinTest",
          /*allow_updates_on_metered_connection=*/true);
};

void BackgroundDownloaderWinTest::TearDown() {
  base::FilePath dir;
  ASSERT_TRUE(base::GetSecureTempDirectory(&dir));
  CleanupDirectoriesOlderThan(dir, kTestDirMatcher, base::Seconds(0));
}

TEST_F(BackgroundDownloaderWinTest, CleansStaleDownloads) {
  base::FilePath download_dir_path;
  ASSERT_TRUE(base::CreateNewTempDirectory(kTestDirPrefix, &download_dir_path));
  ASSERT_TRUE(base::WriteFile(download_dir_path.Append(kTestDownloadFilename),
                              kTestDownloadContent));

  // Manipulate the creation time of the directory.
  FILETIME creation_filetime =
      (base::Time::NowFromSystemTime() - base::Days(5)).ToFileTime();
  base::File download_dir(download_dir_path,
                          base::File::FLAG_OPEN |
                              base::File::FLAG_WIN_BACKUP_SEMANTICS |
                              base::File::FLAG_WRITE_ATTRIBUTES);
  ASSERT_TRUE(download_dir.IsValid());
  ASSERT_TRUE(::SetFileTime(download_dir.GetPlatformFile(), &creation_filetime,
                            NULL, NULL));
  download_dir.Close();
  downloader_->CleanupStaleDownloads();
  EXPECT_FALSE(base::DirectoryExists(download_dir_path));
}

TEST_F(BackgroundDownloaderWinTest, RetainsRecentDownloads) {
  base::FilePath download_dir_path;
  ASSERT_TRUE(base::CreateNewTempDirectory(kTestDirPrefix, &download_dir_path));
  ASSERT_TRUE(base::WriteFile(download_dir_path.Append(kTestDownloadFilename),
                              kTestDownloadContent));
  downloader_->CleanupStaleDownloads();
  EXPECT_TRUE(base::DirectoryExists(download_dir_path));
}

class BackgroundDownloaderWinMockTest : public testing::Test {
 protected:
  // testing::Test:
  void TearDown() override;

  scoped_refptr<BackgroundDownloader> MakeDownloader(
      scoped_refptr<CrxDownloader> successor,
      bool allow_updates_on_metered_connection) {
    Microsoft::WRL::ComPtr<FakeBitsManager> manager = bits_manager_;
    return base::MakeRefCounted<BackgroundDownloader>(
        base::PassKey<BackgroundDownloaderWinMockTest>(), std::move(successor),
        "BackgroundDownloaderWinTest", allow_updates_on_metered_connection,
        base::BindLambdaForTesting(
            [manager](Microsoft::WRL::ComPtr<IBackgroundCopyManager>* out) {
              *out = manager;
              return S_OK;
            }));
  }

  CancelCallback StartAndWaitForTimer(
      BackgroundDownloader* downloader,
      const GURL& url,
      base::test::TestFuture<CrxDownloader::Result>& done) {
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        url, std::string(64, 'a'), base::DoNothing(),
        done.GetCallback<const CrxDownloader::Result&>());
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_TRUE(HasTimer(downloader));
    return cancel;
  }

  static bool HasComHandles(const BackgroundDownloader* downloader) {
    return downloader->job_ != nullptr || downloader->bits_manager_ != nullptr;
  }

  static bool HasTimer(const BackgroundDownloader* downloader) {
    return downloader->timer_ != nullptr && downloader->timer_->IsRunning();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  Microsoft::WRL::ComPtr<FakeBitsManager> bits_manager_ =
      Microsoft::WRL::Make<FakeBitsManager>();
};

void BackgroundDownloaderWinMockTest::TearDown() {
  bits_manager_->ClearCreateJobHooks();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  for (const Microsoft::WRL::ComPtr<FakeBitsJob>& job : bits_manager_->jobs()) {
    if (const base::FilePath path = job->first_local_path(); !path.empty()) {
      base::DeletePathRecursively(path.DirName());
    }
  }
}

TEST_F(BackgroundDownloaderWinMockTest, CostPolicyOnCreateAndReopen) {
  const GURL allowed_url("https://example.com/allowed.crx3");
  {
    scoped_refptr<BackgroundDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/true);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel =
        StartAndWaitForTimer(downloader.get(), allowed_url, done);
    ASSERT_EQ(bits_manager_->jobs().size(), 1u);
    EXPECT_EQ(bits_manager_->jobs().back()->cost_flags(), std::nullopt);
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    ASSERT_TRUE(done.Wait());
  }

  {
    // Reopening a never-restricted job must leave its cost flags unset.
    scoped_refptr<BackgroundDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/true);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel =
        StartAndWaitForTimer(downloader.get(), allowed_url, done);
    EXPECT_EQ(bits_manager_->create_job_calls(), 1);
    EXPECT_EQ(bits_manager_->jobs().back()->cost_flags(), std::nullopt);
    std::move(cancel).Run(CancelMode::kDeletePartialDownload);
    ASSERT_TRUE(done.Wait());
  }

  const GURL metered_url("https://example.com/disallowed.crx3");
  Microsoft::WRL::ComPtr<FakeBitsJob> job;
  {
    scoped_refptr<BackgroundDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel =
        StartAndWaitForTimer(downloader.get(), metered_url, done);
    ASSERT_EQ(bits_manager_->jobs().size(), 2u);
    job = bits_manager_->jobs().back();
    EXPECT_EQ(job->cost_flags(),
              std::optional<DWORD>(BITS_COST_STATE_UNRESTRICTED |
                                   BITS_COST_OPTION_IGNORE_CONGESTION));
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    ASSERT_TRUE(done.Wait());
  }

  {
    scoped_refptr<BackgroundDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/true);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel =
        StartAndWaitForTimer(downloader.get(), metered_url, done);
    EXPECT_EQ(bits_manager_->create_job_calls(), 2);
    EXPECT_EQ(job->cost_flags(),
              std::optional<DWORD>(BITS_COST_STATE_TRANSFER_STANDARD));
    std::move(cancel).Run(CancelMode::kDeletePartialDownload);
    ASSERT_TRUE(done.Wait());
  }
}

TEST_F(BackgroundDownloaderWinMockTest,
       CancelKeepPartialDownloadSuspendsAndReopens) {
  const GURL url("https://example.com/update.crx3");
  auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
  scoped_refptr<BackgroundDownloader> downloader1 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done1;
  CancelCallback cancel1 = StartAndWaitForTimer(downloader1.get(), url, done1);
  ASSERT_EQ(bits_manager_->jobs().size(), 1u);
  Microsoft::WRL::ComPtr<FakeBitsJob> job = bits_manager_->jobs().front();
  job->SetState(BG_JOB_STATE_TRANSFERRING);
  job->SetProgress(500, 1000);

  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(HasTimer(downloader1.get()));
  const int polls_before_cancel = job->get_state_count();
  const base::FilePath local_path = job->first_local_path();
  ASSERT_FALSE(local_path.empty());
  ASSERT_TRUE(base::DirectoryExists(local_path.DirName()));

  std::move(cancel1).Run(CancelMode::kKeepPartialDownload);
  EXPECT_EQ(done1.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(job->suspend_count(), 1);
  EXPECT_EQ(job->cancel_count(), 0);
  EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
  EXPECT_FALSE(HasComHandles(downloader1.get()));
  EXPECT_TRUE(successor->urls().empty());

  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      downloader1->download_metrics();
  ASSERT_EQ(metrics.size(), 1u);
  EXPECT_EQ(metrics[0].downloader, CrxDownloader::DownloadMetrics::kBits);
  EXPECT_EQ(metrics[0].error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(metrics[0].downloaded_bytes, 500);
  EXPECT_EQ(metrics[0].total_bytes, 1000);

  task_environment_.FastForwardBy(base::Minutes(20));
  EXPECT_EQ(job->get_state_count(), polls_before_cancel);
  EXPECT_TRUE(successor->urls().empty());

  scoped_refptr<BackgroundDownloader> downloader2 =
      MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done2;
  CancelCallback cancel2 = StartAndWaitForTimer(downloader2.get(), url, done2);
  EXPECT_EQ(bits_manager_->create_job_calls(), 1);
  EXPECT_EQ(job->resume_count(), 2);
  EXPECT_EQ(job->cost_flags(),
            std::optional<DWORD>(BITS_COST_STATE_UNRESTRICTED |
                                 BITS_COST_OPTION_IGNORE_CONGESTION));

  std::move(cancel2).Run(CancelMode::kDeletePartialDownload);
  EXPECT_EQ(done2.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
}

TEST_F(BackgroundDownloaderWinMockTest,
       CancelDeletePartialDownloadPurgesJobAndTempDir) {
  auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
  scoped_refptr<BackgroundDownloader> downloader =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done;
  CancelCallback cancel = StartAndWaitForTimer(
      downloader.get(), GURL("https://example.com/update.crx3"), done);
  ASSERT_EQ(bits_manager_->jobs().size(), 1u);
  Microsoft::WRL::ComPtr<FakeBitsJob> job = bits_manager_->jobs().front();
  const base::FilePath local_path = job->first_local_path();
  ASSERT_TRUE(base::WriteFile(local_path, kTestDownloadContent));

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  EXPECT_EQ(done.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(job->cancel_count(), 1);
  EXPECT_EQ(job->suspend_count(), 0);
  EXPECT_FALSE(base::PathExists(local_path));
  EXPECT_FALSE(base::DirectoryExists(local_path.DirName()));
  EXPECT_FALSE(HasComHandles(downloader.get()));
  EXPECT_TRUE(successor->urls().empty());
}

TEST_F(BackgroundDownloaderWinMockTest,
       CancelDuringBeginDownloadCompletesOnce) {
  auto run_blocked_cancel = [&](HRESULT create_job_hr, const GURL& url) {
    base::TestWaitableEvent create_started;
    base::TestWaitableEvent release_create;
    bits_manager_->SetCreateJobHr(create_job_hr);
    // `bits_manager_` is a fixture member that outlives `clear_hooks`.
    base::ScopedClosureRunner clear_hooks(
        base::BindOnce(&FakeBitsManager::ClearCreateJobHooks,
                       base::Unretained(bits_manager_.Get())));
    bits_manager_->SetBlockCreateJob(&create_started, &release_create);

    auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
    scoped_refptr<BackgroundDownloader> downloader = MakeDownloader(
        successor, /*allow_updates_on_metered_connection=*/false);
    int completion_count = 0;
    std::optional<CrxDownloader::Result> result;
    base::RunLoop run_loop;
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        url, std::string(64, 'a'), base::DoNothing(),
        base::BindLambdaForTesting([&](const CrxDownloader::Result& r) {
          ++completion_count;
          result = r;
          run_loop.Quit();
        }));

    create_started.Wait();
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    release_create.Signal();
    run_loop.Run();
    EXPECT_FALSE(HasTimer(downloader.get()));

    task_environment_.FastForwardBy(base::Minutes(20));
    EXPECT_EQ(completion_count, 1);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->error, std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_FALSE(HasTimer(downloader.get()));
    EXPECT_TRUE(successor->urls().empty());
  };

  run_blocked_cancel(S_OK, GURL("https://example.com/blocked_ok.crx3"));
  ASSERT_EQ(bits_manager_->jobs().size(), 1u);
  EXPECT_EQ(bits_manager_->jobs().front()->suspend_count(), 1);
  EXPECT_EQ(bits_manager_->jobs().front()->cancel_count(), 0);
  EXPECT_EQ(bits_manager_->jobs().front()->get_state_count(), 0);

  run_blocked_cancel(E_FAIL, GURL("https://example.com/blocked_fail.crx3"));
  EXPECT_EQ(bits_manager_->jobs().size(), 1u);
}

TEST_F(BackgroundDownloaderWinMockTest,
       CancelBeforeBeginDownloadRunsSkipsJobCreation) {
  auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
  scoped_refptr<BackgroundDownloader> downloader =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done;
  {
    base::ScopedThreadPoolExecutionFence fence;
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        GURL("https://example.com/early_cancel.crx3"), std::string(64, 'a'),
        base::DoNothing(), done.GetCallback<const CrxDownloader::Result&>());
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  }

  EXPECT_EQ(done.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(bits_manager_->create_job_calls(), 0);
  EXPECT_FALSE(HasTimer(downloader.get()));
  EXPECT_FALSE(HasComHandles(downloader.get()));
  EXPECT_TRUE(successor->urls().empty());
}

TEST_F(BackgroundDownloaderWinMockTest,
       CostBlockedTransientErrorSuspendsWhenStuck) {
  for (bool allow_metered : {false, true}) {
    auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
    scoped_refptr<BackgroundDownloader> downloader =
        MakeDownloader(successor, allow_metered);
    base::test::TestFuture<CrxDownloader::Result> done;
    StartAndWaitForTimer(
        downloader.get(),
        GURL(allow_metered
                 ? "https://example.com/cost_blocked_allowed.crx3"
                 : "https://example.com/cost_blocked_disallowed.crx3"),
        done);
    Microsoft::WRL::ComPtr<FakeBitsJob> job = bits_manager_->jobs().back();
    job->SetState(BG_JOB_STATE_TRANSIENT_ERROR);
    job->SetError(static_cast<HRESULT>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    const base::FilePath local_path = job->first_local_path();
    ASSERT_FALSE(local_path.empty());
    ASSERT_TRUE(base::DirectoryExists(local_path.DirName()));

    // While not yet stuck (< 15 minutes), polling continues without failing.
    task_environment_.FastForwardBy(base::Minutes(5));
    EXPECT_FALSE(done.IsReady());
    EXPECT_TRUE(HasTimer(downloader.get()));
    EXPECT_EQ(job->suspend_count(), 0);
    EXPECT_EQ(job->cancel_count(), 0);

    // Once past the 15-minute stuck threshold, the job is suspended cleanly.
    task_environment_.FastForwardBy(base::Minutes(11));
    EXPECT_TRUE(done.IsReady());
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(done.Get().extra_code1,
              static_cast<int>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    ASSERT_EQ(downloader->download_metrics().size(), 1u);
    EXPECT_EQ(downloader->download_metrics()[0].error,
              static_cast<int>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    EXPECT_EQ(job->suspend_count(), 1);
    EXPECT_EQ(job->cancel_count(), 0);
    EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
    EXPECT_FALSE(HasTimer(downloader.get()));
    EXPECT_FALSE(HasComHandles(downloader.get()));
    EXPECT_TRUE(successor->urls().empty());

    const int polls_after_suspend = job->get_state_count();
    task_environment_.FastForwardBy(base::Minutes(20));
    EXPECT_EQ(job->get_state_count(), polls_after_suspend);
    EXPECT_TRUE(successor->urls().empty());
  }
}

TEST_F(BackgroundDownloaderWinMockTest, CostBlockedErrorAndQueuedRetrySuspend) {
  {
    auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
    scoped_refptr<BackgroundDownloader> downloader = MakeDownloader(
        successor, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    StartAndWaitForTimer(downloader.get(),
                         GURL("https://example.com/cost_blocked_error.crx3"),
                         done);
    ASSERT_EQ(bits_manager_->jobs().size(), 1u);
    Microsoft::WRL::ComPtr<FakeBitsJob> job = bits_manager_->jobs().back();
    job->SetState(BG_JOB_STATE_ERROR);
    job->SetError(static_cast<HRESULT>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    const base::FilePath local_path = job->first_local_path();
    ASSERT_FALSE(local_path.empty());

    task_environment_.FastForwardBy(base::Seconds(5));
    ASSERT_TRUE(done.IsReady());
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(done.Get().extra_code1,
              static_cast<int>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    ASSERT_EQ(downloader->download_metrics().size(), 1u);
    EXPECT_EQ(downloader->download_metrics()[0].error,
              static_cast<int>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    EXPECT_EQ(job->suspend_count(), 1);
    EXPECT_EQ(job->cancel_count(), 0);
    EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
    EXPECT_TRUE(successor->urls().empty());
  }

  {
    auto successor = base::MakeRefCounted<RecordingSuccessorDownloader>();
    scoped_refptr<BackgroundDownloader> downloader = MakeDownloader(
        successor, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    StartAndWaitForTimer(downloader.get(),
                         GURL("https://example.com/cost_blocked_queued.crx3"),
                         done);
    ASSERT_EQ(bits_manager_->jobs().size(), 2u);
    Microsoft::WRL::ComPtr<FakeBitsJob> job = bits_manager_->jobs().back();
    job->SetState(BG_JOB_STATE_TRANSIENT_ERROR);
    job->SetError(static_cast<HRESULT>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    const base::FilePath local_path = job->first_local_path();
    ASSERT_FALSE(local_path.empty());

    task_environment_.FastForwardBy(base::Seconds(5));
    EXPECT_FALSE(done.IsReady());
    job->SetState(BG_JOB_STATE_QUEUED);

    task_environment_.FastForwardBy(base::Minutes(16));
    ASSERT_TRUE(done.IsReady());
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(done.Get().extra_code1,
              static_cast<int>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    ASSERT_EQ(downloader->download_metrics().size(), 1u);
    EXPECT_EQ(downloader->download_metrics()[0].error,
              static_cast<int>(BG_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    EXPECT_EQ(job->suspend_count(), 1);
    EXPECT_EQ(job->cancel_count(), 0);
    EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
    EXPECT_TRUE(successor->urls().empty());
  }
}

}  // namespace update_client
