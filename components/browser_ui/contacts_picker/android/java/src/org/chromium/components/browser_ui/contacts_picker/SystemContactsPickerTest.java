// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.contacts_picker;

import android.app.Activity;
import android.content.DialogInterface;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.provider.ContactsPickerSessionContract;

import androidx.annotation.RequiresApi;
import androidx.test.filters.LargeTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.contacts.ContactsPickerProperties;
import org.chromium.content_public.browser.ContactsFetcher;
import org.chromium.content_public.browser.ContactsPicker;
import org.chromium.content_public.browser.ContactsPickerDelegate;
import org.chromium.content_public.browser.ContactsPickerListener;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.lang.ref.WeakReference;
import java.util.ArrayList;

/** Tests for the System Contacts Picker integration. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
@RequiresApi(Build.VERSION_CODES.CINNAMON_BUN)
public class SystemContactsPickerTest {
    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> activityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @BeforeClass
    public static void setupSuite() {
        activityTestRule.launchActivity(null);
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ContactsPickerListener mListener;

    private PickerCategoryView mCategoryView;
    private Activity mActivity;
    private ContactsPickerDialog mMockDialog;

    private static class TestPickerAdapter extends PickerAdapter {
        @Override
        protected @Nullable String findOwnerEmail() {
            return null;
        }

        @Override
        protected void addOwnerInfoToContacts(
                ArrayList<ContactDetails> contacts, String ownerEmail) {}
    }

    @Before
    public void setUp() {
        ContactsPickerFeatureMap.setSystemContactsPickerEnabledForTesting(true);

        mActivity = activityTestRule.getActivity();

        Mockito.doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        Mockito.doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ContactsFetcher fetcher = new ContactsFetcherTestImpl();
                    PickerAdapter adapter = new TestPickerAdapter();
                    mCategoryView =
                            new PickerCategoryView(
                                    mWindowAndroid,
                                    adapter,
                                    false,
                                    true,
                                    true,
                                    true,
                                    true,
                                    true,
                                    "example.com",
                                    null,
                                    fetcher);

                    // initialize() is what sets up the TopView and other UI components.
                    // We use a mock Dialog to satisfy the requirement.
                    mMockDialog = Mockito.mock(ContactsPickerDialog.class);
                    mCategoryView.initialize(mMockDialog, mListener);

                    mActivity.setContentView(mCategoryView);
                });
    }

    @Test
    @LargeTest
    public void testLaunchSystemPicker() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Verify that showCancelableIntent was called on WindowAndroid
                    // during initialization.
                    ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
                    Mockito.verify(mWindowAndroid)
                            .showCancelableIntent(
                                    intentCaptor.capture(), Mockito.any(), Mockito.any());

                    Intent intent = intentCaptor.getValue();
                    Assert.assertEquals(
                            ContactsPickerSessionContract.ACTION_PICK_CONTACTS, intent.getAction());
                });
    }

    @Test
    @LargeTest
    public void testAuthorityValidation_RejectsSpoofedAuthority() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ArgumentCaptor<WindowAndroid.IntentCallback> callbackCaptor =
                            ArgumentCaptor.forClass(WindowAndroid.IntentCallback.class);
                    Mockito.verify(mWindowAndroid)
                            .showCancelableIntent(
                                    Mockito.any(Intent.class),
                                    callbackCaptor.capture(),
                                    Mockito.any());

                    WindowAndroid.IntentCallback callback = callbackCaptor.getValue();
                    Assert.assertNotNull(callback);

                    // A spoofed URI with userinfo passes Uri.getHost() (the expected authority)
                    // but fails Uri.getAuthority() ("evil@" + the expected authority).
                    Intent spoofedIntent = new Intent();
                    spoofedIntent.setData(
                            Uri.parse(
                                    "content://evil@"
                                            + ContactsPickerSessionContract.AUTHORITY
                                            + "/session/1"));
                    callback.onIntentCompleted(Activity.RESULT_OK, spoofedIntent);

                    // Should cancel and execute ACTION_CANCEL rather than proceeding to query
                    // provider.
                    Mockito.verify(mListener)
                            .onContactsPickerUserAction(
                                    Mockito.eq(ContactsPickerListener.ContactsPickerAction.CANCEL),
                                    Mockito.isNull(),
                                    Mockito.eq(0),
                                    Mockito.eq(
                                            ContactsPickerProperties.PROPERTIES_NAMES
                                                    | ContactsPickerProperties.PROPERTIES_EMAILS
                                                    | ContactsPickerProperties.PROPERTIES_TELS
                                                    | ContactsPickerProperties.PROPERTIES_ADDRESSES
                                                    | ContactsPickerProperties.PROPERTIES_ICONS),
                                    Mockito.eq(0));
                });
    }

    @Test
    @LargeTest
    public void testAuthorityValidation_AcceptsNumericUserIdPrefix() {
        // Verify authority parsing helper directly for various multi-user formats:
        Assert.assertEquals(
                "org.chromium.test.contacts",
                PickerCategoryView.getAuthorityWithoutUserId("0@org.chromium.test.contacts"));
        Assert.assertEquals(
                "org.chromium.test.contacts",
                PickerCategoryView.getAuthorityWithoutUserId("10@org.chromium.test.contacts"));
        Assert.assertEquals(
                "org.chromium.test.contacts",
                PickerCategoryView.getAuthorityWithoutUserId("org.chromium.test.contacts"));
        Assert.assertNull(
                PickerCategoryView.getAuthorityWithoutUserId("evil@org.chromium.test.contacts"));
        Assert.assertNull(
                PickerCategoryView.getAuthorityWithoutUserId("com.android.contacts@evil.com"));
        Assert.assertNull(
                PickerCategoryView.getAuthorityWithoutUserId("+0@org.chromium.test.contacts"));
        Assert.assertNull(
                PickerCategoryView.getAuthorityWithoutUserId("-1@org.chromium.test.contacts"));
        Assert.assertNull(PickerCategoryView.getAuthorityWithoutUserId(null));
    }

    @Test
    @LargeTest
    public void testDismissClearsPicker() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ContactsPickerDelegate mockDelegate =
                            Mockito.mock(ContactsPickerDelegate.class);
                    ContactsPicker.setContactsPickerDelegate(mockDelegate);

                    Mockito.when(
                                    mockDelegate.showContactsPicker(
                                            Mockito.any(),
                                            Mockito.any(),
                                            Mockito.anyBoolean(),
                                            Mockito.anyBoolean(),
                                            Mockito.anyBoolean(),
                                            Mockito.anyBoolean(),
                                            Mockito.anyBoolean(),
                                            Mockito.anyBoolean(),
                                            Mockito.anyString(),
                                            Mockito.any()))
                            .thenReturn(mMockDialog);

                    WebContents mockWebContents =
                            Mockito.mock(
                                    WebContents.class,
                                    Mockito.withSettings()
                                            .extraInterfaces(WebContentsObserver.Observable.class));
                    Mockito.when(mockWebContents.getVisibility()).thenReturn(Visibility.VISIBLE);

                    Assert.assertFalse(ContactsPicker.hasPickerForTesting());

                    boolean result =
                            ContactsPicker.showContactsPicker(
                                    mockWebContents,
                                    mListener,
                                    false,
                                    true,
                                    true,
                                    true,
                                    true,
                                    true,
                                    "example.com",
                                    null);
                    Assert.assertTrue(result);
                    Assert.assertTrue(ContactsPicker.hasPickerForTesting());

                    ArgumentCaptor<DialogInterface.OnDismissListener> dismissListenerCaptor =
                            ArgumentCaptor.forClass(DialogInterface.OnDismissListener.class);
                    Mockito.verify(mMockDialog)
                            .setOnDismissListener(dismissListenerCaptor.capture());

                    dismissListenerCaptor.getValue().onDismiss(mMockDialog);

                    Assert.assertFalse(ContactsPicker.hasPickerForTesting());
                });
    }
}
