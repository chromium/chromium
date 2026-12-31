// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link AndroidNullableCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class AndroidNullableCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(AndroidNullableCheck.class, getClass());

    @Test
    public void testJavaxNullableFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import javax.annotation.Nullable;

                        class Test {
                          // BUG: Diagnostic contains: AndroidNullableCheck
                          @Nullable Object mField;

                          // BUG: Diagnostic contains: AndroidNullableCheck
                          @Nullable
                          Object foo(
                              // BUG: Diagnostic contains: AndroidNullableCheck
                              @Nullable Object param) {
                            return param;
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedNullableAnnotations() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        class Test {
                          @androidx.annotation.Nullable Object mAndroidxField;
                          @org.chromium.build.annotations.Nullable Object mChromiumField;

                          @SuppressWarnings("AndroidNullableCheck")
                          @javax.annotation.Nullable
                          Object mSuppressedField;
                        }
                        """)
                .doTest();
    }
}
