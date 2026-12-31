// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoStreams}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoStreamsTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoStreams.class, getClass());

    @Test
    public void testStreamMethodsFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import java.util.List;
                        import java.util.stream.Stream;

                        class Test {
                          long count(List<String> items) {
                            // BUG: Diagnostic contains: NoStreams
                            return items.stream().count();
                          }

                          long countOf() {
                            // BUG: Diagnostic contains: NoStreams
                            return Stream.of("a", "b").count();
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testLoopsAndSuppressionAllowed() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import java.util.List;

                        class Test {
                          int count(List<String> items) {
                            int total = 0;
                            for (String item : items) {
                              total += item.length();
                            }
                            return total;
                          }

                          @SuppressWarnings("NoStreams")
                          long suppressed(List<String> items) {
                            return items.stream().count();
                          }
                        }
                        """)
                .doTest();
    }
}
