// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.Callback;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.download.interstitial.DownloadInterstitialCoordinator;
import org.chromium.chrome.browser.download.interstitial.NewDownloadTab;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabViewManager;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link DuplicateDownloadDialog}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DuplicateDownloadDialogUnitTest {
    private static final String TEST_FILE_PATH = "/storage/emulated/0/Download/test.pdf";
    private static final long TEST_TOTAL_BYTES = 1024L;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private Callback<Boolean> mCallback;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Tab mTab;
    @Mock private TabViewManager mTabViewManager;
    @Mock private DownloadInterstitialCoordinator mInterstitialCoordinator;

    private Activity mInterstitialActivity;
    private Context mContext;
    private UnownedUserDataHost mUnownedUserDataHost;
    private UserDataHost mTabUserDataHost;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mInterstitialActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mUnownedUserDataHost = new UnownedUserDataHost();
        mTabUserDataHost = new UserDataHost();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(mTabUserDataHost);
        when(mTab.getWindowAndroidChecked()).thenReturn(mWindowAndroid);
        NewDownloadTab.from(mTab, mInterstitialCoordinator, mInterstitialActivity);
    }

    @After
    public void tearDown() {
        mUnownedUserDataHost.destroy();
    }

    private PropertyModel showDialog(WindowAndroid windowAndroid) {
        new DuplicateDownloadDialog()
                .show(
                        mContext,
                        mModalDialogManager,
                        windowAndroid,
                        TEST_FILE_PATH,
                        /* pageUrl= */ "",
                        TEST_TOTAL_BYTES,
                        /* duplicateExists= */ false,
                        OtrProfileId.getPrimaryOtrProfileId(),
                        mCallback);
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mModalDialogManager)
                .showDialog(modelCaptor.capture(), eq(ModalDialogManager.ModalDialogType.TAB));
        return modelCaptor.getValue();
    }

    @Test
    @Feature({"Download"})
    public void testDismiss_NegativeButton_ClosesNewDownloadTab() {
        when(mTab.getTabViewManager()).thenReturn(mTabViewManager);
        PropertyModel model = showDialog(mWindowAndroid);
        ModalDialogProperties.Controller controller = model.get(ModalDialogProperties.CONTROLLER);

        controller.onClick(model, ModalDialogProperties.ButtonType.NEGATIVE);
        controller.onDismiss(model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);

        verify(mCallback).onResult(false);
        verify(mInterstitialCoordinator).destroy();
        assertTrue(mInterstitialActivity.isFinishing());
    }

    @Test
    @Feature({"Download"})
    public void testDismiss_TouchOutside_ClosesNewDownloadTab() {
        when(mTab.getTabViewManager()).thenReturn(mTabViewManager);
        PropertyModel model = showDialog(mWindowAndroid);
        ModalDialogProperties.Controller controller = model.get(ModalDialogProperties.CONTROLLER);

        controller.onDismiss(model, DialogDismissalCause.TOUCH_OUTSIDE);

        verify(mCallback).onResult(false);
        verify(mInterstitialCoordinator).destroy();
        assertTrue(mInterstitialActivity.isFinishing());
    }

    @Test
    @Feature({"Download"})
    public void testDismiss_PositiveButton_DoesNotCloseNewDownloadTab() {
        PropertyModel model = showDialog(mWindowAndroid);
        ModalDialogProperties.Controller controller = model.get(ModalDialogProperties.CONTROLLER);

        controller.onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
        controller.onDismiss(model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);

        verify(mCallback).onResult(true);
        verify(mInterstitialCoordinator, never()).destroy();
        assertFalse(mInterstitialActivity.isFinishing());
    }

    @Test
    @Feature({"Download"})
    public void testDismiss_NullWindowAndroid_DoesNotCloseNewDownloadTab() {
        PropertyModel model = showDialog(/* windowAndroid= */ null);
        ModalDialogProperties.Controller controller = model.get(ModalDialogProperties.CONTROLLER);

        controller.onDismiss(model, DialogDismissalCause.TOUCH_OUTSIDE);

        verify(mCallback).onResult(false);
        verify(mInterstitialCoordinator, never()).destroy();
        assertFalse(mInterstitialActivity.isFinishing());
    }
}
