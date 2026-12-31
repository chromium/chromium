// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoDynamicStringsInTraceEventCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoDynamicStringsInTraceEventCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoDynamicStringsInTraceEventCheck.class, getClass());

    @Test
    public void testDynamicStringsFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import org.chromium.base.EarlyTraceEvent;
                        import org.chromium.base.TraceEvent;

                        class Test {
                          private static String sMutable = "mutable";
                          private final String mInstanceFinal = "instance";
                          private static final int COUNT = 1;

                          void test(String param) {
                            String local = "local";
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.begin(param);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.end(param);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.scoped(param);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.startAsync(param, 1L);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.finishAsync(param, 1L);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.instant(param);

                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            EarlyTraceEvent.begin(param, false);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            EarlyTraceEvent.end(param, false);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            EarlyTraceEvent.startAsync(param, 1L);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            EarlyTraceEvent.finishAsync(param, 1L);

                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.begin(local);
                            // BUG: Diagnostic contains: is not static final
                            TraceEvent.begin(sMutable);
                            // BUG: Diagnostic contains: is not static final
                            TraceEvent.begin(mInstanceFinal);
                            // BUG: Diagnostic contains: should be of type string
                            TraceEvent.begin("prefix" + COUNT);
                            // BUG: Diagnostic contains: NoDynamicStringsInTraceEventCheck
                            TraceEvent.begin("prefix" + param);
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testConstantStringsAndExemptionsAllowed() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import org.chromium.base.EarlyTraceEvent;
                        import org.chromium.base.TraceEvent;

                        class Test {
                          private static final String EVENT = "event";
                          private static final String SUFFIX = ".suffix";

                          static class Other {
                            static void begin(String name) {}
                          }

                          void test(String dynamicArg) {
                            TraceEvent.begin("literal");
                            TraceEvent.begin(EVENT);
                            TraceEvent.begin(EVENT + SUFFIX);
                            TraceEvent.begin("prefix." + EVENT);
                            TraceEvent.begin("literal", dynamicArg);
                            EarlyTraceEvent.begin(EVENT, true);
                            Other.begin(dynamicArg);
                          }
                        }
                        """)
                // Files ending in TraceEvent.java are exempt from the check.
                .addSourceLines(
                        "CustomTraceEvent.java",
                        """
                        import org.chromium.base.TraceEvent;

                        class CustomTraceEvent {
                          void test(String param) {
                            TraceEvent.begin(param);
                          }
                        }
                        """)
                .doTest();
    }
}
