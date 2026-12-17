// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import android.app.Activity;
import android.app.assist.AssistContent;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameter;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Robolectric;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.chrome.browser.bookmarkswidget.BookmarkWidgetProxy;
import org.chromium.chrome.browser.browserservices.ClearDataDialogActivity;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.dragdrop.DragAndDropLauncherActivity;
import org.chromium.chrome.browser.notifications.NotificationIntentInterceptor;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManagerImpl;
import org.chromium.chrome.browser.webapps.WebappLauncherActivity;

import java.util.Arrays;
import java.util.Collection;

/**
 * Parameterized Robolectric tests verifying {@link Activity#onProvideAssistContent} intent
 * sanitization for standalone activities that do not extend {@link ChromeBaseAppCompatActivity}.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class ActivityAssistContentUnitTest {
    @Rule(order = Rule.DEFAULT_ORDER - 1)
    public final BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Parameter(0)
    public String mActivityName;

    @Parameter(1)
    public Class<? extends Activity> mActivityClass;

    @Parameters(name = "{0}")
    public static Collection<Object[]> parameters() {
        return Arrays.asList(
                new Object[][] {
                    {"BookmarkWidgetProxy", BookmarkWidgetProxy.class},
                    {"ChromeLauncherActivity", ChromeLauncherActivity.class},
                    {"ClearDataDialogActivity", ClearDataDialogActivity.class},
                    {"DragAndDropLauncherActivity", DragAndDropLauncherActivity.class},
                    {
                        "NotificationIntentInterceptor.TrampolineActivity",
                        NotificationIntentInterceptor.TrampolineActivity.class
                    },
                    {
                        "PriceDropNotificationManagerImpl.TrampolineActivity",
                        PriceDropNotificationManagerImpl.TrampolineActivity.class
                    },
                    {"WebappLauncherActivity", WebappLauncherActivity.class},
                });
    }

    /**
     * Attaches a default {@link Intent} populated with data, MIME type, extras, clip data,
     * selector, and (on Android Q+) identifier to an {@link AssistContent}, invokes {@link
     * Activity#onProvideAssistContent(AssistContent)}, and asserts that extras, clip data,
     * selector, and identifier were cleared in place without marking the intent app-provided.
     *
     * @param activity The {@link Activity} under test.
     * @return The {@link AssistContent} populated during the call for any further assertions.
     */
    static AssistContent assertOnProvideAssistContentSanitizesIntent(Activity activity) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setDataAndType(Uri.parse("https://example.com"), "text/html");
        intent.putExtra("string_extra", "value");
        intent.setClipData(ClipData.newPlainText("label", "text"));
        intent.setSelector(new Intent(Intent.ACTION_MAIN).putExtra("selector_extra", "value"));
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            intent.setIdentifier("test_identifier");
        }

        AssistContent content = new AssistContent();
        ReflectionHelpers.callInstanceMethod(
                content,
                "setDefaultIntent",
                ReflectionHelpers.ClassParameter.from(Intent.class, intent));

        activity.onProvideAssistContent(content);

        assertFalse(content.isAppProvidedIntent());
        assertNotNull(content.getIntent());
        assertNull(content.getIntent().getExtras());
        assertNull(content.getIntent().getClipData());
        assertNull(content.getIntent().getSelector());
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            assertNull(content.getIntent().getIdentifier());
        }
        return content;
    }

    @Test
    public void testOnProvideAssistContent_clearsIntentExtras() {
        Activity activity = Robolectric.buildActivity(mActivityClass).get();
        assertOnProvideAssistContentSanitizesIntent(activity);
    }
}
