// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoAndroidLog}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoAndroidLogTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoAndroidLog.class, getClass());

    @Test
    public void testAndroidLogUsagesFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import static android.util.Log.ASSERT;

                        import android.util.Log;

                        class Test {
                          void testAll() {
                            // BUG: Diagnostic contains: NoAndroidLog
                            Log.d("TAG", "msg");
                            // BUG: Diagnostic contains: NoAndroidLog
                            android.util.Log.e("TAG", "msg");
                            // BUG: Diagnostic contains: NoAndroidLog
                            int i = Log.VERBOSE;
                            // BUG: Diagnostic contains: NoAndroidLog
                            int j = android.util.Log.INFO;
                            // BUG: Diagnostic contains: NoAndroidLog
                            int k = ASSERT;
                            // BUG: Diagnostic contains: NoAndroidLog
                            Class<?> c = Log.class;
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testChromiumLogAndSuppressionAllowed() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import static android.util.Log.ASSERT;

                        import android.util.Log;

                        class Test {
                          void testChromiumLog() {
                            org.chromium.base.Log.d("TAG", "msg");
                          }

                          @SuppressWarnings("NoAndroidLog")
                          void testSuppressed() {
                            Log.d("TAG", "msg");
                            int k = ASSERT;
                          }
                        }
                        """)
                .doTest();
    }
}
