// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/speech/soda/soda_client_impl.h"

#include <map>
#include <tuple>

#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/native_library.h"
#include "base/no_destructor.h"
#include "base/scoped_native_library.h"
#include "base/synchronization/lock.h"
#include "build/build_config.h"
#include "media/base/media_switches.h"
#include "partition_alloc/memory_reclaimer.h"

namespace soda {

namespace {

// Protects access to `loaded_libraries` across sequences.
base::Lock& GetLoadedLibrariesLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}

// Keeps loaded SODA native libraries alive for the lifetime of the utility
// process. Repeatedly unloading and reloading the SODA shared library across
// SodaClientImpl instances re-runs C++ static initializers on every load
// (leaking Windows TLS slots until TlsAlloc() aborts the process with
// TLS_OUT_OF_INDEXES, and re-registering protobuf descriptors).
base::ScopedNativeLibrary& GetOrLoadSodaLibrary(
    const base::FilePath& library_path) {
  GetLoadedLibrariesLock().AssertAcquired();
  static base::NoDestructor<std::map<base::FilePath, base::ScopedNativeLibrary>>
      loaded_libraries;
  auto [it, inserted] =
      loaded_libraries->try_emplace(library_path, library_path);
  if (!inserted && !it->second.is_valid()) {
    it->second = base::ScopedNativeLibrary(library_path);
  }
  return it->second;
}

}  // namespace

SodaClientImpl::SodaClientImpl(base::FilePath library_path) {
  bool is_valid = false;
  base::NativeLibraryLoadError load_error;
  {
    base::AutoLock auto_lock(GetLoadedLibrariesLock());
    base::ScopedNativeLibrary& lib = GetOrLoadSodaLibrary(library_path);
    is_valid = lib.is_valid();
    create_soda_func_ = reinterpret_cast<CreateSodaFunction>(
        lib.GetFunctionPointer("CreateExtendedSodaAsync"));
    delete_soda_func_ = reinterpret_cast<DeleteSodaFunction>(
        lib.GetFunctionPointer("DeleteExtendedSodaAsync"));
    add_audio_func_ = reinterpret_cast<AddAudioFunction>(
        lib.GetFunctionPointer("ExtendedAddAudio"));
    mark_done_func_ = reinterpret_cast<MarkDoneFunction>(
        lib.GetFunctionPointer("ExtendedSodaMarkDone"));
    soda_start_func_ = reinterpret_cast<SodaStartFunction>(
        lib.GetFunctionPointer("ExtendedSodaStart"));
    update_recognition_context_func_ =
        reinterpret_cast<UpdateRecognitionContextFunction>(
            lib.GetFunctionPointer("UpdateRecognitionContext"));
    if (!is_valid) {
      load_error = *lib.GetError();
    }
  }

  if (!is_valid) {
    LOG(ERROR) << "SODA binary at " << library_path.value()
               << " could not be loaded.";
    LOG(ERROR) << "Error: " << load_error.ToString();
    DCHECK(false);
  }

  // We do not need to check the |update_recognition_context_func_| since it is
  // not available in old SODA versions.
  DCHECK(create_soda_func_);
  DCHECK(delete_soda_func_);
  DCHECK(add_audio_func_);
  DCHECK(mark_done_func_);
  DCHECK(soda_start_func_);

  if (!is_valid) {
    load_soda_result_ = LoadSodaResultValue::kBinaryInvalid;

    if (base::FeatureList::IsEnabled(media::kLogSodaLoadFailures)) {
      base::debug::DumpWithoutCrashing();
    }
  } else if (!(create_soda_func_ && delete_soda_func_ && add_audio_func_ &&
               soda_start_func_ && mark_done_func_)) {
    load_soda_result_ = LoadSodaResultValue::kFunctionPointerInvalid;
  } else {
    load_soda_result_ = LoadSodaResultValue::kSuccess;
  }

  base::UmaHistogramEnumeration("Accessibility.LiveCaption.LoadSodaResult",
                                load_soda_result_);

#if BUILDFLAG(IS_WIN)
  if (load_soda_result_ == LoadSodaResultValue::kBinaryInvalid) {
    base::UmaHistogramSparse("Accessibility.LiveCaption.LoadSodaErrorCode",
                             load_error.code);
  }
#endif  // BUILDFLAG(IS_WIN)
}

NO_SANITIZE("cfi-icall")
SodaClientImpl::~SodaClientImpl() {
  Destroy();
}

NO_SANITIZE("cfi-icall")
void SodaClientImpl::AddAudio(const char* audio_buffer, int audio_buffer_size) {
  if (load_soda_result_ != LoadSodaResultValue::kSuccess) {
    return;
  }

  add_audio_func_(soda_async_handle_, audio_buffer, audio_buffer_size);

  // Regularly tell PartitionAlloc to return unused heap to the OS to reduce
  // ongoing committed memory usage.
  audio_bytes_since_reclaim_ += audio_buffer_size;
  if (audio_bytes_since_reclaim_ >= kAudioBytesPerReclaim) {
    audio_bytes_since_reclaim_ = 0;
    ::partition_alloc::MemoryReclaimer::Instance()->ReclaimAll();
  }
}

NO_SANITIZE("cfi-icall")
void SodaClientImpl::MarkDone() {
  if (load_soda_result_ != LoadSodaResultValue::kSuccess) {
    return;
  }
  mark_done_func_(soda_async_handle_);
}

bool SodaClientImpl::DidAudioPropertyChange(int sample_rate,
                                            int channel_count) {
  return sample_rate != sample_rate_ || channel_count != channel_count_;
}

NO_SANITIZE("cfi-icall")
void SodaClientImpl::Reset(const SerializedSodaConfig config,
                           int sample_rate,
                           int channel_count) {
  if (load_soda_result_ != LoadSodaResultValue::kSuccess) {
    return;
  }

  Destroy();

  soda_async_handle_ = create_soda_func_(config);
  if (!soda_async_handle_) {
    return;
  }
  sample_rate_ = sample_rate;
  channel_count_ = channel_count;
  is_initialized_ = true;
  soda_start_func_(soda_async_handle_);
}

NO_SANITIZE("cfi-icall")
void SodaClientImpl::Destroy() {
  if (load_soda_result_ != LoadSodaResultValue::kSuccess) {
    return;
  }

  if (IsInitialized()) {
    delete_soda_func_(soda_async_handle_.ExtractAsDangling());
    is_initialized_ = false;
    sample_rate_ = 0;
    channel_count_ = 0;
    audio_bytes_since_reclaim_ = 0;
    ::partition_alloc::MemoryReclaimer::Instance()->ReclaimAll();
  }
}

NO_SANITIZE("cfi-icall")
void SodaClientImpl::UpdateRecognitionContext(
    const RecognitionContext context) {
  if (load_soda_result_ != LoadSodaResultValue::kSuccess ||
      !update_recognition_context_func_) {
    return;
  }
  update_recognition_context_func_(soda_async_handle_, context);
}

bool SodaClientImpl::IsInitialized() {
  return is_initialized_;
}

bool SodaClientImpl::BinaryLoadedSuccessfully() {
  return load_soda_result_ == LoadSodaResultValue::kSuccess;
}

}  // namespace soda
