// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/core/has_enrolled_instrument_query.h"

#include <map>
#include <set>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "components/payments/content/has_enrolled_instrument_query_factory.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/HasEnrolledInstrumentQuery_jni.h"

namespace payments {

// static
static bool JNI_HasEnrolledInstrumentQuery_CanQuery(
    JNIEnv* env,
    content::WebContents* web_contents,
    const std::string& top_level_origin,
    const std::string& frame_origin,
    jni_zero::JavaRef<JMap<jstring, JPaymentMethodData>> jquery_map) {
  if (!web_contents)
    return false;

  std::vector<std::string> method_identifiers =
      HasEnrolledInstrumentQueryJni::getMethodIdentifiers(env, jquery_map);

  std::map<std::string, std::set<std::string>> query;
  for (const auto& method_identifier : method_identifiers) {
    std::set<std::string> method_specific_parameters = {
        HasEnrolledInstrumentQueryJni::getStringifiedMethodData(
            env, jquery_map, method_identifier)};
    query.insert(std::make_pair(method_identifier, method_specific_parameters));
  }

  return HasEnrolledInstrumentQueryFactory::GetInstance()
      ->GetForContext(web_contents->GetBrowserContext())
      ->CanQuery(GURL(top_level_origin), GURL(frame_origin), query);
}

}  // namespace payments

DEFINE_JNI(HasEnrolledInstrumentQuery)
