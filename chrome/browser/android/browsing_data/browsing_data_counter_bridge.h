// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_BROWSING_DATA_BROWSING_DATA_COUNTER_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_BROWSING_DATA_BROWSING_DATA_COUNTER_BRIDGE_H_

#include "base/memory/raw_ptr.h"
#include "chrome/android/chrome_jni_headers/BrowsingDataCounterBridge_shared_jni.h"
#include "components/browsing_data/core/browsing_data_utils.h"
#include "components/browsing_data/core/counters/browsing_data_counter.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

// This class is a wrapper for BrowsingDataCounter (C++ backend) to be used by
// ClearBrowsingDataFragment (Java UI).
class BrowsingDataCounterBridge {
 public:
  // Creates a BrowsingDataCounterBridge for a certain browsing data type.
  // The |data_type| is a value of the enum BrowsingDataType.
  BrowsingDataCounterBridge(jni_zero::JavaRef<JBrowsingDataCounterBridge> obj,
                            Profile* profile,
                            int32_t selected_time_period,
                            int32_t data_type);

  BrowsingDataCounterBridge(const BrowsingDataCounterBridge&) = delete;
  BrowsingDataCounterBridge& operator=(const BrowsingDataCounterBridge&) =
      delete;

  ~BrowsingDataCounterBridge();

  void SetSelectedTimePeriod(int32_t selected_time_period);

 private:
  void onCounterFinished(
      std::unique_ptr<browsing_data::BrowsingDataCounter::Result> result);

  jni_zero::ScopedJavaGlobalRef<JBrowsingDataCounterBridge> jobject_;
  raw_ptr<Profile> profile_;
  std::unique_ptr<browsing_data::BrowsingDataCounter> counter_;
};

#endif  // CHROME_BROWSER_ANDROID_BROWSING_DATA_BROWSING_DATA_COUNTER_BRIDGE_H_
