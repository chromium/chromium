// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.widget.LinearLayout;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.history.HistoryProvider;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils.OfflinePageLoadUrlDelegate;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteSchemeClassifier;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteSchemeClassifierJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.content_settings.CookieControlsBridge;
import org.chromium.components.content_settings.CookieControlsBridgeJni;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.page_info.PageInfoControllerDelegate;
import org.chromium.components.page_info.PageInfoMainController;
import org.chromium.components.page_info.PageInfoRowView;
import org.chromium.components.page_info.PageInfoSubpageController;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.JUnitTestGURLs;

import java.util.Collection;

/** Unit tests for {@link PageInfoHistoryController} and its creation in Page Info. */
@RunWith(BaseRobolectricTestRunner.class)
public class PageInfoHistoryControllerUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private PageInfoMainController mMainController;
    @Mock private PageInfoControllerDelegate mDelegate;
    @Mock private WebContents mWebContents;
    @Mock private Profile mProfile;
    @Mock private HistoryProvider mHistoryProvider;
    @Mock private OfflinePageLoadUrlDelegate mOfflinePageLoadUrlDelegate;
    @Mock private OfflinePageUtils.Internal mOfflinePageUtils;
    @Mock private Tracker mTracker;
    @Mock private ShoppingService mShoppingService;
    @Mock private ChromeAutocompleteSchemeClassifier.Natives mAutocompleteSchemeClassifierJni;
    @Mock private CookieControlsBridge.Natives mCookieControlsBridgeJni;
    @Mock private WebDistillerUrlUtils.Natives mWebDistillerUrlUtilsJni;
    @Mock private PageInfoAboutThisSiteController.Natives mAboutThisSiteControllerJni;

    @Captor private ArgumentCaptor<Callback<Long>> mLastVisitCallbackCaptor;

    private Context mContext;
    private LinearLayout mRowWrapper;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        mRowWrapper = new LinearLayout(mContext);

        Profile.setProfileFromWebContentsForTesting(mProfile);
        OfflinePageUtils.setInstanceForTesting(mOfflinePageUtils);
        TrackerFactory.setTrackerForTests(mTracker);
        ShoppingServiceFactory.setShoppingServiceForTesting(mShoppingService);
        ChromeAutocompleteSchemeClassifierJni.setInstanceForTesting(
                mAutocompleteSchemeClassifierJni);
        CookieControlsBridgeJni.setInstanceForTesting(mCookieControlsBridgeJni);
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        PageInfoAboutThisSiteControllerJni.setInstanceForTesting(mAboutThisSiteControllerJni);
    }

    private ChromePageInfoControllerDelegate createDelegate() {
        TabTestUtils.mockTabJni();
        when(mWebContents.getVisibleUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(anyString()))
                .thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        return new ChromePageInfoControllerDelegate(
                mContext,
                mWebContents,
                /* modalDialogManagerSupplier= */ () -> null,
                mOfflinePageLoadUrlDelegate,
                /* storeInfoActionHandlerSupplier= */ null,
                /* ephemeralTabCoordinatorSupplier= */ null,
                ChromePageInfoHighlight.noHighlight(),
                /* tabCreator= */ null,
                /* packageName= */ null);
    }

    @Test
    public void testCreateAdditionalRowViews_offTheRecord_skipsHistoryRowAndDoesNotCreateBridge() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        PageInfoHistoryController.setProviderForTests(mHistoryProvider);

        ChromePageInfoControllerDelegate delegate = createDelegate();
        Collection<PageInfoSubpageController> controllers =
                delegate.createAdditionalRowViews(mMainController, mRowWrapper);

        assertNull(mRowWrapper.findViewById(PageInfoHistoryController.HISTORY_ROW_ID));
        for (PageInfoSubpageController controller : controllers) {
            assertFalse(controller instanceof PageInfoHistoryController);
        }
        verifyNoInteractions(mHistoryProvider);
    }

    @Test
    public void testCreateAdditionalRowViews_regular_addsHistoryRowAndQueriesLastVisit() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mMainController.getURL()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        PageInfoHistoryController.setProviderForTests(mHistoryProvider);

        ChromePageInfoControllerDelegate delegate = createDelegate();
        Collection<PageInfoSubpageController> controllers =
                delegate.createAdditionalRowViews(mMainController, mRowWrapper);

        assertNotNull(mRowWrapper.findViewById(PageInfoHistoryController.HISTORY_ROW_ID));
        boolean hasHistoryController = false;
        for (PageInfoSubpageController controller : controllers) {
            if (controller instanceof PageInfoHistoryController) {
                hasHistoryController = true;
                break;
            }
        }
        assertTrue(hasHistoryController);

        verify(mHistoryProvider)
                .getLastVisitToHostBeforeRecentNavigations(
                        eq(JUnitTestGURLs.EXAMPLE_URL.getHost()),
                        mLastVisitCallbackCaptor.capture());
        mLastVisitCallbackCaptor.getValue().onResult(0L);
        verify(mHistoryProvider).destroy();
    }

    @Test
    public void testConstructor_incognitoDelegate_asserts() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);
        when(mDelegate.isIncognito()).thenReturn(true);
        PageInfoHistoryController.setProviderForTests(mHistoryProvider);
        PageInfoRowView rowView = new PageInfoRowView(mContext, /* attrs= */ null);

        assertThrows(
                AssertionError.class,
                () ->
                        new PageInfoHistoryController(
                                mMainController,
                                rowView,
                                mDelegate,
                                /* tabSupplier= */ () -> null));
        verifyNoInteractions(mHistoryProvider);
    }
}
