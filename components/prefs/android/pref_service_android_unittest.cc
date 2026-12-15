// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/prefs/android/pref_service_android.h"

#include <stdint.h>

#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/values.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr char kDictPref[] = "test.dict";

class PrefServiceAndroidTest : public testing::Test {
 protected:
  void SetUp() override {
    prefs_.registry()->RegisterDictionaryPref(kDictPref);
  }

  TestingPrefServiceSimple prefs_;
  PrefServiceAndroid pref_service_android_{&prefs_};
};

TEST_F(PrefServiceAndroidTest, DictionaryInteger) {
  EXPECT_EQ(0, pref_service_android_.GetDictionaryInteger(kDictPref, "a.b"));

  pref_service_android_.SetDictionaryInteger(kDictPref, "a.b", 3);

  // Keys with dots aren't split into paths.
  EXPECT_EQ(base::DictValue().Set("a.b", 3), prefs_.GetDict(kDictPref));
  EXPECT_EQ(3, pref_service_android_.GetDictionaryInteger(kDictPref, "a.b"));
}

TEST_F(PrefServiceAndroidTest, DictionaryLong) {
  EXPECT_EQ(0, pref_service_android_.GetDictionaryLong(kDictPref, "a"));

  pref_service_android_.SetDictionaryLong(kDictPref, "a", int64_t{1} << 40);

  EXPECT_EQ(base::DictValue().Set("a", base::Int64ToValue(int64_t{1} << 40)),
            prefs_.GetDict(kDictPref));
  EXPECT_EQ(int64_t{1} << 40,
            pref_service_android_.GetDictionaryLong(kDictPref, "a"));
}

TEST_F(PrefServiceAndroidTest, DictionaryNotifiesOnlyOnChange) {
  int changes = 0;
  PrefChangeRegistrar registrar;
  registrar.Init(&prefs_);
  registrar.Add(kDictPref, base::BindRepeating([](int* c) { ++*c; }, &changes));

  pref_service_android_.SetDictionaryInteger(kDictPref, "a", 3);
  pref_service_android_.SetDictionaryInteger(kDictPref, "a", 3);
  EXPECT_EQ(1, changes);

  pref_service_android_.SetDictionaryLong(kDictPref, "b", 4);
  pref_service_android_.SetDictionaryLong(kDictPref, "b", 4);
  EXPECT_EQ(2, changes);

  pref_service_android_.SetDictionaryInteger(kDictPref, "a", 4);
  EXPECT_EQ(3, changes);
  EXPECT_EQ(4, pref_service_android_.GetDictionaryInteger(kDictPref, "a"));

  pref_service_android_.SetDictionaryLong(kDictPref, "b", 5);
  EXPECT_EQ(4, changes);
  EXPECT_EQ(5, pref_service_android_.GetDictionaryLong(kDictPref, "b"));
}

}  // namespace
