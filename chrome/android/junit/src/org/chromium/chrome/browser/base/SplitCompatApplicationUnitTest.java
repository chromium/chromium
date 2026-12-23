// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;

import android.app.ActivityOptions;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.os.Build;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity.IntentForResult;
import org.robolectric.shadows.ShadowDisplayManager;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.lang.reflect.Method;

/** Unit tests for {@link SplitCompatApplication}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SplitCompatApplicationUnitTest {
    @Test
    @Config(sdk = {Build.VERSION_CODES.BAKLAVA, BaseRobolectricTestRunner.MAX_SDK})
    public void testStartActivity_ignoresDisplayOfApplicationContext() throws Exception {
        SplitCompatApplication app = createApp();
        app.initLaunchContext();
        // Shares its base context with `app`, but has no launch context.
        SplitCompatApplication appWithoutLaunchContext = createApp();

        // Simulate ViewRootImpl calling the hidden Context#updateDisplay(int) when a window created
        // from the Application context attaches to a display.
        int displayId = ShadowDisplayManager.addDisplay("");
        Method updateDisplay = Context.class.getMethod("updateDisplay", int.class);
        updateDisplay.invoke(app, displayId);

        // Without the launch context, the framework injects the display into the launch.
        IntentForResult started = startActivity(appWithoutLaunchContext);
        assertNotNull(started.options);
        assertEquals(displayId, new ActivityOptions(started.options).getLaunchDisplayId());

        started = startActivity(app);
        assertNull(started.options);
    }

    @Test
    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, Build.VERSION_CODES.VANILLA_ICE_CREAM})
    public void testStartActivity_belowBaklava_fallsBackToSuper() {
        SplitCompatApplication app = createApp();
        assertNull(SplitCompatApplication.createLaunchContext(app));

        app.initLaunchContext();
        startActivity(app);
    }

    private static SplitCompatApplication createApp() {
        SplitCompatApplication app = new SplitCompatApplication();
        Context baseContext = RuntimeEnvironment.getApplication().getBaseContext();
        ReflectionHelpers.setField(ContextWrapper.class, app, "mBase", baseContext);
        app.setImplSupplier(SplitCompatApplication.Impl::new);
        return app;
    }

    /** Launches an activity from {@code app} and returns the launch the framework received. */
    private static IntentForResult startActivity(SplitCompatApplication app) {
        Intent intent = new Intent(Intent.ACTION_VIEW).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        app.startActivity(intent);

        IntentForResult started =
                Shadows.shadowOf(RuntimeEnvironment.getApplication())
                        .getNextStartedActivityForResult();
        assertNotNull(started);
        assertSame(intent, started.intent);
        return started;
    }
}
