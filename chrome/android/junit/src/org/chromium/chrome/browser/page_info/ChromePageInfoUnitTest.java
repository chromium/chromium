// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils.OfflinePageLoadUrlDelegate;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteSchemeClassifier;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteSchemeClassifierJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileJni;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.content_settings.CookieControlsBridge;
import org.chromium.components.content_settings.CookieControlsBridgeJni;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.page_info.PageInfoController;
import org.chromium.components.page_info.PageInfoController.OpenedFromSource;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.function.Supplier;

/**
 * Unit tests for {@link ChromePageInfo#show(Activity, WebContents, ChromePageInfoHighlight)} guards
 * and {@link ChromePageInfoControllerDelegate#showCookieFeedback(Activity)}.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromePageInfoUnitTest {
    @Rule
    public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebContents mWebContents;
    @Mock private Profile mProfile;
    @Mock private Profile.Natives mProfileJni;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private OfflinePageLoadUrlDelegate mOfflinePageLoadUrlDelegate;
    @Mock private OfflinePageUtils.Internal mOfflinePageUtils;
    @Mock private Tracker mTracker;
    @Mock private ShoppingService mShoppingService;
    @Mock private FeedbackPolicyManager mFeedbackPolicyManager;
    @Mock private HelpAndFeedbackLauncher mHelpAndFeedbackLauncher;
    @Mock private ChromeAutocompleteSchemeClassifier.Natives mAutocompleteSchemeClassifierJni;
    @Mock private CookieControlsBridge.Natives mCookieControlsBridgeJni;
    @Mock private WebDistillerUrlUtils.Natives mWebDistillerUrlUtilsJni;
    @Mock private PageInfoAboutThisSiteController.Natives mAboutThisSiteControllerJni;

    private Activity mActivity;
    private Context mContext;
    private ViewGroup mContainerView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        mContainerView = new FrameLayout(mContext);

        ProfileManager.setLastUsedProfileForTesting(mProfile);
        ProfileJni.setInstanceForTesting(mProfileJni);
        OfflinePageUtils.setInstanceForTesting(mOfflinePageUtils);
        TrackerFactory.setTrackerForTests(mTracker);
        ShoppingServiceFactory.setShoppingServiceForTesting(mShoppingService);
        FeedbackPolicyManager.setInstanceForTesting(mFeedbackPolicyManager);
        HelpAndFeedbackLauncherFactory.setInstanceForTesting(mHelpAndFeedbackLauncher);
        ChromeAutocompleteSchemeClassifierJni.setInstanceForTesting(
                mAutocompleteSchemeClassifierJni);
        CookieControlsBridgeJni.setInstanceForTesting(mCookieControlsBridgeJni);
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        PageInfoAboutThisSiteControllerJni.setInstanceForTesting(mAboutThisSiteControllerJni);
    }

    private void stubProfileAndWindow() {
        when(mProfileJni.fromWebContents(mWebContents)).thenReturn(mProfile);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
    }

    private void stubProfileAndWindowWithContext() {
        stubProfileAndWindow();
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
    }

    private ChromePageInfo createChromePageInfo(Supplier<ModalDialogManager> modalDialogSupplier) {
        return new ChromePageInfo(
                modalDialogSupplier,
                /* publisher= */ null,
                OpenedFromSource.CONTEXTUAL_TASKS,
                /* storeInfoActionHandlerSupplier= */ null,
                /* ephemeralTabCoordinatorSupplier= */ null,
                /* tabCreator= */ null);
    }

    private ChromePageInfoControllerDelegate createDelegate() {
        TabTestUtils.mockTabJni();
        when(mProfileJni.fromWebContents(mWebContents)).thenReturn(mProfile);
        when(mWebContents.getVisibleUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(anyString()))
                .thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(true);
        return new ChromePageInfoControllerDelegate(
                mContext,
                mWebContents,
                () -> mModalDialogManager,
                mOfflinePageLoadUrlDelegate,
                /* storeInfoActionHandlerSupplier= */ null,
                /* ephemeralTabCoordinatorSupplier= */ null,
                ChromePageInfoHighlight.noHighlight(),
                /* tabCreator= */ null,
                /* packageName= */ null);
    }

    private void showAndAssertNotOpened(Supplier<ModalDialogManager> modalDialogSupplier) {
        createChromePageInfo(modalDialogSupplier)
                .show(mActivity, mWebContents, ChromePageInfoHighlight.noHighlight());
        assertNull(PageInfoController.getLastPageInfoController());
        verifyNoInteractions(mModalDialogManager);
        verifyNoInteractions(mOfflinePageUtils);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenDestroyed() {
        when(mWebContents.isDestroyed()).thenReturn(true);
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenProfileManagerUninitialized() {
        ProfileManager.resetForTesting();
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenProfileNull() {
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenWindowAndroidNull() {
        when(mProfileJni.fromWebContents(mWebContents)).thenReturn(mProfile);
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenWindowContextNull() {
        stubProfileAndWindow();
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(null));
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenViewDelegateNull() {
        stubProfileAndWindowWithContext();
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenContainerViewNull() {
        stubProfileAndWindowWithContext();
        when(mWebContents.getViewAndroidDelegate())
                .thenReturn(ViewAndroidDelegate.createBasicDelegate(null));
        showAndAssertNotOpened(() -> mModalDialogManager);
    }

    @Test
    public void testShowWebContents_returnsEarlyWhenModalDialogManagerNull() {
        stubProfileAndWindowWithContext();
        when(mWebContents.getViewAndroidDelegate())
                .thenReturn(ViewAndroidDelegate.createBasicDelegate(mContainerView));
        showAndAssertNotOpened(() -> null);
    }

    @Test
    public void testShowCookieFeedback_nonTabUsesVisibleUrlHost() {
        ChromePageInfoControllerDelegate delegate = createDelegate();

        delegate.showCookieFeedback(mActivity);

        verify(mHelpAndFeedbackLauncher)
                .showFeedback(
                        mActivity,
                        JUnitTestGURLs.EXAMPLE_URL.getHost(),
                        ChromePageInfoControllerDelegate.FEEDBACK_REPORT_TYPE);
    }

    @Test
    public void testShowCookieFeedback_destroyedWebContentsReturnsEarly() {
        ChromePageInfoControllerDelegate delegate = createDelegate();
        when(mWebContents.isDestroyed()).thenReturn(true);

        delegate.showCookieFeedback(mActivity);

        verifyNoInteractions(mHelpAndFeedbackLauncher);
    }
}
