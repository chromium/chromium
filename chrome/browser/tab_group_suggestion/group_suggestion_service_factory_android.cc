// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/visited_url_ranking/group_suggestions_service_factory.h"
#include "components/visited_url_ranking/public/url_grouping/group_suggestions_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/tab_group_suggestion/jni_headers/GroupSuggestionsServiceFactory_jni.h"

static jni_zero::ScopedJavaLocalRef<jobject>
JNI_GroupSuggestionsServiceFactory_GetForProfile(JNIEnv* env,
                                                 Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M162);
  visited_url_ranking::GroupSuggestionsService* service =
      visited_url_ranking::GroupSuggestionsServiceFactory::GetForProfile(
          profile);
  return visited_url_ranking::GroupSuggestionsService::GetJavaObject(service);
}

DEFINE_JNI(GroupSuggestionsServiceFactory)
