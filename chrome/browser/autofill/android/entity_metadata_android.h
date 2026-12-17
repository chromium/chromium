// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_ANDROID_ENTITY_METADATA_ANDROID_H_
#define CHROME_BROWSER_AUTOFILL_ANDROID_ENTITY_METADATA_ANDROID_H_

#include <stdint.h>

#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/time/time.h"
#include "components/autofill/android/main_autofill_jni_headers/EntityMetadata_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace autofill {

// This class is the C++ version of the Java class EntityMetadata.
struct EntityMetadataAndroid {
 public:
  static jni_zero::ScopedJavaLocalRef<jobject> Create(
      JNIEnv* env,
      const EntityMetadataAndroid& metadata);

  static EntityMetadataAndroid FromJavaEntityMetadata(
      JNIEnv* env,
      const jni_zero::JavaRef<jobject>& j_metadata);

  EntityMetadataAndroid(std::string guid,
                        base::Time date_modified,
                        int64_t use_count,
                        base::Time use_date);
  EntityMetadataAndroid(const EntityMetadataAndroid&);
  EntityMetadataAndroid& operator=(const EntityMetadataAndroid&);
  EntityMetadataAndroid(EntityMetadataAndroid&&);
  EntityMetadataAndroid& operator=(EntityMetadataAndroid&&);
  ~EntityMetadataAndroid();

  std::string guid;
  base::Time date_modified;
  int64_t use_count;
  base::Time use_date;
};

}  // namespace autofill

namespace jni_zero {
template <>
struct ToJniTrait<JEntityMetadata, autofill::EntityMetadataAndroid> {
  static ScopedJavaLocalRef<JEntityMetadata> Convert(
      JNIEnv* env,
      const autofill::EntityMetadataAndroid& metadata) {
    return autofill::EntityMetadataAndroid::Create(env, metadata);
  }
};
}  // namespace jni_zero

#endif  // CHROME_BROWSER_AUTOFILL_ANDROID_ENTITY_METADATA_ANDROID_H_
