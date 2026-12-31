// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.BugCheckerRefactoringTestHelper;
import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link CallbackBindCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class CallbackBindCheckTest {
    @Test
    public void testRefactoring() {
        BugCheckerRefactoringTestHelper.newInstance(CallbackBindCheck.class, getClass())
                .addInputLines(
                        "Test.java",
                        """
                        import org.chromium.base.Callback;

                        class Test {
                          void postRunnable(Runnable r) {}

                          void test(Callback<Object> callback, Callback<String> stringCallback, String value) {
                            Runnable r1 = () -> callback.onResult(value);
                            Runnable r2 =
                                () -> {
                                  callback.onResult(value);
                                };
                            postRunnable(() -> stringCallback.onResult(value));
                            Runnable r4 = () -> callback.onResult(this);
                            Runnable r5 = () -> callback.onResult("literal");
                            Runnable r6 = () -> callback.onResult(value + "suffix");
                          }
                        }
                        """)
                .addOutputLines(
                        "Test.java",
                        """
                        import org.chromium.base.Callback;

                        class Test {
                          void postRunnable(Runnable r) {}

                          void test(Callback<Object> callback, Callback<String> stringCallback, String value) {
                            Runnable r1 = callback.bind(value);
                            Runnable r2 = callback.bind(value);
                            postRunnable(stringCallback.bind(value));
                            Runnable r4 = callback.bind(this);
                            Runnable r5 = callback.bind("literal");
                            Runnable r6 = callback.bind(value + "suffix");
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testNegative() {
        CompilationTestHelper.newInstance(CallbackBindCheck.class, getClass())
                .addSourceLines(
                        "Test.java",
                        """
                        import org.chromium.base.Callback;

                        class Test {
                          @FunctionalInterface
                          interface Action {
                            void run();
                          }

                          private String mField;
                          private Callback<Object> mCallback;

                          static <T> T verify(T mock) {
                            return mock;
                          }

                          String someFunc() {
                            return "dynamic";
                          }

                          void test(Callback<Object> callback, String value, Runnable otherRunnable) {
                            Callback<Object> c1 = val -> callback.onResult(val);
                            Action a1 = () -> callback.onResult(value);

                            Runnable r1 =
                                () -> {
                                  callback.onResult(value);
                                  otherRunnable.run();
                                };

                            class NonCallback {
                              void onResult(Object s) {}
                            }
                            NonCallback nonCallback = new NonCallback();
                            Runnable r2 = () -> nonCallback.onResult(value);

                            class CallbackWrapper implements Callback<Object> {
                              @Override
                              public void onResult(Object result) {}

                              void otherMethod(Object result) {}

                              Runnable selfCall(String v) {
                                return () -> onResult(v);
                              }
                            }
                            CallbackWrapper wrapper = new CallbackWrapper();
                            Runnable r3 = () -> wrapper.otherMethod(value);

                            Runnable r4 = () -> callback.onResult(this.mField);
                            Runnable r5 = () -> callback.onResult(mField);
                            Runnable r6 = () -> callback.onResult(someFunc());
                            Runnable r7 = () -> callback.onResult(new Object());

                            class Captor {
                              Callback<Object> getValue() {
                                return null;
                              }
                            }
                            Captor callbackCaptor = new Captor();
                            Runnable r8 = () -> callbackCaptor.getValue().onResult(value);
                            Runnable r9 = () -> verify(callback).onResult(value);

                            String[] array = new String[] {value};
                            Runnable r10 = () -> callback.onResult(array[0]);
                            Runnable r11 = () -> mCallback.onResult(value);
                          }

                          @SuppressWarnings("CallbackBind")
                          void suppressed(Callback<Object> callback, String value) {
                            Runnable r = () -> callback.onResult(value);
                          }
                        }
                        """)
                .doTest();
    }
}
