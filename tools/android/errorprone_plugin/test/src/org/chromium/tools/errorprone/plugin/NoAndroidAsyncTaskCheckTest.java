// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoAndroidAsyncTaskCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoAndroidAsyncTaskCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoAndroidAsyncTaskCheck.class, getClass());

    @Test
    public void testAndroidAsyncTaskFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        // BUG: Diagnostic contains: NoAndroidAsyncTaskCheck
                        import android.os.AsyncTask;

                        class Test {
                          AsyncTask<Void, Void, Void> mImported;
                          // BUG: Diagnostic contains: NoAndroidAsyncTaskCheck
                          android.os.AsyncTask<Void, Void, Void> mQualified;
                        }
                        """)
                .doTest();
    }

    @Test
    public void testOtherAsyncTaskAllowed() {
        mCompilationHelper
                .addSourceLines(
                        "com/example/AsyncTask.java",
                        """
                        package com.example;

                        public class AsyncTask {}
                        """)
                .addSourceLines(
                        "Test.java",
                        """
                        import org.chromium.base.task.AsyncTask;

                        class Test {
                          AsyncTask<Void> mChromiumTask;
                          com.example.AsyncTask mOtherTask;
                        }
                        """)
                .doTest();
    }
}
