// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/environment_recorder.h"

#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/system_profile.pb.h"

namespace metrics {
namespace {

class EnvironmentRecorderTest : public testing::Test {
 public:
  EnvironmentRecorderTest() {
    EnvironmentRecorder::RegisterPrefs(prefs_.registry());
  }

  EnvironmentRecorderTest(const EnvironmentRecorderTest&) = delete;
  EnvironmentRecorderTest& operator=(const EnvironmentRecorderTest&) = delete;

  ~EnvironmentRecorderTest() override = default;

 protected:
  TestingPrefServiceSimple prefs_;
};

TEST_F(EnvironmentRecorderTest, LoadEnvironmentFromPrefs) {
  const char* kSystemProfilePref = prefs::kStabilitySavedSystemProfile;
  const char* kSystemProfileHashPref = prefs::kStabilitySavedSystemProfileHash;

  // The pref value is empty, so loading it from prefs should fail.
  {
    EnvironmentRecorder recorder(&prefs_);
    SystemProfileProto system_profile;
    EXPECT_FALSE(recorder.LoadEnvironmentFromPrefs(&system_profile));
    EXPECT_FALSE(system_profile.has_app_version());
  }

  // Do a RecordEnvironment() call and check whether the pref is recorded.
  {
    EnvironmentRecorder recorder(&prefs_);
    SystemProfileProto system_profile;
    system_profile.set_app_version("bogus version");
    std::string serialized_profile =
        recorder.SerializeAndRecordEnvironmentToPrefs(system_profile);
    EXPECT_FALSE(serialized_profile.empty());
    EXPECT_FALSE(prefs_.GetString(kSystemProfilePref).empty());
    EXPECT_FALSE(prefs_.GetString(kSystemProfileHashPref).empty());
  }

  // Load it and check that it has the right value.
  {
    EnvironmentRecorder recorder(&prefs_);
    SystemProfileProto system_profile;
    EXPECT_TRUE(recorder.LoadEnvironmentFromPrefs(&system_profile));
    EXPECT_EQ("bogus version", system_profile.app_version());
    // Ensure that the call did not clear the prefs.
    EXPECT_FALSE(prefs_.GetString(kSystemProfilePref).empty());
    EXPECT_FALSE(prefs_.GetString(kSystemProfileHashPref).empty());
  }

  // Ensure that a non-matching hash results in the pref being invalid.
  {
    // Set the hash to a bad value.
    prefs_.SetString(kSystemProfileHashPref, "deadbeef");
    EnvironmentRecorder recorder(&prefs_);
    SystemProfileProto system_profile;
    EXPECT_FALSE(recorder.LoadEnvironmentFromPrefs(&system_profile));
    EXPECT_FALSE(system_profile.has_app_version());
  }
}

TEST_F(EnvironmentRecorderTest, RecordGpuInfoToPrefsIfNeeded) {
  EnvironmentRecorder recorder(&prefs_);

  SystemProfileProto::Hardware::Graphics discovered_gpu;
  discovered_gpu.set_vendor_id(0x8086);
  discovered_gpu.set_device_id(0x46a6);
  discovered_gpu.set_driver_version("31.0.101.5186");
  discovered_gpu.set_gl_vendor("Google Inc. (Intel)");
  discovered_gpu.set_gl_renderer("ANGLE (Intel)");

  // Does nothing when no base system profile has been saved yet.
  EXPECT_FALSE(recorder.RecordGpuInfoToPrefsIfNeeded(discovered_gpu));

  // Save a startup system profile with no GPU submessage (matching
  // GPUMetricsProvider::ProvideSystemProfileMetricsNormal() before GPU init).
  SystemProfileProto startup_profile;
  startup_profile.set_app_version("130.0.0.0");
  startup_profile.mutable_hardware()->set_cpu_architecture("x86_64");
  ASSERT_FALSE(
      recorder.SerializeAndRecordEnvironmentToPrefs(startup_profile).empty());

  // Uninitialized GPU updates are ignored.
  SystemProfileProto::Hardware::Graphics empty_gpu;
  EXPECT_FALSE(recorder.RecordGpuInfoToPrefsIfNeeded(empty_gpu));

  // Discovered GPU info updates the saved profile and preserves its hash and
  // non-GPU fields.
  EXPECT_TRUE(recorder.RecordGpuInfoToPrefsIfNeeded(discovered_gpu));

  SystemProfileProto loaded;
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&loaded));
  EXPECT_EQ("130.0.0.0", loaded.app_version());
  EXPECT_EQ("x86_64", loaded.hardware().cpu_architecture());
  EXPECT_EQ(0x8086U, loaded.hardware().gpu().vendor_id());
  EXPECT_EQ(0x46a6U, loaded.hardware().gpu().device_id());
  EXPECT_EQ("31.0.101.5186", loaded.hardware().gpu().driver_version());
  EXPECT_EQ("Google Inc. (Intel)", loaded.hardware().gpu().gl_vendor());
  EXPECT_EQ("ANGLE (Intel)", loaded.hardware().gpu().gl_renderer());

  // Does not overwrite a saved profile that already has initialized GPU info.
  SystemProfileProto::Hardware::Graphics later_gpu;
  later_gpu.set_gl_vendor("Google Inc. (NVIDIA)");
  EXPECT_FALSE(recorder.RecordGpuInfoToPrefsIfNeeded(later_gpu));
  ASSERT_TRUE(recorder.LoadEnvironmentFromPrefs(&loaded));
  EXPECT_EQ("Google Inc. (Intel)", loaded.hardware().gpu().gl_vendor());
}

TEST_F(EnvironmentRecorderTest, ClearEnvironmentFromPrefs) {
  EnvironmentRecorder recorder(&prefs_);
  SystemProfileProto system_profile;
  system_profile.set_app_version("130.0.0.0");
  ASSERT_FALSE(
      recorder.SerializeAndRecordEnvironmentToPrefs(system_profile).empty());
  ASSERT_FALSE(prefs_.GetString(prefs::kStabilitySavedSystemProfile).empty());
  ASSERT_FALSE(
      prefs_.GetString(prefs::kStabilitySavedSystemProfileHash).empty());

  recorder.ClearEnvironmentFromPrefs();

  EXPECT_TRUE(prefs_.GetString(prefs::kStabilitySavedSystemProfile).empty());
  EXPECT_TRUE(prefs_.GetString(prefs::kStabilitySavedSystemProfileHash).empty());
  SystemProfileProto loaded;
  EXPECT_FALSE(recorder.LoadEnvironmentFromPrefs(&loaded));
}

}  // namespace
}  // namespace metrics
