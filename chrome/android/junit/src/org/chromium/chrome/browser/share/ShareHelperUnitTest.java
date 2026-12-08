// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.PendingIntent;
import android.app.PendingIntent.CanceledException;
import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentSender;
import android.content.IntentSender.SendIntentException;
import android.graphics.Bitmap;
import android.graphics.drawable.Icon;
import android.net.Uri;
import android.os.Build;
import android.os.Looper;
import android.os.Parcelable;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowPendingIntent;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.DestroyableHolder;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Matchers;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.browser_ui.share.ShareHelper.TargetChosenReceiver;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for static functions in {@link ShareHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowPendingIntent.class})
public class ShareHelperUnitTest {
    private static final String INTENT_EXTRA_CHOOSER_CUSTOM_ACTIONS =
            "android.intent.extra.CHOOSER_CUSTOM_ACTIONS";
    private static final String IMAGE_URI = "file://path/to/image.png";
    private static final ComponentName TEST_COMPONENT_NAME_1 =
            new ComponentName("test.package.one", "test.class.name.one");
    private static final ComponentName TEST_COMPONENT_NAME_2 =
            new ComponentName("test.package.two", "test.class.name.two");

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final DestroyableHolder<WindowAndroid> mWindowDestroyRef = new DestroyableHolder<>();

    private WindowAndroid mWindow;
    private Activity mActivity;
    private Uri mImageUri;
    @Mock private Profile mProfile;
    @Mock private ShareHistoryBridge.Natives mShareHistoryBridgeJni;
    private TestProfile mRegularProfile;

    @Before
    public void setup() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mWindow =
                new ActivityWindowAndroid(
                        mActivity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(mActivity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);
        mWindowDestroyRef.set(mWindow);
        mImageUri = Uri.parse(IMAGE_URI);
        mRegularProfile = TestProfile.createRegular();
        ShareHistoryBridgeJni.setInstanceForTesting(mShareHistoryBridgeJni);
        UserPrefs.setPrefServiceForTesting(mRegularProfile, PrefService.createForTesting());
    }

    @After
    public void tearDown() {
        RobolectricUtil.runAllBackgroundAndUi();
        RobolectricUtil.runAllBackgroundAndUi();
        mWindowDestroyRef.destroy();
        mActivity.finish();
    }

    @Test
    public void shareImageWithChooser() throws SendIntentException {
        ShareParams params =
                new ShareParams.Builder(mWindow, "title", JUnitTestGURLs.BLUE_1.getSpec())
                        .setBypassFixingWebDistillerUrl(true)
                        .setSingleImageUri(mImageUri)
                        .build();
        ShareHelper.shareWithSystemShareSheetUi(params, mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        // Verify sharing intent has the right image.
        Intent sharingIntent = nextIntent.getParcelableExtra(Intent.EXTRA_INTENT);
        assertEquals("Intent is not a SEND intent.", Intent.ACTION_SEND, sharingIntent.getAction());
        assertEquals(
                "Text URL not set correctly.",
                JUnitTestGURLs.BLUE_1.getSpec(),
                sharingIntent.getStringExtra(Intent.EXTRA_TEXT));
        assertEquals(
                "Image URI not set correctly.",
                mImageUri,
                sharingIntent.getParcelableExtra(Intent.EXTRA_STREAM));
        assertNotNull("Shared image does not have preview set.", sharingIntent.getClipData());

        // Last shared component not recorded before chooser is finished.
        assertLastComponentNameRecorded(null);

        // Fire back a chosen intent, the selected target should be recorded.
        selectComponentFromChooserIntent(nextIntent, TEST_COMPONENT_NAME_1);
        assertLastComponentNameRecorded(TEST_COMPONENT_NAME_1);
    }

    @Test
    public void shareImageDirectly() {
        ShareParams params =
                new ShareParams.Builder(mWindow, "title", JUnitTestGURLs.BLUE_1.getSpec())
                        .setBypassFixingWebDistillerUrl(true)
                        .setSingleImageUri(mImageUri)
                        .build();
        ShareHelper.shareDirectly(params, TEST_COMPONENT_NAME_1, null, false);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Next fired intent should be a SEND intent when direct sharing with component.",
                Intent.ACTION_SEND,
                nextIntent.getAction());
    }

