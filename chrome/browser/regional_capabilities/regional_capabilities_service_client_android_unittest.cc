// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/regional_capabilities/regional_capabilities_service_client_android.h"

#include <optional>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "components/country_codes/country_codes.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/regional_capabilities/android/test_utils_jni_headers/RegionalCapabilitiesServiceTestUtil_jni.h"

namespace regional_capabilities {
namespace {

using ::country_codes::CountryId;

constexpr char kBelgiumCountryCode[] = "BE";

constexpr CountryId kBelgiumCountryId(kBelgiumCountryCode);

class TestSupportAndroid {
 public:
  TestSupportAndroid() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_test_util_ref_.Reset(env,
                              RegionalCapabilitiesServiceTestUtilJni::New(env));
  }

  ~TestSupportAndroid() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_test_util_ref_->destroy(env);
  }

  void ReturnDeviceCountry(const std::string& device_country) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_test_util_ref_->returnDeviceCountry(env, device_country);
  }

  void TriggerDeviceCountryFailure() {
    JNIEnv* env = jni_zero::AttachCurrentThread();

    java_test_util_ref_->triggerDeviceCountryFailure(env);
  }

 private:
  jni_zero::ScopedJavaGlobalRef<JRegionalCapabilitiesServiceTestUtil>
      java_test_util_ref_;
};

TEST(RegionalCapabilitiesServiceClientAndroidTest, FetchCountryId_Sync) {
  RegionalCapabilitiesServiceClientAndroid client(
      /*variations_service=*/nullptr);

  TestSupportAndroid test_support;
  test_support.ReturnDeviceCountry(kBelgiumCountryCode);

  std::optional<CountryId> actual_country_id;
  client.FetchCountryId(base::BindLambdaForTesting(
      [&actual_country_id](CountryId device_country_id) {
        actual_country_id = device_country_id;
      }));
  EXPECT_EQ(actual_country_id, kBelgiumCountryId);
}

TEST(RegionalCapabilitiesServiceClientAndroidTest, FetchCountryId_Async) {
  RegionalCapabilitiesServiceClientAndroid client(
      /*variations_service=*/nullptr);

  TestSupportAndroid test_support;

  std::optional<CountryId> actual_country_id;
  client.FetchCountryId(base::BindLambdaForTesting(
      [&actual_country_id](CountryId device_country_id) {
        actual_country_id = device_country_id;
      }));
  EXPECT_EQ(actual_country_id, std::nullopt);

  test_support.ReturnDeviceCountry(kBelgiumCountryCode);

  EXPECT_EQ(actual_country_id, kBelgiumCountryId);
}

TEST(RegionalCapabilitiesServiceClientAndroidTest, FetchCountryId_Failure) {
  RegionalCapabilitiesServiceClientAndroid client(
      /*variations_service=*/nullptr);

  TestSupportAndroid test_support;
  test_support.TriggerDeviceCountryFailure();

  std::optional<CountryId> actual_country_id;
  client.FetchCountryId(base::BindLambdaForTesting(
      [&actual_country_id](CountryId device_country_id) {
        actual_country_id = device_country_id;
      }));

  // The callback is dropped.
  EXPECT_EQ(actual_country_id, std::nullopt);
}

TEST(RegionalCapabilitiesServiceClientAndroidTest,
     ReturnsDefaultDeviceProgram) {
  RegionalCapabilitiesServiceClientAndroid client(
      /*variations_service=*/nullptr);
  EXPECT_EQ(client.GetDeviceProgram(), Program::kDefault);
}

}  // namespace
}  // namespace regional_capabilities

DEFINE_JNI(RegionalCapabilitiesServiceTestUtil)
