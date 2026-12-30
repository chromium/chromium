// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/history/history_deletion_info.h"

#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "components/history/core/browser/history_types.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/history/jni_headers/HistoryDeletionInfo_jni.h"

using jni_zero::ScopedJavaLocalRef;

ScopedJavaLocalRef<JHistoryDeletionInfo> CreateHistoryDeletionInfo(
    JNIEnv* env,
    const history::DeletionInfo* deletion_info) {
  std::vector<std::string> deleted_urls;
  for (const auto& row : deletion_info->deleted_rows()) {
    deleted_urls.push_back(row.url().spec());
  }

  return HistoryDeletionInfoJni::create(
      env, deleted_urls, deletion_info->time_range().IsValid(),
      deletion_info->time_range().IsAllTime());
}

DEFINE_JNI(HistoryDeletionInfo)