    @Test
    public void shareWithChooser() throws SendIntentException {
        ShareParams params =
                new ShareParams.Builder(mWindow, "title", JUnitTestGURLs.EXAMPLE_URL.getSpec())
                        .setBypassFixingWebDistillerUrl(true)
                        .build();
        ShareHelper.shareWithSystemShareSheetUi(params, mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        // Verify the intent has the right Url.
        Intent sharingIntent = nextIntent.getParcelableExtra(Intent.EXTRA_INTENT);
        assertEquals("Intent is not a SEND intent.", Intent.ACTION_SEND, sharingIntent.getAction());
        assertEquals(
                "Text URL not set correctly.",
                JUnitTestGURLs.EXAMPLE_URL.getSpec(),
                sharingIntent.getStringExtra(Intent.EXTRA_TEXT));

        // Fire back a chosen intent, the selected target should be recorded.
        selectComponentFromChooserIntent(nextIntent, TEST_COMPONENT_NAME_1);
        assertLastComponentNameRecorded(TEST_COMPONENT_NAME_1);
    }

    @Test
    public void shareDirectly() {
        ShareParams params =
                new ShareParams.Builder(mWindow, "title", JUnitTestGURLs.EXAMPLE_URL.getSpec())
                        .setBypassFixingWebDistillerUrl(true)
                        .build();
        ShareHelper.shareDirectly(params, TEST_COMPONENT_NAME_1, null, false);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals("Intent is not a SEND intent.", Intent.ACTION_SEND, nextIntent.getAction());
        assertEquals(
                "Intent component name does not match.",
                TEST_COMPONENT_NAME_1,
                nextIntent.getComponent());
        assertEquals(
                "Text URL not set correctly.",
                JUnitTestGURLs.EXAMPLE_URL.getSpec(),
                nextIntent.getStringExtra(Intent.EXTRA_TEXT));
        assertEquals(
                "Intent should include FLAG_ACTIVITY_NEW_DOCUMENT | FLAG_ACTIVITY_MULTIPLE_TASK.",
                Intent.FLAG_ACTIVITY_NEW_DOCUMENT | Intent.FLAG_ACTIVITY_MULTIPLE_TASK,
                nextIntent.getFlags()
                        & (Intent.FLAG_ACTIVITY_NEW_DOCUMENT | Intent.FLAG_ACTIVITY_MULTIPLE_TASK));

        assertLastComponentNameRecorded(null);
    }

    @Test
    public void shareDirectlyAndSaveLastUsed() {
        // Set a last shared component and verify direct share overwrite such.
        ShareHelper.setLastShareComponentName(mRegularProfile, TEST_COMPONENT_NAME_1);
        ShareParams params =
                new ShareParams.Builder(mWindow, "title", JUnitTestGURLs.EXAMPLE_URL.getSpec())
                        .setBypassFixingWebDistillerUrl(true)
                        .build();
        ShareHelper.shareDirectly(params, TEST_COMPONENT_NAME_2, mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals("Intent is not a SEND intent.", Intent.ACTION_SEND, nextIntent.getAction());
        assertEquals(
                "Intent component name does not match.",
                TEST_COMPONENT_NAME_2,
                nextIntent.getComponent());
        assertEquals(
                "Text URL not set correctly.",
                JUnitTestGURLs.EXAMPLE_URL.getSpec(),
                nextIntent.getStringExtra(Intent.EXTRA_TEXT));

        assertLastComponentNameRecorded(TEST_COMPONENT_NAME_2);
    }

    @Test
    public void shareWithLastSharedComponent() {
        ShareHelper.setLastShareComponentName(mRegularProfile, TEST_COMPONENT_NAME_1);
        ShareHelper.shareWithLastUsedComponent(mRegularProfile, emptyShareParams());

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals("Intent is not a SEND intent.", Intent.ACTION_SEND, nextIntent.getAction());
        assertEquals(
                "Intent component name does not match.",
                TEST_COMPONENT_NAME_1,
                nextIntent.getComponent());
    }

    @Test
    public void doNotShareWhenWindowDestroying() {
        mWindowDestroyRef.destroy();
        ShareHelper.shareWithSystemShareSheetUi(emptyShareParams(), mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNull("Shared intent is sending during window destoy.", nextIntent);
    }

    @Test
    public void doNotTrustIntentWithoutTrustedExtra() throws CanceledException {
        ShareHelper.shareWithSystemShareSheetUi(emptyShareParams(), mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);

        String packageName = ContextUtils.getApplicationContext().getPackageName();
        Intent untrustedIntent = new Intent();
        untrustedIntent.setPackage(packageName);
        untrustedIntent.setAction(
                packageName
                        + "/"
                        + TargetChosenReceiver.class.getName()
                        + mActivity.getTaskId()
                        + "_ACTION");
        untrustedIntent.putExtra(Intent.EXTRA_CHOSEN_COMPONENT, TEST_COMPONENT_NAME_2);

        PendingIntent.getBroadcast(
                        ContextUtils.getApplicationContext(),
                        0,
                        untrustedIntent,
                        PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_CANCEL_CURRENT)
                .send();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertLastComponentNameRecorded(null);

        Intent trustedIntent = new Intent(untrustedIntent);
        IntentUtils.addTrustedIntentExtras(trustedIntent);
        PendingIntent.getBroadcast(
                        ContextUtils.getApplicationContext(),
                        1,
                        trustedIntent,
                        PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_CANCEL_CURRENT)
                .send();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertLastComponentNameRecorded(TEST_COMPONENT_NAME_2);
    }

    @Test
    @Config(sdk = 34)  // ChooserAction requires SDK 34+.
    public void shareWithCustomActions() throws SendIntentException {
        String actionKey = "key";
        CallbackHelper callbackHelper = new CallbackHelper();
        ChromeCustomShareAction.Provider provider =
                new SingleCustomActionProvider(actionKey, callbackHelper);

        ShareHelper.shareWithSystemShareSheetUi(emptyShareParams(), null, false, provider);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());
        assertNotNull(
                "Custom actions are not attached.",
                nextIntent.getParcelableArrayExtra("android.intent.extra.CHOOSER_CUSTOM_ACTIONS"));

        selectCustomActionFromChooserIntent(nextIntent, actionKey);
        assertEquals("Custom action callback not called.", 1, callbackHelper.getCallCount());
    }

    @Test
    public void shareWithPreviewUri() {
        ShareParams params =
                new ShareParams.Builder(mWindow, "title", JUnitTestGURLs.EXAMPLE_URL.getSpec())
                        .setPreviewImageUri(mImageUri)
                        .setBypassFixingWebDistillerUrl(true)
                        .build();
        ShareHelper.shareWithSystemShareSheetUi(params, mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        // Verify the intent has the right preview Uri.
        Intent sharingIntent = nextIntent.getParcelableExtra(Intent.EXTRA_INTENT);
        assertEquals("Intent is not a SEND intent.", Intent.ACTION_SEND, sharingIntent.getAction());
        assertEquals(
                "Preview image Uri not set correctly.",
                mImageUri,
                sharingIntent.getClipData().getItemAt(0).getUri());
    }

    @Test
    public void shareMultipleImage() {
        ShareParams params =
                new ShareParams.Builder(mWindow, "", "")
                        .setFileUris(new ArrayList<>(List.of(mImageUri, mImageUri)))
                        .setFileContentType("image/png")
                        .setBypassFixingWebDistillerUrl(true)
                        .build();
        ShareHelper.shareWithSystemShareSheetUi(params, mRegularProfile, true);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        // Verify sharing intent has the right image.
        Intent sharingIntent = nextIntent.getParcelableExtra(Intent.EXTRA_INTENT);
        assertEquals(
                "Intent is not a SEND_MULTIPLE intent.",
                Intent.ACTION_SEND_MULTIPLE,
                sharingIntent.getAction());
        assertNotNull(
                "Images should be shared as file list.",
                sharingIntent.getParcelableArrayListExtra(Intent.EXTRA_STREAM));
    }

    private void selectComponentFromChooserIntent(Intent chooserIntent, ComponentName componentName)
            throws SendIntentException {
        Intent sendBackIntent = new Intent().putExtra(Intent.EXTRA_CHOSEN_COMPONENT, componentName);
        String extraKey =
                Build.VERSION.SDK_INT >= 35
                        ? Intent.EXTRA_CHOOSER_RESULT_INTENT_SENDER
                        : Intent.EXTRA_CHOSEN_COMPONENT_INTENT_SENDER;
        IntentSender sender = chooserIntent.getParcelableExtra(extraKey);
        sender.sendIntent(
                ContextUtils.getApplicationContext(),
                Activity.RESULT_OK,
                sendBackIntent,
                null,
                null);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void selectCustomActionFromChooserIntent(Intent chooserIntent, String action)
            throws SendIntentException {
        Intent sendBackIntent =
                new Intent().putExtra(ShareHelper.EXTRA_SHARE_CUSTOM_ACTION, action);
        String extraKey =
                Build.VERSION.SDK_INT >= 35
                        ? Intent.EXTRA_CHOOSER_RESULT_INTENT_SENDER
                        : Intent.EXTRA_CHOSEN_COMPONENT_INTENT_SENDER;
        IntentSender sender = chooserIntent.getParcelableExtra(extraKey);
        sender.sendIntent(
                ContextUtils.getApplicationContext(),
                Activity.RESULT_OK,
                sendBackIntent,
                null,
                null);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void assertLastComponentNameRecorded(ComponentName name) {
        assertThat(
                "Last shared component name not match.",
                ShareHelper.getLastShareComponentName(mRegularProfile),
                Matchers.is(name));
    }

    @Test
    public void testCleanupIntentNotSentIfActivityFinishing() {
        Activity activity = Robolectric.buildActivity(Activity.class).get();
        WindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        ShareParams params = new ShareParams.Builder(window, "", "").build();
        ShareHelper.shareWithSystemShareSheetUi(params, mRegularProfile, true);

        Intent chooserIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull("Chooser intent should have been started", chooserIntent);

        activity.finish();
        window.destroy();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull("Cleanup intent should not be sent when activity is finishing.", nextIntent);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EXCLUDE_CHROME_IN_INCOGNITO_SHARE_SHEET)
    public void shareWithSystemShareSheetUi_incognitoExcludesIntentDispatcher() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        ShareHelper.shareWithSystemShareSheetUi(emptyShareParams(), mProfile, false);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        Parcelable[] excluded =
                nextIntent.getParcelableArrayExtra(Intent.EXTRA_EXCLUDE_COMPONENTS);
        assertNotNull("Excluded components should not be null.", excluded);
        assertEquals(1, excluded.length);
        assertEquals(
                new ComponentName(
                        ContextUtils.getApplicationContext(),
                        BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME),
                excluded[0]);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EXCLUDE_CHROME_IN_INCOGNITO_SHARE_SHEET)
    public void shareWithSystemShareSheetUi_incognitoFeatureDisabledDoesNotExcludeIntentDispatcher() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        ShareHelper.shareWithSystemShareSheetUi(emptyShareParams(), mProfile, false);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        Parcelable[] excluded =
                nextIntent.getParcelableArrayExtra(Intent.EXTRA_EXCLUDE_COMPONENTS);
        assertNull("Excluded components should be null when feature is disabled.", excluded);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EXCLUDE_CHROME_IN_INCOGNITO_SHARE_SHEET)
    public void shareWithSystemShareSheetUi_regularProfileDoesNotExcludeIntentDispatcher() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        ShareHelper.shareWithSystemShareSheetUi(emptyShareParams(), mProfile, false);

        Intent nextIntent = Shadows.shadowOf(mActivity).peekNextStartedActivity();
        assertNotNull("Shared intent is null.", nextIntent);
        assertEquals(
                "Intent is not a chooser intent.", Intent.ACTION_CHOOSER, nextIntent.getAction());

        Parcelable[] excluded =
                nextIntent.getParcelableArrayExtra(Intent.EXTRA_EXCLUDE_COMPONENTS);
        assertNull("Excluded components should be null for regular profile.", excluded);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EXCLUDE_CHROME_IN_INCOGNITO_SHARE_SHEET)
    public void getChooserIntent_incognitoAppendsToExistingExcludedComponents() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        ShareHelper.CustomActionChosenReceiver receiver =
                new ShareHelper.CustomActionChosenReceiver(
                        /* callback= */ null, mProfile, /* customActionProvider= */ null) {
                    @Override
                    protected Intent createBaseChooserIntent(
                            WindowAndroid window, Intent sharingIntent) {
                        Intent intent = super.createBaseChooserIntent(window, sharingIntent);
                        intent.putExtra(
                                Intent.EXTRA_EXCLUDE_COMPONENTS,
                                new ComponentName[] {TEST_COMPONENT_NAME_1});
                        return intent;
                    }
                };

        Intent chooserIntent = receiver.getChooserIntent(mWindow, new Intent(Intent.ACTION_SEND));
        Parcelable[] excluded =
                chooserIntent.getParcelableArrayExtra(Intent.EXTRA_EXCLUDE_COMPONENTS);
        assertNotNull("Excluded components should not be null.", excluded);
        assertEquals(2, excluded.length);
        assertEquals(TEST_COMPONENT_NAME_1, excluded[0]);
        assertEquals(
                new ComponentName(
                        ContextUtils.getApplicationContext(),
                        BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME),
                excluded[1]);
    }

    private ShareParams emptyShareParams() {
        return new ShareParams.Builder(mWindow, "", "").build();
    }

    private static class SingleCustomActionProvider implements ChromeCustomShareAction.Provider {
        private final CallbackHelper mCallbackHelper;
        private final String mActionKey;

        SingleCustomActionProvider(String actionKey, CallbackHelper callbackHelper) {
            mCallbackHelper = callbackHelper;
            mActionKey = actionKey;
        }

        @Override
        public List<ChromeCustomShareAction> getCustomActions() {
            return List.of(
                    new ChromeCustomShareAction(
                            mActionKey,
                            Icon.createWithBitmap(
                                    Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888)),
                            "label",
                            mCallbackHelper::notifyCalled));
        }
    }
}
