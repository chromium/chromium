// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.jni_zero.benchmark;

import android.app.Activity;
import android.os.Bundle;

public class BenchmarkActivity extends Activity {
    static {
        System.loadLibrary("jni_zero_benchmark");
    }

    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        new Thread(Benchmark::runBenchmark, "JniBenchmark").start();
    }
}
