// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.robolectric;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.ContextWrapper;

import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.metrics.AndroidXSyntheticTrials;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.components.embedder_support.application.ClassLoaderContextWrapperFactory;

import java.util.function.Consumer;

/** Tests for {@link AndroidXSyntheticTrials}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AndroidXSyntheticTrialsTest {
    public static final class FakeVariationsIdBuffer {
        private static Consumer<Integer> sRecordedConsumer;

        @SuppressWarnings("unused")
        public static void setConsumer(Consumer<Integer> consumer) {
            sRecordedConsumer = consumer;
        }

        static Consumer<Integer> getRecordedConsumer() {
            return sRecordedConsumer;
        }

        static void reset() {
            sRecordedConsumer = null;
        }
    }

    @After
    public void tearDown() {
        FakeVariationsIdBuffer.reset();
    }

    public static final class MissingMethodBuffer {}

    public static final class PrivateMethodBuffer {
        @SuppressWarnings("unused")
        private static void setConsumer(Consumer<Integer> consumer) {}
    }

    public static final class NonStaticMethodBuffer {
        public void setConsumer(Consumer<Integer> consumer) {}
    }

    public static final class WrongParamMethodBuffer {
        public static void setConsumer(String unused) {}
    }

    public static final class ThrowingBuffer {
        @SuppressWarnings({"unused", "DoNotCallSuggester"}) // Invoked reflectively in test.
        public static void setConsumer(Consumer<Integer> consumer) {
            throw new IllegalStateException("Simulated failure");
        }
    }

    public static final class LinkageErrorBuffer {
        @SuppressWarnings({"unused", "DoNotCallSuggester"}) // Invoked reflectively in test.
        public static void setConsumer(Consumer<Integer> consumer) {
            throw new NoClassDefFoundError("Simulated linkage failure");
        }
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDefaultTargetMissingGracefullyReturnsFalse() {
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testEmptyClassLoaderGracefullyReturnsFalse() {
        ClassLoader emptyLoader = new ClassLoader(null) {};
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(ContextUtils.getApplicationContext()) {
                    @Override
                    public ClassLoader getClassLoader() {
                        return emptyLoader;
                    }
                });
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
        assertNull(FakeVariationsIdBuffer.getRecordedConsumer());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testNullClassLoaderGracefullyReturnsFalse() {
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(ContextUtils.getApplicationContext()) {
                    @Override
                    public ClassLoader getClassLoader() {
                        return null;
                    }
                });
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
        assertNull(FakeVariationsIdBuffer.getRecordedConsumer());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testThrowingClassLoaderGracefullyReturnsFalse() {
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(ContextUtils.getApplicationContext()) {
                    @Override
                    public ClassLoader getClassLoader() {
                        throw new RuntimeException("Simulated getClassLoader failure");
                    }
                });
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
        assertNull(FakeVariationsIdBuffer.getRecordedConsumer());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testOverriddenMissingClassGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(
                "com.example.NonExistentVariationsIdBuffer");

        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testClassLoaderContextWrapperUnwrappingSucceeds() {
        Context wrappedAppContext =
                ClassLoaderContextWrapperFactory.get(ContextUtils.getApplicationContext());
        ContextUtils.initApplicationContextForTests(wrappedAppContext);
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        Consumer<Integer> consumer = id -> {};
        assertTrue(AndroidXSyntheticTrials.connectToApp(consumer));
        assertSame(consumer, FakeVariationsIdBuffer.getRecordedConsumer());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testClassLoaderContextWrapperUnwrappingIgnoresChromiumClassLoader() {
        ClassLoader emptyLoader = new ClassLoader(null) {};
        Context emptyLoaderAppContext =
                new ContextWrapper(ContextUtils.getApplicationContext()) {
                    @Override
                    public ClassLoader getClassLoader() {
                        return emptyLoader;
                    }
                };
        ContextUtils.initApplicationContextForTests(
                ClassLoaderContextWrapperFactory.get(emptyLoaderAppContext));
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
        assertNull(FakeVariationsIdBuffer.getRecordedConsumer());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testValidTargetPassesConsumer() {
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        Consumer<Integer> consumer = id -> {};
        assertTrue(AndroidXSyntheticTrials.connectToApp(consumer));
        assertSame(consumer, FakeVariationsIdBuffer.getRecordedConsumer());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testMissingSetConsumerMethodGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(MissingMethodBuffer.class.getName());
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testPrivateSetConsumerMethodGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(PrivateMethodBuffer.class.getName());
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testNonStaticSetConsumerMethodGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(NonStaticMethodBuffer.class.getName());
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testWrongParamSetConsumerMethodGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(WrongParamMethodBuffer.class.getName());
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testThrowingSetConsumerGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(ThrowingBuffer.class.getName());
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testLinkageErrorSetConsumerGracefullyReturnsFalse() {
        AndroidXSyntheticTrials.overrideTargetForTesting(LinkageErrorBuffer.class.getName());
        assertFalse(AndroidXSyntheticTrials.connectToApp(id -> {}));
    }
}
