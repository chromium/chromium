// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link TestClassNameCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class TestClassNameCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(TestClassNameCheck.class, getClass());

    @Test
    public void testNonTestSuffixFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "FooTesting.java",
                        """
                        import org.junit.Test;
                        import org.junit.runner.RunWith;
                        import org.junit.runners.JUnit4;

                        // BUG: Diagnostic contains: TestClassNameCheck
                        @RunWith(JUnit4.class)
                        public class FooTesting {
                          @Test
                          public void testRandom() {}
                        }
                        """)
                .addSourceLines(
                        "FooTests.java",
                        """
                        import org.junit.runner.RunWith;
                        import org.junit.runners.JUnit4;

                        // BUG: Diagnostic contains: TestClassNameCheck
                        @RunWith(JUnit4.class)
                        public class FooTests {}
                        """)
                .doTest();
    }

    @Test
    public void testValidNamesAllowed() {
        mCompilationHelper
                .addSourceLines(
                        "FooTest.java",
                        """
                        import org.junit.Test;
                        import org.junit.runner.RunWith;
                        import org.junit.runners.JUnit4;

                        @RunWith(JUnit4.class)
                        public class FooTest {
                          @Test
                          public void testRandom() {}
                        }
                        """)
                .addSourceLines(
                        "FooHelper.java",
                        """
                        public class FooHelper {}
                        """)
                .doTest();
    }
}
