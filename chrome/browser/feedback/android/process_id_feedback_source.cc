// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.


#include "chrome/browser/feedback/android/process_id_feedback_source.h"

#include "base/android/jni_array.h"
#include "base/functional/bind.h"
#include "base/process/process.h"
#include "base/types/fixed_array.h"
#include "content/public/browser/browser_child_process_host_iterator.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_data.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/content_features.h"
#include "content/public/common/process_type.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feedback/android/jni_headers/ProcessIdFeedbackSource_jni.h"

using content::BrowserThread;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace chrome {
namespace android {

static int64_t JNI_ProcessIdFeedbackSource_GetCurrentPid() {
  return base::GetCurrentProcId();
}

static void JNI_ProcessIdFeedbackSource_Start(
    JNIEnv* env,
    JavaRef<JProcessIdFeedbackSource> obj) {
  scoped_refptr<ProcessIdFeedbackSource> source =
      new ProcessIdFeedbackSource(env, obj);
  source->PrepareProcessIds();
}

ProcessIdFeedbackSource::ProcessIdFeedbackSource(
    JNIEnv* env,
    JavaRef<JProcessIdFeedbackSource> obj)
    : java_ref_(env, obj) {}

ProcessIdFeedbackSource::~ProcessIdFeedbackSource() = default;

void ProcessIdFeedbackSource::PrepareProcessIds() {
  // Browser child process info needs accessing on IO thread, while renderer
  // process info on UI thread.
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);

  for (content::RenderProcessHost::iterator it(
           content::RenderProcessHost::AllHostsIterator());
       !it.IsAtEnd(); it.Advance()) {
    content::RenderProcessHost* host = it.GetCurrentValue();
    const base::Process& process = host->GetProcess();
    if (process.IsValid()) {
      process_ids_[content::PROCESS_TYPE_RENDERER].push_back(process.Pid());
    }
  }

  for (content::BrowserChildProcessHostIterator iter; !iter.Done(); ++iter) {
    const base::Process& process = iter.GetProcess();
    if (process.IsValid()) {
      process_ids_[iter.GetData().process_type].push_back(process.Handle());
    }
  }

  JNIEnv* env = AttachCurrentThread();
  // `ScopedJavaGlobalWeakRef` is untyped.
  ScopedJavaLocalRef<JProcessIdFeedbackSource> obj =
      java_ref_.get(env).As<JProcessIdFeedbackSource>();
  CHECK(!obj.is_null(), base::NotFatalUntil::M161);
  obj->prepareCompleted(env, reinterpret_cast<intptr_t>(this));
}

ScopedJavaLocalRef<JArray<int64_t>>
ProcessIdFeedbackSource::GetProcessIdsForType(JNIEnv* env,
                                              int32_t process_type) {
  switch (process_type) {
    case content::PROCESS_TYPE_RENDERER:
    case content::PROCESS_TYPE_UTILITY:
    case content::PROCESS_TYPE_GPU:
      break;
    default:
      NOTREACHED() << "Unsupported process type.";
  }
  size_t size = process_ids_[process_type].size();

  base::FixedArray<int64_t> pids(size);
  for (size_t i = 0; i < size; i++)
    pids[i] = process_ids_[process_type][i];

  return base::android::ToJavaLongArray(env, pids);
}

}  // namespace android
}  // namespace chrome

DEFINE_JNI(ProcessIdFeedbackSource)
