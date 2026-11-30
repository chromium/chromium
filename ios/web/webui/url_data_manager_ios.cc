// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/web/webui/url_data_manager_ios.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "ios/web/public/browser_state.h"
#include "ios/web/public/thread/web_task_traits.h"
#include "ios/web/public/thread/web_thread.h"
#include "ios/web/public/webui/url_data_source_ios.h"
#include "ios/web/webui/url_data_manager_ios_backend.h"
#include "ios/web/webui/url_data_source_ios_impl.h"
#include "ios/web/webui/web_ui_ios_data_source_impl.h"

namespace web {
namespace {

const char kURLDataManagerIOSKeyName[] = "url_data_manager";

base::Lock& GetDeleteLock() {
  static base::NoDestructor<base::Lock> delete_lock;
  return *delete_lock;
}

}  // namespace

// static
URLDataManagerIOS::URLDataSources* URLDataManagerIOS::data_sources_ = NULL;

// static
void URLDataManagerIOS::AddDataSourceOnIOThread(
    scoped_refptr<URLDataSourceIOSImpl> data_source,
    URLDataManagerIOSBackend* backend) {
  DCHECK_CURRENTLY_ON(web::WebThread::IO);
  backend->AddDataSource(data_source.get());
}

URLDataManagerIOS::URLDataManagerIOS() = default;

URLDataManagerIOS::~URLDataManagerIOS() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
URLDataManagerIOS* URLDataManagerIOS::FromBrowserState(
    BrowserState* browser_state) {
  if (!browser_state->GetUserData(kURLDataManagerIOSKeyName)) {
    browser_state->SetUserData(kURLDataManagerIOSKeyName,
                               std::make_unique<URLDataManagerIOS>());
  }
  return static_cast<URLDataManagerIOS*>(
      browser_state->GetUserData(kURLDataManagerIOSKeyName));
}

base::WeakPtr<URLDataManagerIOS> URLDataManagerIOS::AsWeakPtr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return weak_ptr_factory_.GetWeakPtr();
}

void URLDataManagerIOS::GetBackend(BackendCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!backend_) {
    backend_.emplace(web::GetIOThreadTaskRunner({}));
  }
  backend_.PostTaskWithThisObject(std::move(callback));
}

void URLDataManagerIOS::AddDataSource(URLDataSourceIOSImpl* source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  GetBackend(base::BindOnce(&URLDataManagerIOS::AddDataSourceOnIOThread,
                            base::WrapRefCounted(source)));
}

// static
void URLDataManagerIOS::DeleteDataSources() {
  DCHECK_CURRENTLY_ON(web::WebThread::UI);
  URLDataSources sources;
  {
    base::AutoLock lock(GetDeleteLock());
    if (!data_sources_) {
      return;
    }
    data_sources_->swap(sources);
  }
  for (size_t i = 0; i < sources.size(); ++i) {
    delete sources[i];
  }
}

// static
void URLDataManagerIOS::DeleteDataSource(
    const URLDataSourceIOSImpl* data_source) {
  // Invoked when a DataSource is no longer referenced and needs to be deleted.
  if (web::WebThread::CurrentlyOn(web::WebThread::UI)) {
    // We're on the UI thread, delete right away.
    delete data_source;
    return;
  }

  // We're not on the UI thread, add the DataSource to the list of DataSources
  // to delete.
  bool schedule_delete = false;
  {
    base::AutoLock lock(GetDeleteLock());
    if (!data_sources_) {
      data_sources_ = new URLDataSources();
    }
    schedule_delete = data_sources_->empty();
    data_sources_->push_back(data_source);
  }
  if (schedule_delete) {
    // Schedule a task to delete the DataSource back on the UI thread.
    web::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&URLDataManagerIOS::DeleteDataSources));
  }
}

// static
void URLDataManagerIOS::AddDataSource(BrowserState* browser_state,
                                      URLDataSourceIOS* source) {
  FromBrowserState(browser_state)
      ->AddDataSource(new URLDataSourceIOSImpl(source->GetSource(), source));
}

// static
void URLDataManagerIOS::AddWebUIIOSDataSource(BrowserState* browser_state,
                                              WebUIIOSDataSource* source) {
  WebUIIOSDataSourceImpl* impl = static_cast<WebUIIOSDataSourceImpl*>(source);
  FromBrowserState(browser_state)->AddDataSource(impl);
}

// static
bool URLDataManagerIOS::IsScheduledForDeletion(
    const URLDataSourceIOSImpl* data_source) {
  base::AutoLock lock(GetDeleteLock());
  if (!data_sources_) {
    return false;
  }
  return std::ranges::contains(*data_sources_, data_source);
}

}  // namespace web
