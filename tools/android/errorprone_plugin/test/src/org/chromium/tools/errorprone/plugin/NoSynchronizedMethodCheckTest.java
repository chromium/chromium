// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.BugCheckerRefactoringTestHelper;
import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoSynchronizedMethodCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoSynchronizedMethodCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoSynchronizedMethodCheck.class, getClass());

    @Test
    public void testPublicSynchronizedMethodFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        public class Test {
                          // BUG: Diagnostic contains: NoSynchronizedMethodCheck
                          public synchronized void instanceMethod() {}

                          // BUG: Diagnostic contains: NoSynchronizedMethodCheck
                          public static synchronized void staticMethod() {}
                        }
                        """)
                .doTest();
    }

    @Test
    public void testRefactoring() {
        BugCheckerRefactoringTestHelper.newInstance(NoSynchronizedMethodCheck.class, getClass())
                .addInputLines(
                        "Test.java",
                        """
                        public class Test {
                          public synchronized void foo() {}
                        }
                        """)
                .addOutputLines(
                        "Test.java",
                        """
                        public class Test {
                          public void foo() {}
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedMethods() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import androidx.annotation.VisibleForTesting;

                        public class Test {
                          public void nonSynchronized() {}

                          protected synchronized void protectedMethod() {}

                          synchronized void packagePrivateMethod() {}

                          private synchronized void privateMethod() {}

                          @VisibleForTesting
                          public synchronized void exposedMethod() {}

                          @Override
                          public synchronized String toString() {
                            return "";
                          }

                          private static class PrivateInner {
                            public synchronized void foo() {}
                          }
                        }
                        """)
                .addSourceLines(
                        "PackagePrivate.java",
                        """
                        class PackagePrivate {
                          public synchronized void foo() {}
                        }
                        """)
                .doTest();
    }
}
