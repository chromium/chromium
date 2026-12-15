// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/on_device_translation/library_source.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "components/on_device_translation/features.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/bundle_utils.h"
#else
#include "chrome/browser/browser_process.h"
#include "chrome/browser/on_device_translation/component_updater_library_source.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace on_device_translation {

// static
std::unique_ptr<TranslateKitLibrarySource> TranslateKitLibrarySource::Create() {
  base::FilePath library_path = GetTranslateKitBinaryPathFromCommandLine();
  if (!library_path.empty()) {
    return std::make_unique<FixedPathLibrarySource>(std::move(library_path));
  }
#if BUILDFLAG(IS_ANDROID)
  return std::make_unique<BundledLibrarySource>(base::BindOnce([]() {
    return base::FilePath(base::android::BundleUtils::ResolveLibraryPath(
        "translatekit", /*split_name=*/""));
  }));
#else
  return std::make_unique<ComponentUpdaterLibrarySource>(
      g_browser_process->local_state());
#endif  // BUILDFLAG(IS_ANDROID)
}

void TranslateKitLibrarySource::SetClient(Client* client) {
  CHECK(!client_);
  CHECK(client);
  client_ = client;
}

bool TranslateKitLibrarySource::IsSupported() const {
  return true;
}

void TranslateKitLibrarySource::Load(base::OnceClosure callback) {
  std::move(callback).Run();
}

void TranslateKitLibrarySource::Install() {}

void TranslateKitLibrarySource::Shutdown() {
  client_ = nullptr;
}

FixedPathLibrarySource::FixedPathLibrarySource(base::FilePath library_path)
    : library_path_(std::move(library_path)) {}

FixedPathLibrarySource::~FixedPathLibrarySource() = default;

bool FixedPathLibrarySource::IsSupported() const {
  return !library_path_.empty();
}

base::FilePath FixedPathLibrarySource::GetLibraryPath() const {
  return library_path_;
}

BundledLibrarySource::BundledLibrarySource(PathResolver path_resolver)
    : path_resolver_(std::move(path_resolver)) {
  CHECK(path_resolver_);
}

BundledLibrarySource::~BundledLibrarySource() = default;

bool BundledLibrarySource::IsSupported() const {
  return !loaded_ || !library_path_.empty();
}

base::FilePath BundledLibrarySource::GetLibraryPath() const {
  return library_path_;
}

void BundledLibrarySource::Load(base::OnceClosure callback) {
  if (is_shut_down_) {
    return;
  }
  if (loaded_) {
    std::move(callback).Run();
    return;
  }
  load_callbacks_.push_back(std::move(callback));
  if (load_callbacks_.size() == 1) {
    // `USER_VISIBLE` because `Translator.create()` and `availability()` await
    // this path resolution.
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
        std::move(path_resolver_),
        base::BindOnce(&BundledLibrarySource::OnPathResolved,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void BundledLibrarySource::Shutdown() {
  is_shut_down_ = true;
  weak_ptr_factory_.InvalidateWeakPtrs();
  load_callbacks_.clear();
  path_resolver_.Reset();
  TranslateKitLibrarySource::Shutdown();
}

void BundledLibrarySource::OnPathResolved(base::FilePath library_path) {
  library_path_ = std::move(library_path);
  loaded_ = true;
  // Move callbacks to the stack before notifying `client()` in case an
  // observer destroys the installer synchronously.
  std::vector<base::OnceClosure> callbacks = std::exchange(load_callbacks_, {});
  if (!library_path_.empty() && client()) {
    client()->OnLibraryChanged();
  }
  for (base::OnceClosure& callback : callbacks) {
    std::move(callback).Run();
  }
}

}  // namespace on_device_translation
