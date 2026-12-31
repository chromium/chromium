// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link ChromiumDoNotMockChecker}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class ChromiumDoNotMockCheckerTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(ChromiumDoNotMockChecker.class, getClass());

    @Test
    public void testDisallowedTypesAndSubclasses() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.app.Activity;
                        import android.view.View;
                        import android.widget.TextView;
                        import org.mockito.Mock;
                        import org.mockito.Mockito;
                        import org.mockito.Spy;

                        class Test {
                          static class SubActivity extends Activity {}

                          // BUG: Diagnostic contains: Use a real View instead
                          @Mock View mView;
                          // BUG: Diagnostic contains: Use a real View instead
                          @Mock TextView mTextView;
                          // BUG: Diagnostic contains: Use Robolectric.buildActivity()
                          @Mock Activity mActivity;
                          // BUG: Diagnostic contains: Use a real View instead
                          @Spy View mSpyView;

                          void test(View view, Activity activity) {
                            // BUG: Diagnostic contains: Use a real View instead
                            Mockito.mock(View.class);
                            // BUG: Diagnostic contains: Use a real View instead
                            Mockito.mock(TextView.class);
                            // BUG: Diagnostic contains: Use Robolectric.buildActivity()
                            Mockito.mock(Activity.class);
                            // BUG: Diagnostic contains: Use Robolectric.buildActivity()
                            Mockito.mock(SubActivity.class);
                            // BUG: Diagnostic contains: Use a real View instead
                            Mockito.spy(view);
                            // BUG: Diagnostic contains: Use Robolectric.buildActivity()
                            Mockito.spy(activity);
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedAndSuppressed() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.app.Activity;
                        import android.view.View;
                        import org.mockito.Mock;
                        import org.mockito.Mockito;

                        class Test {
                          @Mock Runnable mRunnable;

                          @SuppressWarnings("DoNotMock")
                          @Mock
                          Activity mSuppressedActivity;

                          void test() {
                            Mockito.mock(Runnable.class);
                          }

                          @SuppressWarnings("DoNotMock")
                          void testSuppressedByAltName() {
                            Mockito.mock(View.class);
                          }

                          @SuppressWarnings("ChromiumDoNotMock")
                          void testSuppressedByCanonicalName() {
                            Mockito.mock(View.class);
                          }
                        }
                        """)
                .doTest();
    }
}
