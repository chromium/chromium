// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "url/android/gurl_android.h"

#include <cstdint>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "url/android/parsed_android.h"
#include "url/third_party/mozilla/url_parse.h"
//
// Must come after all headers that specialize FromJniType() / ToJniType().
#include "url/url_jni_headers/GURL_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace url {
namespace {

static void InitFromGURL(JNIEnv* env, const GURL& gurl, JavaRef<JGURL> target) {
  // Ensure that the spec only contains US-ASCII (single-byte characters) or the
  // parsed indices will be wrong as the indices are in bytes while Java Strings
  // are always 16-bit.
  DCHECK(base::IsStringASCII(gurl.possibly_invalid_spec()));
  target->init(env, gurl.possibly_invalid_spec(), gurl.is_valid(),
               ParsedAndroid::InitFromParsed(
                   env, gurl.parsed_for_possibly_invalid_spec()));
}

}  // namespace

// static
GURL GURLAndroid::ToNativeGURL(JNIEnv* env, JavaRef<jobject> j_gurl) {
  if (!j_gurl) {
    return GURL();
  }
  GURL ret;
  Parsed parsed;
  j_gurl.As<JGURL>()->toNativeGURL(env, reinterpret_cast<int64_t>(&ret),
                                   reinterpret_cast<int64_t>(&parsed));
  return ret;
}

// static
ScopedJavaLocalRef<JGURL> GURLAndroid::FromNativeGURL(JNIEnv* env,
                                                      const GURL& gurl) {
  if (gurl.is_empty()) {
    return EmptyGURL(env);
  }
  ScopedJavaLocalRef<JGURL> j_gurl = GURLJni::New(env);
  InitFromGURL(env, gurl, j_gurl);
  return j_gurl;
}

// static
ScopedJavaLocalRef<JGURL> GURLAndroid::EmptyGURL(JNIEnv* env) {
  static base::NoDestructor<jni_zero::ScopedJavaGlobalRef<JGURL>> instance(
      env, GURLJni::emptyGURL(env));
  return instance->AsLocalRef(env);
}

static void JNI_GURL_GetOrigin(JNIEnv* env,
                               const GURL& gurl,
                               JavaRef<JGURL> target) {
  InitFromGURL(env, gurl.DeprecatedGetOriginAsURL(), target);
}

static bool JNI_GURL_DomainIs(JNIEnv* env,
                              const GURL& gurl,
                              const std::string& domain) {
  return gurl.DomainIs(domain);
}

static bool JNI_GURL_EqualsIgnoringRef(JNIEnv* env,
                                       const GURL& gurl,
                                       const GURL& other) {
  return gurl.EqualsIgnoringRef(other);
}

static void JNI_GURL_Init(JNIEnv* env,
                          const std::string& spec,
                          JavaRef<JGURL> target) {
  auto gurl = GURL(spec);
  InitFromGURL(env, gurl, target);
}

static void JNI_GURL_InitNative(JNIEnv* env,
                                const std::string& spec,
                                bool is_valid,
                                int64_t native_gurl,
                                int64_t native_parsed) {
  GURL* gurl = reinterpret_cast<GURL*>(native_gurl);
  Parsed* parsed = reinterpret_cast<Parsed*>(native_parsed);
  *gurl = GURL(spec, *parsed, is_valid);
}

static void JNI_GURL_ReplaceComponents(JNIEnv* env,
                                       const GURL& gurl,
                                       JavaRef<jstring> j_username_replacement,
                                       bool clear_username,
                                       JavaRef<jstring> j_password_replacement,
                                       bool clear_password,
                                       JavaRef<JGURL> j_result) {
  GURL::Replacements replacements;

  // Replacement strings must remain in scope for ReplaceComponents().
  std::string username;
  std::string password;

  if (clear_username) {
    replacements.ClearUsername();
  } else if (j_username_replacement) {
    username =
        base::android::ConvertJavaStringToUTF8(env, j_username_replacement);
    replacements.SetUsernameStr(username);
  }

  if (clear_password) {
    replacements.ClearPassword();
  } else if (j_password_replacement) {
    password =
        base::android::ConvertJavaStringToUTF8(env, j_password_replacement);
    replacements.SetPasswordStr(password);
  }

  InitFromGURL(env, gurl.ReplaceComponents(replacements), j_result);
}

}  // namespace url

DEFINE_JNI(GURL)
