// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoSynchronizedThisCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoSynchronizedThisCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoSynchronizedThisCheck.class, getClass());

    @Test
    public void testSynchronizedThisInPublicClassFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        public class Test {
                          void foo() {
                            // BUG: Diagnostic contains: NoSynchronizedThisCheck
                            synchronized (this) {
                            }
                            // BUG: Diagnostic contains: NoSynchronizedThisCheck
                            synchronized ((this)) {
                            }
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedSynchronizedBlocks() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        public class Test {
                          private final Object mLock = new Object();

                          void foo() {
                            synchronized (mLock) {
                            }
                            synchronized (Test.class) {
                            }
                          }

                          private static class PrivateInner {
                            void bar() {
                              synchronized (this) {
                              }
                            }
                          }
                        }
                        """)
                .addSourceLines(
                        "PackagePrivate.java",
                        """
                        class PackagePrivate {
                          void foo() {
                            synchronized (this) {
                            }
                          }
                        }
                        """)
                .doTest();
    }
}
