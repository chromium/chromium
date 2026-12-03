// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.graphics.Color;
import android.net.Uri;
import android.view.View;
import android.widget.FrameLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.native_page.NativePage.SmoothTransitionDelegate;
import org.chromium.chrome.browser.url_constants.ExtensionsUrlOverrideRegistry;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.components.security_state.SecurityStateModelJni;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.NavigationResult;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.navigation_controller.UserAgentOverrideOption;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;

/** Unit tests for {@link TabNativePageController}. */
@NullMarked
@RunWith(BaseRobolectricTestRunner.class)
@SuppressWarnings("NullAway.Init")
public class TabNativePageControllerUnitTest {
    private static final int TAB_ID = 456;
    private static final String NTP_URL = "chrome-native://newtab/";
    private static final String CHROME_NTP_URL = "chrome://newtab/";
    private static final String BOOKMARKS_URL = "chrome-native://bookmarks/";
    private static final String BOOKMARKS_FOLDER_URL = "chrome-native://bookmarks/folder/123";
    private static final String CHROME_BOOKMARKS_URL = "chrome://bookmarks/";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private TabDelegateFactory mDelegateFactory;
    @Mock private TabWebContentsDelegateAndroid mTabWebContentsDelegateAndroid;
    @Mock private TabObserver mObserver;
    @Mock private WebContents mWebContents;
    @Mock private NavigationController mNavigationController;
    @Mock private TabImpl.Natives mTabImplJni;
    @Mock private SecurityStateModel.Natives mSecurityStateModelJni;
    @Captor private ArgumentCaptor<LoadUrlParams> mLoadUrlParamsCaptor;

    private Activity mActivity;
    private TabImpl mTab;
    private TabNativePageController mController;
    private @Nullable WindowAndroid mTopLevelWindow;
    private @Nullable LoadUrlParams mPendingLoadParams;
    private boolean mIsDisplayingBackForwardAnimation;
    private boolean mIsTabHidden = true;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getOcclusionSupplier()).thenReturn(ObservableSuppliers.alwaysFalse());
        TabImplJni.setInstanceForTesting(mTabImplJni);
        SecurityStateModelJni.setInstanceForTesting(mSecurityStateModelJni);
        when(mDelegateFactory.createWebContentsDelegate(any()))
                .thenReturn(mTabWebContentsDelegateAndroid);
        lenient().when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        lenient()
                .when(mNavigationController.loadUrl(any()))
                .thenReturn(NavigationResult.createSuccess(mock(NavigationHandle.class)));
        lenient().when(mWebContents.getTopLevelNativeWindow()).thenAnswer(_ -> mTopLevelWindow);
        doAnswer(
                        inv -> {
                            mTopLevelWindow = inv.getArgument(0);
                            return null;
                        })
                .when(mWebContents)
                .setTopLevelNativeWindow(any());
        lenient()
                .doAnswer(
                        _ -> {
                            mTab.clearNativePtr();
                            return null;
                        })
                .when(mTabImplJni)
                .destroy(1L);

        mTab =
                new TabImpl(TAB_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public boolean isHidden() {
                        return mIsTabHidden;
                    }

                    @Override
                    public @Nullable LoadUrlParams getPendingLoadParams() {
                        return mPendingLoadParams;
                    }

                    @Override
                    public boolean isDisplayingBackForwardAnimation() {
                        return mIsDisplayingBackForwardAnimation;
                    }

                    @Override
                    public @UserAgentOverrideOption int calculateUserAgentOverrideOption(
                            @Nullable GURL url) {
                        return UserAgentOverrideOption.INHERIT;
                    }
                };
        mTab.setNativePtrForTesting(1L);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.addObserver(mObserver);
        mController = mTab.getNativePageControllerForTesting();
    }

    @After
    public void tearDown() {
        ExtensionsUrlOverrideRegistry.resetRegistry();
        UrlConstantResolverFactory.resetResolvers();
    }

    private NativePage mockNativePage(String url) {
        NativePage page = mock(NativePage.class);
        String host = Uri.parse(url).getHost();
        lenient().when(page.getUrl()).thenReturn(url);
        lenient().when(page.getHost()).thenReturn(host != null ? host : "");
        lenient().when(page.getTitle()).thenReturn("Title");
        lenient().when(page.getView()).thenReturn(new View(mActivity));
        return page;
    }

    @Test
    public void testMaybeShowNativePage() {
        mTopLevelWindow = null;
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertFalse(mController.maybeShowNativePage(NTP_URL, false, null));
        verify(mDelegateFactory, never()).createNativePage(any(), any(), any(), any());

        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertFalse(mController.maybeShowNativePage(null, false, null));
        assertFalse(mController.maybeShowNativePage("", false, null));

        NativePage liveNtp = mockNativePage(NTP_URL);
        NativePage nextNtp = mockNativePage(NTP_URL);
        mController.showNativePage(liveNtp);
        when(mDelegateFactory.createNativePage(eq(NTP_URL), any(), eq(mTab), isNull()))
                .thenReturn(nextNtp);
        assertTrue(mController.maybeShowNativePage(NTP_URL, /* forceReload= */ false, null));
        verify(mDelegateFactory).createNativePage(NTP_URL, liveNtp, mTab, null);
        verify(mObserver).onTitleUpdated(mTab);
        verify(mObserver).onFaviconUpdated(mTab, null, null);

        assertTrue(mController.maybeShowNativePage(NTP_URL, /* forceReload= */ true, null));
        verify(mDelegateFactory).createNativePage(NTP_URL, null, mTab, null);

        mController.freezeNativePage();
        assertTrue(mController.maybeShowNativePage(NTP_URL, /* forceReload= */ false, null));
        verify(mDelegateFactory, times(2)).createNativePage(NTP_URL, null, mTab, null);

        when(mDelegateFactory.createNativePage(eq(BOOKMARKS_URL), any(), eq(mTab), isNull()))
                .thenAnswer(
                        _ -> {
                            assertTrue(
                                    mController.maybeShowNativePage(
                                            BOOKMARKS_URL, /* forceReload= */ false, null));
                            return mockNativePage(BOOKMARKS_URL);
                        });
        assertTrue(mController.maybeShowNativePage(BOOKMARKS_URL, /* forceReload= */ false, null));
        verify(mDelegateFactory, times(1))
                .createNativePage(eq(BOOKMARKS_URL), any(), eq(mTab), isNull());
    }

    @Test
    public void testShowNativePage_replacesPreviousPageAndNotifiesInOrder() {
        NativePage page1 = mockNativePage(NTP_URL);
        when(page1.getBackgroundColor()).thenReturn(Color.RED);
        mController.showNativePage(page1);
        mTab.updateThemeColor(Color.RED);
        clearInvocations(mObserver);

        mController.showNativePage(page1);
        verifyNoMoreInteractions(mObserver);

        NativePage page2 = mockNativePage(BOOKMARKS_URL);
        when(page2.getBackgroundColor()).thenReturn(Color.BLUE);
        doAnswer(
                        _ -> {
                            assertEquals(page2, mController.getNativePage());
                            verify(page1, never()).destroy();
                            return null;
                        })
                .when(mObserver)
                .onBackgroundColorChanged(mTab, Color.BLUE);

        mController.showNativePage(page2);
        InOrder order = inOrder(mObserver, page1);
        order.verify(mObserver).onBackgroundColorChanged(mTab, Color.BLUE);
        order.verify(mObserver).onDidChangeThemeColor(mTab, TabState.UNSPECIFIED_THEME_COLOR);
        order.verify(mObserver).onContentChanged(mTab);
        order.verify(page1).destroy();
    }

    @Test
    public void testHideNativePage_andBackgroundColorReset() {
        NativePage page1 = mockNativePage(NTP_URL);
        when(page1.getBackgroundColor()).thenReturn(Color.RED);
        mController.showNativePage(page1);
        clearInvocations(mObserver);

        mController.hideNativePage(/* notify= */ true);
        assertNull(mController.getNativePage());
        verify(mObserver).onContentChanged(mTab);
        verify(page1).destroy();

        mTab.notifyDidFirstVisuallyNonEmptyPaint();
        verify(mObserver).onBackgroundColorChanged(mTab, 0);
        mTab.notifyDidFirstVisuallyNonEmptyPaint();
        verifyNoMoreInteractions(mObserver);

        NativePage page2 = mockNativePage(BOOKMARKS_URL);
        when(page2.getBackgroundColor()).thenReturn(Color.RED);
        mController.showNativePage(page2);
        clearInvocations(mObserver);
        mController.hideNativePage(/* notify= */ false);
        verify(mObserver, never()).onContentChanged(mTab);
        mTab.changeWebContentBackgroundColor(Color.GREEN);
        verify(mObserver).onBackgroundColorChanged(mTab, Color.GREEN);
        mTab.notifyDidFirstVisuallyNonEmptyPaint();
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void testSmoothTransition_andViewDetachAlphaReset() {
        Runnable onShown = mock(Runnable.class);
        assertFalse(mController.startSmoothTransition(onShown));
        assertFalse(mController.cancelSmoothTransition());

        mIsDisplayingBackForwardAnimation = true;
        NativePage page = mockNativePage(NTP_URL);
        SmoothTransitionDelegate delegate = mock(SmoothTransitionDelegate.class);
        when(page.enableSmoothTransition()).thenReturn(delegate);
        mController.showNativePage(page);
        verify(delegate).prepare();
        assertTrue(mController.startSmoothTransition(onShown));
        verify(delegate).start(onShown);
        assertFalse(mController.startSmoothTransition(onShown));

        mIsDisplayingBackForwardAnimation = false;
        NativePage page2 = mockNativePage(BOOKMARKS_URL);
        mController.showNativePage(page2);
        View view2 = assertNonNull(page2.getView());
        view2.setAlpha(0.5f);
        mController.onViewDetachedFromWindow(view2);
        assertEquals(1.0f, view2.getAlpha(), 0f);
    }

    @Test
    public void testFreezeAndUnfreezeNativePage() {
        NativePage page = mockNativePage(NTP_URL);
        FrameLayout parent = new FrameLayout(mActivity);
        View view = assertNonNull(page.getView());
        parent.addView(view);
        mController.showNativePage(page);

        mController.freezeNativePage();
        assertEquals(page, mController.getNativePage());
        assertFalse(mController.maybeUnfreezeNativePage());

        parent.removeView(view);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(page).destroy();

        NativePage recreatedPage = mockNativePage(NTP_URL);
        when(mDelegateFactory.createNativePage(NTP_URL, null, mTab, null))
                .thenReturn(recreatedPage);
        assertTrue(mController.maybeUnfreezeNativePage());
        assertEquals(recreatedPage, mController.getNativePage());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testMaybeUnfreezeNativePage_whenUrlBecomesOverridden_hidesFrozenPageAndLoadsUrl() {
        NativePage page = mockNativePage(NTP_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        // Simulate a URL override becoming active while frozen so chrome-native://newtab/ resolves
        // to chrome://newtab/ and createNativePage returns null.
        ExtensionsUrlOverrideRegistry.setNtpOverrideEnabled(true);
        when(mDelegateFactory.createNativePage(CHROME_NTP_URL, null, mTab, null)).thenReturn(null);

        assertFalse(mController.maybeUnfreezeNativePage());
        assertNull(mController.getNativePage());
        verify(mDelegateFactory, never()).createNativePage(eq(NTP_URL), any(), any(), any());
        // Invoked once during unfreeze and once inside mTab.loadUrl().
        verify(mDelegateFactory, times(2)).createNativePage(CHROME_NTP_URL, null, mTab, null);
        verify(mObserver).onContentChanged(mTab);

        verify(mNavigationController).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(CHROME_NTP_URL, mLoadUrlParamsCaptor.getValue().getUrl());
        assertTrue(mLoadUrlParamsCaptor.getValue().getShouldReplaceCurrentEntry());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void
            testMaybeUnfreezeNativePage_whenSubpathUrlBecomesOverridden_hidesFrozenPageAndLoadsUrl() {
        NativePage page = mockNativePage(BOOKMARKS_FOLDER_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        // Simulate a bookmarks override becoming active while frozen so a folder subpath URL
        // resolves to chrome://bookmarks/ and createNativePage returns null.
        ExtensionsUrlOverrideRegistry.setBookmarksPageOverrideEnabled(true);
        when(mDelegateFactory.createNativePage(CHROME_BOOKMARKS_URL, null, mTab, null))
                .thenReturn(null);

        assertFalse(mController.maybeUnfreezeNativePage());
        assertNull(mController.getNativePage());
        verify(mDelegateFactory, never())
                .createNativePage(eq(BOOKMARKS_FOLDER_URL), any(), any(), any());
        // Invoked once during unfreeze and once inside mTab.loadUrl().
        verify(mDelegateFactory, times(2)).createNativePage(CHROME_BOOKMARKS_URL, null, mTab, null);
        verify(mObserver).onContentChanged(mTab);

        verify(mNavigationController).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(CHROME_BOOKMARKS_URL, mLoadUrlParamsCaptor.getValue().getUrl());
        assertTrue(mLoadUrlParamsCaptor.getValue().getShouldReplaceCurrentEntry());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    @DisableFeatures(ChromeFeatureList.RECOVER_FROM_UNCREATABLE_NATIVE_PAGE)
    public void testMaybeUnfreezeNativePage_whenKillSwitchDisabled_doesNotRecover() {
        NativePage page = mockNativePage(CHROME_NTP_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        when(mDelegateFactory.createNativePage(CHROME_NTP_URL, null, mTab, null)).thenReturn(null);

        assertFalse(mController.maybeUnfreezeNativePage());
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mObserver, never()).onContentChanged(mTab);
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    @DisableFeatures(ChromeFeatureList.RECOVER_FROM_UNCREATABLE_NATIVE_PAGE)
    public void testMaybeUnfreezeNativePage_whenKillSwitchDisabled_skipsUrlOverrideResolution() {
        NativePage page = mockNativePage(NTP_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        ExtensionsUrlOverrideRegistry.setNtpOverrideEnabled(true);
        NativePage recreatedPage = mockNativePage(NTP_URL);
        when(mDelegateFactory.createNativePage(NTP_URL, null, mTab, null))
                .thenReturn(recreatedPage);

        assertTrue(mController.maybeUnfreezeNativePage());
        assertEquals(recreatedPage, mController.getNativePage());
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    public void testMaybeUnfreezeNativePage_whileDetached_keepsFrozenPage() {
        NativePage page = mockNativePage(CHROME_NTP_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());

        mTopLevelWindow = null;
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(mTab.isDetachedFromActivity());
        clearInvocations(mObserver, mNavigationController, mDelegateFactory);

        assertFalse(mController.maybeUnfreezeNativePage());
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mDelegateFactory, never()).createNativePage(any(), any(), any(), any());
        verify(mObserver, never()).onContentChanged(mTab);
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testOnAttachToWindow_visibleTabWhenUrlBecomesOverridden_hidesNativePage() {
        mIsTabHidden = false;
        when(mWebContents.getVisibleUrl()).thenReturn(new GURL(NTP_URL));

        NativePage page = mockNativePage(NTP_URL);
        FrameLayout parent = new FrameLayout(mActivity);
        parent.addView(assertNonNull(page.getView()));
        mController.showNativePage(page);

        mTopLevelWindow = null;
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        ExtensionsUrlOverrideRegistry.setNtpOverrideEnabled(true);
        when(mDelegateFactory.createNativePage(CHROME_NTP_URL, null, mTab, null)).thenReturn(null);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        assertNull(mController.getNativePage());
        verify(mDelegateFactory, never()).createNativePage(eq(NTP_URL), any(), any(), any());
        // Invoked once during onAttachToWindow and once inside mTab.loadUrl().
        verify(mDelegateFactory, times(2)).createNativePage(CHROME_NTP_URL, null, mTab, null);
        verify(mObserver).onContentChanged(mTab);

        verify(mNavigationController).loadUrl(mLoadUrlParamsCaptor.capture());
        assertEquals(CHROME_NTP_URL, mLoadUrlParamsCaptor.getValue().getUrl());
        assertTrue(mLoadUrlParamsCaptor.getValue().getShouldReplaceCurrentEntry());
    }

    @Test
    public void testOnAttachToWindow_whenNavigationAwayPending_doesNotRecover() {
        mIsTabHidden = false;
        when(mWebContents.getVisibleUrl()).thenReturn(new GURL(CHROME_NTP_URL));
        when(mNavigationController.getPendingEntry()).thenReturn(mock(NavigationEntry.class));

        NativePage page = mockNativePage(NTP_URL);
        FrameLayout parent = new FrameLayout(mActivity);
        parent.addView(assertNonNull(page.getView()));
        mController.showNativePage(page);

        mTopLevelWindow = null;
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        when(mDelegateFactory.createNativePage(CHROME_NTP_URL, null, mTab, null)).thenReturn(null);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mNavigationController).getPendingEntry();
        verify(mObserver, never()).onContentChanged(mTab);
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    public void testOnAttachToWindow_whenUrlDoesNotMatchExpectedSchemeOrHost_doesNotRecover() {
        mIsTabHidden = false;
        NativePage page = mockNativePage(NTP_URL);
        FrameLayout parent = new FrameLayout(mActivity);
        parent.addView(assertNonNull(page.getView()));
        mController.showNativePage(page);

        mTopLevelWindow = null;
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        // Non-native scheme with matching host should not trigger recovery.
        when(mWebContents.getVisibleUrl()).thenReturn(new GURL("https://newtab/"));
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mNavigationController, never()).loadUrl(any());

        // Native scheme with different host should not trigger recovery.
        mTopLevelWindow = null;
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        clearInvocations(mObserver, mNavigationController);
        when(mWebContents.getVisibleUrl()).thenReturn(new GURL("chrome://settings/"));
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mObserver, never()).onContentChanged(mTab);
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    public void testMaybeUnfreezeNativePage_whenPendingNavigationExists_doesNotRecover() {
        NativePage page = mockNativePage(CHROME_NTP_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        when(mDelegateFactory.createNativePage(CHROME_NTP_URL, null, mTab, null)).thenReturn(null);

        // Pending NavigationEntry in WebContents prevents recovery.
        when(mNavigationController.getPendingEntry()).thenReturn(mock(NavigationEntry.class));
        assertFalse(mController.maybeUnfreezeNativePage());
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mNavigationController, never()).loadUrl(any());

        // Pending lazy LoadUrlParams on Tab also prevents recovery.
        lenient().when(mNavigationController.getPendingEntry()).thenReturn(null);
        mPendingLoadParams = new LoadUrlParams("https://example.com/");
        assertFalse(mController.maybeUnfreezeNativePage());
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mObserver, never()).onContentChanged(mTab);
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    public void testMaybeUnfreezeNativePage_whenPdfPageUncreatable_doesNotRecover() {
        String pdfUrl = "chrome-native://pdf/";
        NativePage pdfPage = mockNativePage(pdfUrl);
        when(pdfPage.isPdf()).thenReturn(true);
        mController.showNativePage(pdfPage);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        when(mDelegateFactory.createNativePage(eq(pdfUrl), isNull(), eq(mTab), any()))
                .thenReturn(null);

        assertFalse(mController.maybeUnfreezeNativePage());
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        verify(mObserver, never()).onContentChanged(mTab);
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    public void testMaybeUnfreezeNativePage_whenObserverDestroysTabDuringHide_skipsLoadUrl() {
        NativePage page = mockNativePage(CHROME_NTP_URL);
        mController.showNativePage(page);
        mController.freezeNativePage();
        assertTrue(assertNonNull(mController.getNativePage()).isFrozen());
        clearInvocations(mObserver, mNavigationController);

        when(mDelegateFactory.createNativePage(CHROME_NTP_URL, null, mTab, null)).thenReturn(null);
        doAnswer(
                        _ -> {
                            mTab.destroy();
                            return null;
                        })
                .when(mObserver)
                .onContentChanged(mTab);

        assertFalse(mController.maybeUnfreezeNativePage());
        assertTrue(mTab.isDestroyed());
        verify(mNavigationController, never()).loadUrl(any());
    }

    @Test
    public void testPrepareForDestroyAndDestroy_teardownOrdering() {
        FrameLayout parent = new FrameLayout(mActivity);
        NativePage pageBeforeDestroy = mockNativePage(BOOKMARKS_URL);
        View viewBeforeDestroy = assertNonNull(pageBeforeDestroy.getView());
        parent.addView(viewBeforeDestroy);
        mController.showNativePage(pageBeforeDestroy);
        doAnswer(
                        _ -> {
                            assertNull(viewBeforeDestroy.getParent());
                            assertEquals(pageBeforeDestroy, mTab.getNativePage());
                            verify(pageBeforeDestroy, never()).destroy();
                            return null;
                        })
                .when(mObserver)
                .onDestroyed(mTab);

        mTab.destroy();
        verify(mObserver).onDestroyed(mTab);
        verify(pageBeforeDestroy).destroy();
        assertNull(mController.getNativePage());
        assertEquals("Title", mTab.getTitle());
    }
}
