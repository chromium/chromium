// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.CoreMatchers.equalTo;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Application;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.util.SparseArray;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewStructure;
import android.view.autofill.AutofillManager;
import android.view.autofill.AutofillValue;
import android.widget.FrameLayout;

import androidx.annotation.Nullable;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.Token;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.SwipeRefreshHandler;
import org.chromium.chrome.browser.content.WebContentsFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.pdf.PdfUtils;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.rlz.RevenueStats;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab.LoadUrlResult;
import org.chromium.chrome.browser.tab.Tab.TabLoadStatus;
import org.chromium.chrome.browser.tabmodel.SettableLookAheadObservableSupplier;
import org.chromium.chrome.browser.ui.native_page.BeforeUnloadCallback;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.native_page.NativePage.SmoothTransitionDelegate;
import org.chromium.components.autofill.AndroidAutofillFeatures;
import org.chromium.components.autofill.AutofillProvider;
import org.chromium.components.autofill.AutofillProviderJni;
import org.chromium.components.autofill.AutofillProviderUMA;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.external_intents.RedirectHandler;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.components.security_state.SecurityStateModelJni;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.DetachReason;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content.browser.selection.SelectionPopupControllerImpl;
import org.chromium.content_public.browser.AdditionalNavigationParams;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.NavigationResult;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestOrigins;
import org.chromium.url.Origin;

import java.lang.ref.WeakReference;

/** Tests for {@link Tab}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabUnitTest {
    private static final int TAB1_ID = 456;
    private static final int TAB2_ID = 789;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private AutofillProvider mAutofillProvider;
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WindowAndroid mWindowWithoutActivity;
    @Mock private TabObserver mObserver;
    @Mock private NativePage mNativePage;
    @Mock private TabDelegateFactory mDelegateFactory;
    @Mock private TabWebContentsDelegateAndroid mTabWebContentsDelegateAndroid;

    @Mock(extraInterfaces = {WebContentsObserver.Observable.class})
    private WebContents mWebContents;

    @Mock private NavigationController mNavigationController;
    @Mock private UserPrefs.Natives mUserPrefsNatives;
    @Mock private PrefService mPrefs;
    @Mock private AutofillProvider.Natives mAutofillProviderNatives;
    @Mock TabImpl.Natives mNativeMock;
    @Mock private SecurityStateModel.Natives mSecurityStateModelNatives;
    @Mock private SelectionPopupControllerImpl mSelectionPopupController;
    @Mock private WebsitePreferenceBridge.Natives mWebsitePreferenceBridgeJniMock;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private BeforeUnloadCallback mBeforeUnloadCallback;

    private final SettableLookAheadObservableSupplier<Tab> mTabSupplier =
            new SettableLookAheadObservableSupplier<>();
    private Activity mActivity;
    private View mNativePageView;
    private TabImpl mTab;
    private boolean mIsTabHidden;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        doReturn(new WeakReference<>(ContextUtils.getApplicationContext()))
                .when(mWindowAndroid)
                .getContext();
        doReturn(ObservableSuppliers.alwaysFalse()).when(mWindowAndroid).getOcclusionSupplier();
        UserPrefsJni.setInstanceForTesting(mUserPrefsNatives);
        SecurityStateModelJni.setInstanceForTesting(mSecurityStateModelNatives);
        AutofillProviderJni.setInstanceForTesting(mAutofillProviderNatives);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mWebsitePreferenceBridgeJniMock);
        TabImplJni.setInstanceForTesting(mNativeMock);
        when(mUserPrefsNatives.get(mProfile)).thenReturn(mPrefs);
        when(mPrefs.createPrefChangeRegistrar()).thenReturn(mPrefChangeRegistrar);
        when(mWebContents.getOrSetUserData(eq(SelectionPopupControllerImpl.class), any()))
                .thenReturn(mSelectionPopupController);
        when(mNavigationController.loadUrl(any())).thenReturn(NavigationResult.createSuccess(null));

        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        mTab.addObserver(mObserver);
        mTab.setAutofillProvider(mAutofillProvider);
    }

    @Test
    public void testOnAddedToTabModel_SendsDidInsertUpdate() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        mTab.setNativePtrForTesting(1);

        mTab.onAddedToTabModel(mTabSupplier, ignored -> false);
        verify(mNativeMock).sendDidInsertUpdate(anyLong());
    }

    @Test
    public void testSendsDidActivateUpdate() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        mTab.setNativePtrForTesting(1);

        mTab.onAddedToTabModel(mTabSupplier, ignored -> false);
        mTabSupplier.set(mTab);
        verify(mNativeMock).sendDidActivateUpdate(anyLong());
    }

    @Test
    public void testSendsWillDeactivateUpdate() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        mTab.setNativePtrForTesting(1);

        mTab.onAddedToTabModel(mTabSupplier, ignored -> false);

        // Set as active first to set mWasLastActive to true.
        mTabSupplier.set(mTab);

        mTabSupplier.set(null);
        verify(mNativeMock).sendWillDeactivateUpdate(anyLong());
    }

    @Test
    public void testSetRootIdWithChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertThat(mTab.getRootId(), equalTo(TAB1_ID));

        mTab.setRootId(TAB2_ID);

        verify(mObserver).onRootIdChanged(mTab, TAB2_ID);

        assertThat(mTab.getRootId(), equalTo(TAB2_ID));
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.DIRTY));
    }

    @Test
    public void testSetRootIdWithoutChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertThat(mTab.getRootId(), equalTo(TAB1_ID));
        TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                .clearTabStateDirtiness();

        mTab.setRootId(TAB1_ID);

        verify(mObserver, never()).onRootIdChanged(any(Tab.class), anyInt());
        assertThat(mTab.getRootId(), equalTo(TAB1_ID));
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.CLEAN));
    }

    @Test
    public void testSetTabGroupIdWithChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertNull(mTab.getTabGroupId());

        long tokenHigh = 0x1234567890L;
        long tokenLow = 0xABCDEF;
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(tokenHigh, tokenLow));
        checkTabGroupIdChange(tabGroupId);

        // Reverse field order so the token is unequal.
        tabGroupId = TabGroupId.fromRawToken(new Token(tokenLow, tokenHigh));
        checkTabGroupIdChange(tabGroupId);

        checkTabGroupIdChange(null);
    }

    private void checkTabGroupIdChange(@Nullable TabGroupId tabGroupId) {
        mTab.setTabGroupId(tabGroupId);

        verify(mObserver).onTabGroupIdChanged(mTab, tabGroupId);

        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(
                        mTab, TabStateAttributes.StoreKey.class);
        assertThat(mTab.getTabGroupId(), equalTo(tabGroupId));
        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.DIRTY));

        attributes.clearTabStateDirtiness();
    }

    @Test
    public void testSetTabGroupIdWithoutChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertNull(mTab.getTabGroupId());
        TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                .clearTabStateDirtiness();

        mTab.setTabGroupId(null);

        verify(mObserver, never()).onTabGroupIdChanged(any(Tab.class), any());
        assertNull(mTab.getTabGroupId());
        assertThat(
                TabStateAttributesRegistry.getAttributesFor(mTab, TabStateAttributes.StoreKey.class)
                        .getDirtinessState(),
                equalTo(TabStateAttributes.DirtinessState.CLEAN));
    }

    @Test
    public void testSetTabHasSensitiveContentWithChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(
                        mTab, TabStateAttributes.StoreKey.class);

        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertFalse(mTab.getTabHasSensitiveContent());

        mTab.setTabHasSensitiveContent(true);
        verify(mObserver).onTabContentSensitivityChanged(mTab, true);
        assertTrue(mTab.getTabHasSensitiveContent());
        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.UNTIDY));
    }

    @Test
    public void testSetTabHasSensitiveContentWithoutChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(
                        mTab, TabStateAttributes.StoreKey.class);

        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertFalse(mTab.getTabHasSensitiveContent());

        mTab.setTabHasSensitiveContent(false);

        verify(mObserver, never()).onTabContentSensitivityChanged(any(Tab.class), anyBoolean());
        assertFalse(mTab.getTabHasSensitiveContent());
        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.CLEAN));
    }

    @Test
    public void testSetIsPinnedWithChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(
                        mTab, TabStateAttributes.StoreKey.class);

        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertFalse(mTab.getIsPinned());

        mTab.setIsPinned(true);
        verify(mObserver).onTabPinnedStateChanged(mTab, true);
        assertTrue(mTab.getIsPinned());
        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.DIRTY));
    }

    @Test
    public void testSetIsPinnedWithoutChange() {
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabStateAttributes.StoreKey.class, TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(
                        mTab, TabStateAttributes.StoreKey.class);

        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.CLEAN));
        assertFalse(mTab.getIsPinned());

        mTab.setIsPinned(false);

        verify(mObserver, never()).onTabPinnedStateChanged(any(Tab.class), anyBoolean());
        assertFalse(mTab.getIsPinned());
        assertThat(
                attributes.getDirtinessState(), equalTo(TabStateAttributes.DirtinessState.CLEAN));
    }

    private SmoothTransitionDelegate setupTabWithNativePage() {
        TabImplJni.setInstanceForTesting(mNativeMock);

        SmoothTransitionDelegate smoothTransitionDelegate = mock(SmoothTransitionDelegate.class);
        doReturn(smoothTransitionDelegate).when(mNativePage).enableSmoothTransition();
        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        mNativePageView = new View(mActivity);
        doReturn(mNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), any(Tab.class), any());
        doReturn(false).when(mNativePage).isFrozen();
        doReturn(mNativePageView).when(mNativePage).getView();
        doReturn("newtab").when(mNativePage).getHost();
        doReturn("chrome-native://newtab/").when(mNativePage).getUrl();
        doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();
        doAnswer(
                        inv -> {
                            WindowAndroid window = inv.getArgument(0);
                            doReturn(window).when(mWebContents).getTopLevelNativeWindow();
                            return null;
                        })
                .when(mWebContents)
                .setTopLevelNativeWindow(any());
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();

        mIsTabHidden = true;
        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public GURL getUrl() {
                        return new GURL("chrome-native://newtab/");
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }

                    @Override
                    public boolean isHidden() {
                        return mIsTabHidden;
                    }

                    @Override
                    public boolean isDisplayingBackForwardAnimation() {
                        return true;
                    }

                    @Override
                    void pushNativePageStateToNavigationEntry() {}
                };
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.show(TabSelectionType.FROM_USER);
        mIsTabHidden = false;
        mTab.addObserver(mObserver);
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        mTab.getAttachStateChangeListenerForTesting().onViewAttachedToWindow(mNativePageView);
        return smoothTransitionDelegate;
    }

    @Test
    @DisableFeatures({ChromeFeatureList.DEFER_DETACHED_NATIVE_PAGE_FREEZE})
    @EnableFeatures({ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testFreezeDetachedNativePage() {
        SmoothTransitionDelegate smoothTransitionDelegate = setupTabWithNativePage();
        assertTrue(mTab.isUserInteractable());
        assertEquals(mNativePage, mTab.getNativePage());
        assertEquals(mNativePageView, mTab.getView());
        verify(smoothTransitionDelegate).prepare();
        clearInvocations(mObserver);

        FrameLayout parent = new FrameLayout(mActivity);
        parent.addView(mNativePageView);
        doAnswer(
                        inv -> {
                            assertTrue(mTab.isDetachedFromActivity());
                            assertEquals(parent, mNativePageView.getParent());
                            verify(mNativePage, never()).destroy();
                            return null;
                        })
                .when(mObserver)
                .onInteractabilityChanged(mTab, /* isInteractable= */ false);

        // Detaching the Tab should notify onInteractabilityChanged(false) while the NativePage view
        // is still attached to its parent, then remove the NativePage view from its parent,
        // cancel any active SmoothTransitionDelegate, freeze the NativePage, and finally notify
        // onContentChanged.
        InOrder inOrder = inOrder(mObserver, mNativePage);
        doReturn(null).when(mWebContents).getTopLevelNativeWindow();
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        inOrder.verify(mObserver).onInteractabilityChanged(mTab, /* isInteractable= */ false);
        inOrder.verify(mNativePage).destroy();
        inOrder.verify(mObserver).onContentChanged(mTab);
        assertNull(mNativePageView.getParent());
        verify(smoothTransitionDelegate).cancel();
        assertNotEquals(mNativePage, mTab.getNativePage());
        assertTrue(mTab.getNativePage().isFrozen());
        assertNull(mTab.getView());

        // Reattaching a hidden Tab should keep the NativePage frozen and getView() null.
        clearInvocations(mDelegateFactory);
        mIsTabHidden = true;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertTrue(mTab.getNativePage().isFrozen());
        assertNull(mTab.getView());
        verify(mDelegateFactory, never()).createNativePage(any(), any(), any(), any());

        // Reattaching a visible Tab should reload and unfreeze the NativePage.
        NativePage newNativePage = mock(NativePage.class);
        View newNativePageView = new View(mActivity);
        doReturn(newNativePageView).when(newNativePage).getView();
        doReturn(false).when(newNativePage).isFrozen();
        doReturn("newtab").when(newNativePage).getHost();
        doReturn("chrome-native://newtab/").when(newNativePage).getUrl();
        doReturn(smoothTransitionDelegate).when(newNativePage).enableSmoothTransition();
        doReturn(newNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), any(Tab.class), any());

        mIsTabHidden = false;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertFalse(mTab.getNativePage().isFrozen());
        assertEquals(newNativePage, mTab.getNativePage());
        assertEquals(newNativePageView, mTab.getView());
    }

    @Test
    public void testDeferFreezeDetachedNativePageUntilActivityStopped() {
        setupTabWithNativePage();

        View view = new View(ContextUtils.getApplicationContext());
        doReturn(view).when(mNativePage).getView();
        FrameLayout parent = new FrameLayout(ContextUtils.getApplicationContext());
        parent.addView(view);
        assertEquals(parent, view.getParent());

        try {
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.CREATED);
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);

            // 1. Detaching while RESUMED defers freezing the NativePage.
            doReturn(null).when(mWebContents).getTopLevelNativeWindow();
            mTab.updateAttachment(null, null);
            assertTrue(mTab.isDetachedFromActivity());
            assertNull(mTab.getView());
            assertEquals(parent, view.getParent());
            assertFalse(mTab.getNativePage().isFrozen());
            verify(mNativePage, never()).destroy();

            // 2. Reattaching cancels the deferred freeze listener and detaches the old view.
            doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();
            mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
            assertNull(view.getParent());
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
            assertFalse(mTab.getNativePage().isFrozen());
            verify(mNativePage, never()).destroy();

            // 3. Detaching again while RESUMED freezes on STOPPED.
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);
            doReturn(null).when(mWebContents).getTopLevelNativeWindow();
            mTab.updateAttachment(null, null);
            assertFalse(mTab.getNativePage().isFrozen());
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
            assertTrue(mTab.getNativePage().isFrozen());
            verify(mNativePage).destroy();
        } finally {
            ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.DESTROYED);
        }
    }

    @Test
    public void testDetachingHiddenTabFreezesImmediately() {
        setupTabWithNativePage();

        mIsTabHidden = true;
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.RESUMED);

        doReturn(null).when(mWebContents).getTopLevelNativeWindow();
        mTab.updateAttachment(null, null);

        assertTrue(mTab.isDetachedFromActivity());
        assertTrue(mTab.getNativePage().isFrozen());
        verify(mNativePage).destroy();
    }

    @Test
    public void testDestroy_detachesNativePageView() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        mTab.setNativePtrForTesting(1);
        doAnswer(
                        invocation -> {
                            mTab.clearNativePtr();
                            return null;
                        })
                .when(mNativeMock)
                .destroy(1);

        FrameLayout parent = new FrameLayout(ContextUtils.getApplicationContext());
        View view = new View(ContextUtils.getApplicationContext());
        parent.addView(view);
        doReturn(view).when(mNativePage).getView();
        doReturn(false).when(mNativePage).isFrozen();

        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        assertEquals(parent, view.getParent());

        mTab.destroy();
        assertNull(view.getParent());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testOnViewDetachedFromWindow_doesNotCrashWhenNativePageIsFrozen() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        View view = new View(ContextUtils.getApplicationContext());

        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        doReturn(mNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), any(Tab.class), any());
        doReturn(false).when(mNativePage).isFrozen();
        doReturn(view).when(mNativePage).getView();
        doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();

        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public WindowAndroid getWindowAndroid() {
                        return mWindowAndroid;
                    }

                    @Override
                    void updateWindowAndroid(WindowAndroid windowAndroid) {}

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }

                    @Override
                    public boolean isNativePage() {
                        return true;
                    }

                    @Override
                    public boolean isHidden() {
                        return false;
                    }

                    @Override
                    void pushNativePageStateToNavigationEntry() {}
                };
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertEquals(mNativePage, mTab.getNativePage());

        mTab.freezeNativePage();
        assertTrue(mTab.getNativePage().isFrozen());

        // When the old view is detached from window after freezing (e.g. during activity
        // destruction), onViewDetachedFromWindow should not query getView() on FrozenNativePage.
        mTab.getAttachStateChangeListenerForTesting().onViewDetachedFromWindow(view);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateAttachment_reattachHiddenFreezesWhenViewHasNoParent() {
        TabImplJni.setInstanceForTesting(mNativeMock);

        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        doReturn(mNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), any(Tab.class), any());
        doReturn(false).when(mNativePage).isFrozen();

        FrameLayout parent = new FrameLayout(ContextUtils.getApplicationContext());
        View view = new View(ContextUtils.getApplicationContext());
        parent.addView(view);
        doReturn(view).when(mNativePage).getView();

        doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();

        boolean[] isHidden = new boolean[] {false};
        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public WindowAndroid getWindowAndroid() {
                        return mWindowAndroid;
                    }

                    @Override
                    void updateWindowAndroid(WindowAndroid windowAndroid) {}

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }

                    @Override
                    public boolean isNativePage() {
                        return true;
                    }

                    @Override
                    public boolean isHidden() {
                        return isHidden[0];
                    }

                    @Override
                    void pushNativePageStateToNavigationEntry() {}
                };
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        assertEquals(mNativePage, mTab.getNativePage());
        assertEquals(view, mTab.getView());
        assertEquals(parent, view.getParent());
        assertEquals(1, parent.getChildCount());

        // Detaching the tab should remove getView() from its parent ViewGroup and freeze the
        // native page.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertNull(view.getParent());
        assertEquals(0, parent.getChildCount());
        assertNotEquals(mTab.getNativePage(), mNativePage);
        assertTrue(mTab.getNativePage().isFrozen());
        verify(mNativePage).destroy();

        // Re-attaching the tab while hidden should keep the native page frozen without recreating
        // it.
        clearInvocations(mDelegateFactory);
        isHidden[0] = true;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertTrue(mTab.getNativePage().isFrozen());
        verify(mDelegateFactory, never()).createNativePage(any(), any(), any(), any());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateAttachment_unfrozenNativePageWithParentFrozenWhenHidden() {
        TabImplJni.setInstanceForTesting(mNativeMock);

        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        doReturn(mNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), any(Tab.class), any());
        doReturn(false).when(mNativePage).isFrozen();

        FrameLayout parent = new FrameLayout(mActivity);
        View view = new View(mActivity);
        parent.addView(view);
        doReturn(view).when(mNativePage).getView();

        doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();

        boolean[] isHidden = new boolean[] {false};
        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public WindowAndroid getWindowAndroid() {
                        return mWindowAndroid;
                    }

                    @Override
                    void updateWindowAndroid(WindowAndroid windowAndroid) {}

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }

                    @Override
                    public boolean isNativePage() {
                        return true;
                    }

                    @Override
                    public boolean isHidden() {
                        return isHidden[0];
                    }

                    @Override
                    public boolean isDetachedFromActivity() {
                        return false;
                    }

                    @Override
                    void pushNativePageStateToNavigationEntry() {}
                };
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        assertEquals(mNativePage, mTab.getNativePage());

        // The view still has a parent upon re-attaching hidden without a prior detach.
        assertEquals(parent, view.getParent());

        clearInvocations(mDelegateFactory);
        isHidden[0] = true;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        // When a native page view has a parent ViewGroup upon hidden re-attachment, its view is
        // detached from its parent and the native page is frozen and destroyed without recreating
        // it.
        assertNull(view.getParent());
        assertTrue(mTab.getNativePage().isFrozen());
        verify(mNativePage).destroy();
        verify(mDelegateFactory, never()).createNativePage(any(), any(), any(), any());
    }

    @Test
    public void testUpdateTitle_keepsNavigationEntryTitleInSyncWithNativePage() {
        TabImplJni.setInstanceForTesting(mNativeMock);

        String pdfUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fwww.foo.com%2Ftest.pdf";
        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        doReturn(true).when(mNativePage).isPdf();
        doReturn(false).when(mNativePage).isFrozen();
        doReturn(pdfUrl).when(mNativePage).getUrl();
        doReturn("Loading PDF").when(mNativePage).getTitle();
        doReturn(new View(ContextUtils.getApplicationContext())).when(mNativePage).getView();
        doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();

        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        doReturn("Loading PDF").when(mWebContents).getTitle();
        mTab.updateTitle();
        assertEquals("Loading PDF", mTab.getTitle());
        clearInvocations(mNativeMock);

        // The navigation entry title already matches the native page title.
        mTab.updateTitle();
        verify(mNativeMock, never()).setActiveNavigationEntryTitleForUrl(anyLong(), any(), any());

        // A changed native page title, e.g. once a PDF download completes, is pushed to the
        // navigation entry.
        doReturn("test.pdf").when(mNativePage).getTitle();
        mTab.updateTitle();
        assertEquals("test.pdf", mTab.getTitle());
        verify(mNativeMock).setActiveNavigationEntryTitleForUrl(1L, pdfUrl, "test.pdf");
        doReturn("test.pdf").when(mWebContents).getTitle();
        clearInvocations(mNativeMock);

        // The native page title is pushed again if the navigation entry title was reset, e.g. by
        // the renderer for the placeholder document, even though the tab title is unchanged.
        doReturn("www.foo.com/test.pdf").when(mWebContents).getTitle();
        mTab.updateTitle();
        assertEquals("test.pdf", mTab.getTitle());
        verify(mNativeMock).setActiveNavigationEntryTitleForUrl(1L, pdfUrl, "test.pdf");
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateAttachment_pdfNativePageNotFrozen() {
        TabImplJni.setInstanceForTesting(mNativeMock);

        String pdfUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fwww.foo.com%2Ftest.pdf";
        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        doReturn(true).when(mNativePage).isPdf();
        doReturn(false).when(mNativePage).isFrozen();
        doReturn("test.pdf").when(mNativePage).getTitle();
        doReturn("/tmp/test.pdf").when(mNativePage).getCanonicalFilepath();
        doReturn(true).when(mNativePage).isDownloadSafe();

        FrameLayout parent = new FrameLayout(ContextUtils.getApplicationContext());
        View view = new View(ContextUtils.getApplicationContext());
        parent.addView(view);
        doReturn(view).when(mNativePage).getView();

        doReturn(mWindowAndroid).when(mWebContents).getTopLevelNativeWindow();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();

        boolean[] isHidden = new boolean[] {false};
        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public GURL getUrl() {
                        return new GURL(pdfUrl);
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }

                    @Override
                    public boolean isHidden() {
                        return isHidden[0];
                    }

                    @Override
                    void pushNativePageStateToNavigationEntry() {}
                };
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
        assertEquals(mNativePage, mTab.getNativePage());
        assertEquals(parent, view.getParent());

        // Detaching the tab should NOT freeze or destroy a PDF NativePage, but should detach its
        // view from the old Activity's view hierarchy.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertFalse(mTab.getNativePage().isFrozen());
        verify(mNativePage, never()).destroy();
        assertNull(view.getParent());

        // Reattaching the tab while visible should NOT freeze the PDF NativePage, and should
        // instead call maybeShowNativePage to replace it and destroy the old one.
        NativePage visibleNewNativePage = mock(NativePage.class);
        View visibleNewView = new View(ContextUtils.getApplicationContext());
        parent.addView(visibleNewView);
        doReturn(visibleNewView).when(visibleNewNativePage).getView();
        doReturn(true).when(visibleNewNativePage).isPdf();
        doReturn(false).when(visibleNewNativePage).isFrozen();
        doReturn("test.pdf").when(visibleNewNativePage).getTitle();
        doReturn("/tmp/test.pdf").when(visibleNewNativePage).getCanonicalFilepath();
        doReturn(true).when(visibleNewNativePage).isDownloadSafe();
        doReturn(visibleNewNativePage)
                .when(mDelegateFactory)
                .createNativePage(eq(pdfUrl), eq(mNativePage), eq(mTab), any());

        clearInvocations(mDelegateFactory);
        isHidden[0] = false;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertFalse(mTab.getNativePage().isFrozen());
        assertEquals(visibleNewNativePage, mTab.getNativePage());
        verify(mDelegateFactory).createNativePage(eq(pdfUrl), eq(mNativePage), eq(mTab), any());
        verify(mNativePage).destroy();

        // Detaching again and reattaching the tab while hidden when the PDF NativePage is unfrozen
        // should also NOT freeze it, and should instead call maybeShowNativePage to replace it and
        // destroy the old one.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertFalse(mTab.getNativePage().isFrozen());
        verify(visibleNewNativePage, never()).destroy();
        assertNull(visibleNewView.getParent());

        NativePage hiddenNewNativePage = mock(NativePage.class);
        View hiddenNewView = new View(ContextUtils.getApplicationContext());
        parent.addView(hiddenNewView);
        doReturn(hiddenNewView).when(hiddenNewNativePage).getView();
        doReturn(true).when(hiddenNewNativePage).isPdf();
        doReturn(false).when(hiddenNewNativePage).isFrozen();
        doReturn("pdf").when(hiddenNewNativePage).getHost();
        doReturn(pdfUrl).when(hiddenNewNativePage).getUrl();
        doReturn("test.pdf").when(hiddenNewNativePage).getTitle();
        doReturn("/tmp/test.pdf").when(hiddenNewNativePage).getCanonicalFilepath();
        doReturn(true).when(hiddenNewNativePage).isDownloadSafe();
        doReturn(hiddenNewNativePage)
                .when(mDelegateFactory)
                .createNativePage(eq(pdfUrl), eq(visibleNewNativePage), eq(mTab), any());

        clearInvocations(mDelegateFactory);
        isHidden[0] = true;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertFalse(mTab.getNativePage().isFrozen());
        assertEquals(hiddenNewNativePage, mTab.getNativePage());
        verify(mDelegateFactory)
                .createNativePage(eq(pdfUrl), eq(visibleNewNativePage), eq(mTab), any());
        verify(visibleNewNativePage).destroy();

        // Detaching again should detach the hidden NativePage view from its parent.
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertFalse(mTab.getNativePage().isFrozen());
        assertNull(hiddenNewView.getParent());

        // When the PDF NativePage is already frozen prior to reattachment, reattaching while
        // hidden should keep it frozen and NOT recreate it.
        mTab.freezeNativePage();
        assertTrue(mTab.getNativePage().isFrozen());

        clearInvocations(mDelegateFactory);
        isHidden[0] = true;
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        assertTrue(mTab.getNativePage().isFrozen());
        verify(mDelegateFactory, never()).createNativePage(any(), any(), any(), any());
    }

    @Test
    public void testAutofillUnavailableWithoutPref() {
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(false);
        assertFalse(mTab.providesAutofillStructure());
        mTab.setAutofillProvider(null);

        mTab.onProvideAutofillVirtualStructure(mock(ViewStructure.class), 0);
        verify(mAutofillProvider, never()).onProvideAutoFillVirtualStructure(any(), anyInt());

        mTab.autofill(new SparseArray<>());
        verify(mAutofillProvider, never()).autofill(any());
    }

    @Test
    public void testAutofillRequestsHandledByProvider() {
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(true);
        when(mProfile.isNativeInitialized()).thenReturn(true);
        assertTrue(mTab.providesAutofillStructure());

        ViewStructure structure = mock(ViewStructure.class);
        mTab.onProvideAutofillVirtualStructure(
                structure, View.AUTOFILL_FLAG_INCLUDE_NOT_IMPORTANT_VIEWS);
        verify(mAutofillProvider)
                .onProvideAutoFillVirtualStructure(
                        structure, View.AUTOFILL_FLAG_INCLUDE_NOT_IMPORTANT_VIEWS);

        SparseArray<AutofillValue> values = new SparseArray<>();
        mTab.autofill(values);
        verify(mAutofillProvider).autofill(values);
    }

    @Test
    @EnableFeatures({
        AndroidAutofillFeatures.ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER_NAME,
        ChromeFeatureList.ANDROID_AUTOFILL_PREF_OBSERVER
    })
    public void testColdStart_tabInitializedBeforeProfileReady_recoversAutofill() {
        TabImplJni.setInstanceForTesting(mNativeMock);

        // 1. Simulate Cold Start: Profile is not initialized or pref is false when tab initializes
        when(mProfile.isNativeInitialized()).thenReturn(false);
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(false);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_RESTORE) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public Context getContext() {
                        return mActivity;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        tab.setNativePtrForTesting(1);

        // Tab initially has no autofill provider when pref is false
        tab.mAutofillProvider = null;
        assertFalse(tab.providesAutofillStructure());
        assertNull(tab.mAutofillProvider);
        verify(mNativeMock, never()).initializeAutofillIfNecessary(anyLong());

        // 2. Simulate Profile Native Initialization & Pref Transition later (e.g.
        // AutofillClientProvider finishes)
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(true);

        // Pref change triggers reactive state update
        tab.updateAutofillProviderState();

        // 3. User interacts with Tab 1 (calls onProvideAutofillVirtualStructure)
        ViewStructure structure = mock(ViewStructure.class);
        tab.onProvideAutofillVirtualStructure(
                structure, View.AUTOFILL_FLAG_INCLUDE_NOT_IMPORTANT_VIEWS);

        // 4. Assert that Tab 1 has recovered and instantiated an AutofillProvider!
        assertTrue(tab.providesAutofillStructure());
        assertNotNull(
                "AutofillProvider must be initialized on Tab 1 once profile/pref is ready",
                tab.mAutofillProvider);
        verify(mNativeMock).initializeAutofillIfNecessary(1L);
    }

    @Test
    @EnableFeatures({
        AndroidAutofillFeatures.ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER_NAME,
        ChromeFeatureList.ANDROID_AUTOFILL_PREF_OBSERVER
    })
    public void testAutofillPrefDynamicToggle_updatesProviderAndImportance() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(true);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_RESTORE) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public Context getContext() {
                        return mActivity;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        tab.setNativePtrForTesting(1);

        // Initially enabled
        tab.updateAutofillProviderState();
        assertTrue(tab.providesAutofillStructure());
        assertNotNull(tab.mAutofillProvider);

        // Toggle to disabled
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(false);
        tab.updateAutofillProviderState();
        assertFalse(tab.providesAutofillStructure());
        assertNull(tab.mAutofillProvider);

        // Toggle back to enabled
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(true);
        tab.updateAutofillProviderState();
        assertTrue(tab.providesAutofillStructure());
        assertNotNull(tab.mAutofillProvider);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_AUTOFILL_PREF_OBSERVER)
    public void testAutofillPrefObserver_disabled_doesNotRegisterObserver() {
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(true);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };

        assertNull(tab.getPrefChangeRegistrarForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_AUTOFILL_PREF_OBSERVER)
    public void testAutofillPrefObserver_frozenTab_defersRegistrarUntilWebContentsReady() {
        when(mProfile.isNativeInitialized()).thenReturn(true);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_RESTORE) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        assertNull(tab.getWebContents());

        tab.updateWindowAndroid(mWindowAndroid);
        assertNull(tab.getPrefChangeRegistrarForTesting());
        verify(mPrefs, never()).createPrefChangeRegistrar();

        tab.setWebContentsForTesting(mWebContents);
        tab.initAutofillPrefObserver();
        assertNotNull(tab.getPrefChangeRegistrarForTesting());
        verify(mPrefs).createPrefChangeRegistrar();
        verify(mPrefChangeRegistrar)
                .addObserver(eq(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE), any());
    }

    private AutofillManager setUpAutofillManagerMock(boolean isSupported) {
        TabImpl.resetAutofillProviderMetricForTesting();
        ResettersForTesting.register(TabImpl::resetAutofillProviderMetricForTesting);
        AutofillManager autofillManager = mock(AutofillManager.class);
        when(autofillManager.isAutofillSupported()).thenReturn(isSupported);
        if (isSupported) {
            when(autofillManager.getAutofillServiceComponentName())
                    .thenReturn(
                            new ComponentName(
                                    "com.google.android.gms",
                                    "com.google.android.gms.autofill.service.AutofillService"));
        }
        shadowOf((Application) ApplicationProvider.getApplicationContext())
                .setSystemService(Context.AUTOFILL_SERVICE, autofillManager);
        return autofillManager;
    }

    private TabImpl createInitializedRestoreTab(int tabId) {
        TabImpl tab =
                new TabImpl(tabId, mProfile, TabLaunchType.FROM_RESTORE) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        tab.setNativePtrForTesting(tabId);
        tab.setWebContentsForTesting(mWebContents);
        return tab;
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ANNOTATED_PAGE_CONTENTS_VIRTUAL_STRUCTURE,
        ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU
    })
    public void testAutofillProviderDisabledMetric_recordedOnceAcrossInflateAndMultipleTabs() {
        AutofillManager autofillManager = setUpAutofillManagerMock(/* isSupported= */ true);
        TabImpl tab1 = createInitializedRestoreTab(TAB1_ID);
        tab1.setContentViewDeferred(true);
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(false);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Autofill.ThirdPartyModeDisabled.Provider2",
                        AutofillProviderUMA.Provider.AWG);

        tab1.updateAutofillProviderState();
        tab1.loadIfNeeded(/* forceBackingSize= */ false);
        assertFalse(tab1.isContentViewDeferredForTesting());
        createInitializedRestoreTab(TAB2_ID).updateAutofillProviderState();

        histogramWatcher.assertExpected();
        verify(autofillManager, times(1)).isAutofillSupported();
        verify(autofillManager, times(1)).getAutofillServiceComponentName();
    }

    @Test
    public void
            testAutofillProviderDisabledMetric_autofillNotSupported_queriedOnceAndNotRecorded() {
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mPrefs.getBoolean(TabImpl.AUTOFILL_PREF_USES_VIRTUAL_STRUCTURE)).thenReturn(false);
        AutofillManager autofillManager = setUpAutofillManagerMock(/* isSupported= */ false);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Autofill.ThirdPartyModeDisabled.Provider2")
                        .build();

        createInitializedRestoreTab(TAB1_ID).updateAutofillProviderState();
        createInitializedRestoreTab(TAB2_ID).updateAutofillProviderState();

        histogramWatcher.assertExpected();
        verify(autofillManager, times(1)).isAutofillSupported();
        verify(autofillManager, never()).getAutofillServiceComponentName();
    }

    @Test
    public void testDefaultInvalidTimestamp() {
        Tab tab = new TabImpl(1, mProfile, TabLaunchType.FROM_LINK);
        assertThat(tab.getTimestampMillis(), equalTo(TabImpl.INVALID_TIMESTAMP));
    }

    @Test
    public void testUpdateThemeColor_themingAllowed() {
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.NONE);
        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        tab.addObserver(mObserver);

        tab.updateThemeColor(Color.RED);
        verify(mObserver).onDidChangeThemeColor(tab, Color.RED);

        tab.updateThemeColor(Color.RED);
        // Not called a second time.
        verify(mObserver).onDidChangeThemeColor(tab, Color.RED);
    }

    @Test
    public void testUpdateThemeColor_themingNotAllowed() {
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.NONE);
        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        tab.addObserver(mObserver);

        // Set initial theme color while theming is allowed.
        tab.updateThemeColor(Color.RED);
        verify(mObserver).onDidChangeThemeColor(tab, Color.RED);

        // Disallow theming.
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.DANGEROUS);

        tab.updateThemeColor(Color.BLUE);
        verify(mObserver).onDidChangeThemeColor(tab, TabState.UNSPECIFIED_THEME_COLOR);

        // Calling again when already unspecified should not emit.
        tab.updateThemeColor(Color.GREEN);
        verify(mObserver, times(1)).onDidChangeThemeColor(tab, TabState.UNSPECIFIED_THEME_COLOR);
    }

    @Test
    public void testDidChangeVisibleSecurityState_themingNotAllowed() {
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.NONE);
        when(mWebContents.getThemeColor()).thenReturn(Color.RED);
        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        tab.addObserver(mObserver);

        TabWebContentsObserver tabWebContentsObserver = TabWebContentsObserver.from(tab);
        tabWebContentsObserver.initWebContents(mWebContents);

        // Set initial theme color while theming is allowed.
        tab.updateThemeColor(Color.RED);
        verify(mObserver).onDidChangeThemeColor(tab, Color.RED);

        // Disallow theming and trigger security state change.
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.DANGEROUS);
        tabWebContentsObserver.getWebContentsObserverForTesting().didChangeVisibleSecurityState();

        verify(mObserver).onDidChangeThemeColor(tab, TabState.UNSPECIFIED_THEME_COLOR);

        // Triggering again should not emit another theme color change.
        tabWebContentsObserver.getWebContentsObserverForTesting().didChangeVisibleSecurityState();
        verify(mObserver, times(1)).onDidChangeThemeColor(tab, TabState.UNSPECIFIED_THEME_COLOR);
    }

    @Test
    public void testDidFirstVisuallyNonEmptyPaint_resyncsThemeColor() {
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.NONE);
        when(mWebContents.getThemeColor()).thenReturn(Color.RED);
        TabImpl tab = createThemeColorTestTab(/* isNativePage= */ false);
        TabWebContentsObserver tabWebContentsObserver = TabWebContentsObserver.from(tab);
        tabWebContentsObserver.initWebContents(mWebContents);

        // Simulate a native page clearing the tab's theme color while WebContents still holds RED.
        tab.updateThemeColor(Color.RED);
        tab.updateThemeColor(TabState.UNSPECIFIED_THEME_COLOR);
        clearInvocations(mObserver);

        tabWebContentsObserver.getWebContentsObserverForTesting().didFirstVisuallyNonEmptyPaint();
        verify(mObserver).onDidChangeThemeColor(tab, Color.RED);
    }

    @Test
    public void testDidFirstVisuallyNonEmptyPaint_skipsThemeColorOnNativePage() {
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.NONE);
        when(mWebContents.getThemeColor()).thenReturn(Color.RED);
        TabImpl tab = createThemeColorTestTab(/* isNativePage= */ true);
        TabWebContentsObserver tabWebContentsObserver = TabWebContentsObserver.from(tab);
        tabWebContentsObserver.initWebContents(mWebContents);

        tabWebContentsObserver.getWebContentsObserverForTesting().didFirstVisuallyNonEmptyPaint();
        verify(mWebContents, never()).getThemeColor();
        verify(mObserver, never()).onDidChangeThemeColor(any(), anyInt());
    }

    @Test
    public void testDestroy_SendsWillDetachUpdate() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        mTab.setNativePtrForTesting(1);
        doAnswer(
                        invocation -> {
                            mTab.clearNativePtr();
                            return null;
                        })
                .when(mNativeMock)
                .destroy(1);

        mTab.onAddedToTabModel(mTabSupplier, ignored -> false);
        mTab.destroy();

        verify(mNativeMock).sendWillDetachUpdate(1, DetachReason.DELETE);
        verify(mNativeMock).destroy(1);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.GLIC_BACKGROUND_ACTUATION})
    public void testStopOffscreenRendering_DestroyedWindow_PassesNullToWebContents() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        tab.setWebContentsForTesting(mWebContents);
        tab.setNativePtrForTesting(1);
        tab.updateWindowAndroid(mWindowAndroid);

        tab.startOffscreenRendering();
        assertTrue(tab.isOffscreenRendering());

        when(mWindowAndroid.isDestroyed()).thenReturn(true);

        clearInvocations(mWebContents, mNativeMock);
        tab.stopOffscreenRendering();
        assertFalse(tab.isOffscreenRendering());
        verify(mWebContents).setTopLevelNativeWindow(null);
        verify(mNativeMock).updateColorProviderSource(1);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.GLIC_BACKGROUND_ACTUATION})
    public void testStopOffscreenRendering_ValidWindow_PassesWindowToWebContents() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        tab.setWebContentsForTesting(mWebContents);
        tab.setNativePtrForTesting(1);
        tab.updateWindowAndroid(mWindowAndroid);

        tab.startOffscreenRendering();
        assertTrue(tab.isOffscreenRendering());

        when(mWindowAndroid.isDestroyed()).thenReturn(false);

        clearInvocations(mWebContents, mNativeMock);
        tab.stopOffscreenRendering();
        assertFalse(tab.isOffscreenRendering());
        verify(mWebContents).setTopLevelNativeWindow(mWindowAndroid);
        verify(mNativeMock).updateColorProviderSource(1);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({ChromeFeatureList.ANDROID_SETTINGS_URL, ChromeFeatureList.SETTINGS_IN_TAB})
    public void testOnUpdateUrl_IncognitoProfile_Settings_CallsStartSettings() {
        assertTrue(SettingsInTab.shouldOpenSettingsInTab());
        SettingsNavigation mockSettingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(mockSettingsNavigation);
        when(mProfile.isOffTheRecord()).thenReturn(true);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public void goBack() {}
                };
        tab.updateWindowAndroid(mWindowAndroid);

        GURL settingsUrl = new GURL("chrome://settings");
        handleDidFinishNavigation(tab, settingsUrl);

        verify(mockSettingsNavigation).startSettings(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({ChromeFeatureList.ANDROID_SETTINGS_URL, ChromeFeatureList.SETTINGS_IN_TAB})
    public void testOnUpdateUrl_RegularProfile_Settings_DoesNotCallStartSettings() {
        assertTrue(SettingsInTab.shouldOpenSettingsInTab());
        SettingsNavigation mockSettingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(mockSettingsNavigation);
        when(mProfile.isOffTheRecord()).thenReturn(false);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        tab.updateWindowAndroid(mWindowAndroid);

        GURL settingsUrl = new GURL("chrome://settings");
        handleDidFinishNavigation(tab, settingsUrl);

        verify(mockSettingsNavigation, never()).startSettings(any());
    }

    @Test
    @Config(qualifiers = "sw320dp")
    @EnableFeatures({ChromeFeatureList.ANDROID_SETTINGS_URL, ChromeFeatureList.SETTINGS_IN_TAB})
    public void testOnUpdateUrl_RegularProfile_SettingsOnPhone_DoesNotCallStartSettings() {
        assertFalse(SettingsInTab.shouldOpenSettingsInTab());
        assertTrue(SettingsInTab.isFeatureEnabled());
        SettingsNavigation mockSettingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(mockSettingsNavigation);
        when(mProfile.isOffTheRecord()).thenReturn(false);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }
                };
        tab.updateWindowAndroid(mWindowAndroid);

        GURL settingsUrl = new GURL("chrome://settings");
        handleDidFinishNavigation(tab, settingsUrl);

        verify(mockSettingsNavigation, never()).startSettings(any());
    }

    @Test
    @Config(qualifiers = "sw320dp")
    @EnableFeatures({ChromeFeatureList.ANDROID_SETTINGS_URL, ChromeFeatureList.SETTINGS_IN_TAB})
    public void testOnUpdateUrl_IncognitoProfile_SettingsOnPhone_CallsStartSettings() {
        assertFalse(SettingsInTab.shouldOpenSettingsInTab());
        assertTrue(SettingsInTab.isFeatureEnabled());
        SettingsNavigation mockSettingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(mockSettingsNavigation);
        when(mProfile.isOffTheRecord()).thenReturn(true);

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public void goBack() {}
                };
        tab.updateWindowAndroid(mWindowAndroid);

        GURL settingsUrl = new GURL("chrome://settings");
        handleDidFinishNavigation(tab, settingsUrl);

        verify(mockSettingsNavigation).startSettings(any());
    }

    @Test
    public void testShow_unfreezesFrozenNativePageWhenAlreadyShown() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);

        NativePage frozenNativePage = mock(NativePage.class);
        when(frozenNativePage.isFrozen()).thenReturn(true);
        when(frozenNativePage.getUrl()).thenReturn("chrome://history");

        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public boolean isHidden() {
                        return false;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getNativePageControllerForTesting().showNativePage(frozenNativePage);

        NativePage liveNativePage = mock(NativePage.class);
        when(liveNativePage.getView()).thenReturn(new View(mActivity));
        when(mDelegateFactory.createNativePage(
                        eq("chrome://history"),
                        /* candidatePage= */ isNull(),
                        eq(mTab),
                        /* pdfInfo= */ isNull()))
                .thenReturn(liveNativePage);

        assertFalse(mTab.isHidden());
        assertTrue(mTab.getNativePage().isFrozen());

        // Calling show() on an already-shown tab should unfreeze the frozen native page.
        mTab.show(TabSelectionType.FROM_USER);

        verify(mDelegateFactory)
                .createNativePage(
                        eq("chrome://history"),
                        /* candidatePage= */ isNull(),
                        eq(mTab),
                        /* pdfInfo= */ isNull());
        assertEquals(liveNativePage, mTab.getNativePage());
        assertFalse(mTab.getNativePage().isFrozen());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testShow_doesNotReuseFrozenPdfNativePage_whenPdfReuseFragmentEnabled() {
        TabImplJni.setInstanceForTesting(mNativeMock);
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);

        String pdfUrl = "file:///data/user/0/com.android.chrome/files/Download/test.pdf";
        NativePage frozenPdfNativePage = mock(NativePage.class);
        when(frozenPdfNativePage.isFrozen()).thenReturn(true);
        when(frozenPdfNativePage.isPdf()).thenReturn(true);
        when(frozenPdfNativePage.getUrl()).thenReturn(pdfUrl);
        when(frozenPdfNativePage.getTitle()).thenReturn("test.pdf");
        when(frozenPdfNativePage.getCanonicalFilepath()).thenReturn(pdfUrl);
        when(frozenPdfNativePage.isDownloadSafe()).thenReturn(true);

        mTab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public boolean isHidden() {
                        return false;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getNativePageControllerForTesting().showNativePage(frozenPdfNativePage);

        NativePage livePdfNativePage = mock(NativePage.class);
        when(livePdfNativePage.getView()).thenReturn(new View(mActivity));
        when(livePdfNativePage.isPdf()).thenReturn(true);
        when(mDelegateFactory.createNativePage(eq(pdfUrl), any(), eq(mTab), any()))
                .thenReturn(livePdfNativePage);

        assertTrue(mTab.getNativePage().isFrozen());

        // Unfreezing a frozen PDF page must never offer the frozen page itself as the reuse
        // candidate; otherwise the factory reuses it on URL match and the tab stays frozen with a
        // null view (crbug.com/568278676).
        mTab.show(TabSelectionType.FROM_USER);

        verify(mDelegateFactory)
                .createNativePage(
                        eq(pdfUrl),
                        /* candidatePage= */ isNull(),
                        eq(mTab),
                        /* pdfInfo= */ notNull());
        assertEquals(livePdfNativePage, mTab.getNativePage());
        assertFalse(mTab.getNativePage().isFrozen());
    }

    @Test
    public void testShow_attachesSwipeRefreshHandler() {
        setUpTabWithWebContents();

        assertTrue(mTab.isHidden());
        assertNull(SwipeRefreshHandler.get(mTab));

        mTab.show(TabSelectionType.FROM_USER);

        SwipeRefreshHandler swipeRefreshHandler = SwipeRefreshHandler.get(mTab);
        assertNotNull(swipeRefreshHandler);
        verify(mWebContents).setOverscrollRefreshHandler(swipeRefreshHandler);

        mTab.hide(TabHidingType.CHANGED_TABS);
        assertTrue(mTab.isHidden());

        mTab.show(TabSelectionType.FROM_USER);
        assertSame(swipeRefreshHandler, SwipeRefreshHandler.get(mTab));
        verify(mWebContents).setOverscrollRefreshHandler(swipeRefreshHandler);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SKIP_DUPLICATE_ON_URL_UPDATED)
    @DisableFeatures(ChromeFeatureList.ANDROID_SETTINGS_URL)
    public void testDidFinishNavigationInPrimaryMainFrame_DoesNotFireRedundantOnUrlUpdated() {
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);
        TabWebContentsObserver.from(mTab).initWebContents(mWebContents);

        NavigationHandle navigation = mock(NavigationHandle.class);
        when(navigation.hasCommitted()).thenReturn(true);
        when(navigation.getUrl()).thenReturn(new GURL("https://example.com"));
        when(navigation.isInPrimaryMainFrame()).thenReturn(true);
        when(navigation.isSameDocument()).thenReturn(false);

        TabWebContentsObserver.from(mTab)
                .getWebContentsObserverForTesting()
                .didFinishNavigationInPrimaryMainFrame(navigation);

        verify(mObserver, never()).onUrlUpdated(mTab);
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ANDROID_SETTINGS_URL,
        ChromeFeatureList.SKIP_DUPLICATE_ON_URL_UPDATED
    })
    public void testDidFinishNavigationInPrimaryMainFrame_FiresOnUrlUpdatedWhenFlagDisabled() {
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);
        TabWebContentsObserver.from(mTab).initWebContents(mWebContents);

        NavigationHandle navigation = mock(NavigationHandle.class);
        when(navigation.hasCommitted()).thenReturn(true);
        when(navigation.getUrl()).thenReturn(new GURL("https://example.com"));
        when(navigation.isInPrimaryMainFrame()).thenReturn(true);
        when(navigation.isSameDocument()).thenReturn(false);

        TabWebContentsObserver.from(mTab)
                .getWebContentsObserverForTesting()
                .didFinishNavigationInPrimaryMainFrame(navigation);

        verify(mObserver).onUrlUpdated(mTab);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_SETTINGS_URL)
    public void testDidFinishNavigationInPrimaryMainFrame_NotifiesSSLStateWhenThemingChanges() {
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);
        TabWebContentsObserver tabWebContentsObserver = TabWebContentsObserver.from(mTab);
        tabWebContentsObserver.initWebContents(mWebContents);

        // No notification when leaving an error page does not change isThemingAllowed().
        mTab.setIsShowingErrorPage(true);
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.NONE);
        NavigationHandle normalNavigation = mock(NavigationHandle.class);
        when(normalNavigation.hasCommitted()).thenReturn(true);
        when(normalNavigation.getUrl()).thenReturn(new GURL("https://example.com"));
        when(normalNavigation.isErrorPage()).thenReturn(false);

        tabWebContentsObserver
                .getWebContentsObserverForTesting()
                .didFinishNavigationInPrimaryMainFrame(normalNavigation);
        verify(mObserver, never()).onSSLStateUpdated(mTab);

        // Leaving an error page notifies observers after updating the flag when theming changes.
        mTab.setIsShowingErrorPage(true);
        when(mSecurityStateModelNatives.getSecurityLevelForWebContents(mWebContents))
                .thenReturn(ConnectionSecurityLevel.DANGEROUS);
        doAnswer(
                        invocation -> {
                            assertFalse(mTab.isShowingErrorPage());
                            assertFalse(mTab.isThemingAllowed());
                            return null;
                        })
                .when(mObserver)
                .onSSLStateUpdated(mTab);

        tabWebContentsObserver
                .getWebContentsObserverForTesting()
                .didFinishNavigationInPrimaryMainFrame(normalNavigation);
        verify(mObserver, times(1)).onSSLStateUpdated(mTab);

        // Entering an error page notifies observers once theming becomes allowed again.
        clearInvocations(mObserver);
        doAnswer(
                        invocation -> {
                            assertTrue(mTab.isShowingErrorPage());
                            assertTrue(mTab.isThemingAllowed());
                            return null;
                        })
                .when(mObserver)
                .onSSLStateUpdated(mTab);
        NavigationHandle errorNavigation = mock(NavigationHandle.class);
        when(errorNavigation.hasCommitted()).thenReturn(true);
        when(errorNavigation.getUrl()).thenReturn(new GURL("https://example.com"));
        when(errorNavigation.isErrorPage()).thenReturn(true);

        tabWebContentsObserver
                .getWebContentsObserverForTesting()
                .didFinishNavigationInPrimaryMainFrame(errorNavigation);
        verify(mObserver, times(1)).onSSLStateUpdated(mTab);
    }

    private void handleDidFinishNavigation(TabImpl tab, GURL url) {
        handleDidFinishNavigation(
                tab, url, /* isRendererInitiated= */ false, /* initiatorOrigin= */ null);
    }

    private void handleDidFinishNavigation(
            TabImpl tab, GURL url, boolean isRendererInitiated, @Nullable Origin initiatorOrigin) {
        tab.handleDidFinishNavigation(
                url,
                /* transitionType= */ 0,
                /* isPdf= */ false,
                isRendererInitiated,
                initiatorOrigin);
    }

    @Test
    public void testLoadUrl_BeforeUnloadCallback_Cancelled() {
        mTab.setNativePtrForTesting(1);
        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        LoadUrlParams params = spy(new LoadUrlParams("https://www.google.com"));
        AdditionalNavigationParams additionalParams = mock(AdditionalNavigationParams.class);
        params.setAdditionalNavigationParams(additionalParams);
        mTab.loadUrl(params);

        verify(mObserver, never()).onLoadUrl(any(), any(), any());
        verify(additionalParams).destroy();

        mTab.loadUrl(new LoadUrlParams("https://www.example.com"));
        verify(params, times(1)).destroyAdditionalNavigationParams();
    }

    @Test
    public void testLoadUrl_BeforeUnloadCallback_DestroyedWhilePending() {
        BeforeUnloadCallback callback = (onProceed, onCancel) -> true;
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        LoadUrlParams params = new LoadUrlParams("https://www.google.com");
        AdditionalNavigationParams additionalParams = mock(AdditionalNavigationParams.class);
        params.setAdditionalNavigationParams(additionalParams);
        mTab.loadUrl(params);
        verify(additionalParams, never()).destroy();

        mTab.destroy();
        verify(additionalParams).destroy();
    }

    @Test
    public void testLoadUrl_NullWebContents_DestroysAdditionalNavigationParams() {
        mTab.setNativePtrForTesting(1);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        LoadUrlParams params = new LoadUrlParams("https://www.google.com");
        AdditionalNavigationParams additionalParams = mock(AdditionalNavigationParams.class);
        params.setAdditionalNavigationParams(additionalParams);

        mTab.loadUrl(params);

        verify(additionalParams).destroy();
    }

    @Test
    public void testDestroy_DestroysPendingLoadAdditionalNavigationParams() {
        mTab.setWebContentsForTesting(mWebContents);
        LoadUrlParams params = new LoadUrlParams("https://www.google.com");
        AdditionalNavigationParams additionalParams = mock(AdditionalNavigationParams.class);
        params.setAdditionalNavigationParams(additionalParams);
        mTab.discardAndAppendPendingNavigation(params, /* title= */ null);
        mTab.setWebContentsForTesting(null);
        verify(additionalParams, never()).destroy();

        mTab.destroy();
        verify(additionalParams).destroy();
    }

    @Test
    public void testLoadUrl_BeforeUnloadCallback_Proceeded() {
        mTab.setNativePtrForTesting(1);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        LoadUrlParams params = new LoadUrlParams("https://www.google.com");
        mTab.loadUrl(params);

        verify(mNavigationController).loadUrl(any());
        verify(mObserver).onLoadUrl(eq(mTab), eq(params), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_HISTORY)
    public void testLoadUrl_MaybeInterceptLoadUrl_BlocksBeforeBeforeUnloadAndNavigation() {
        mTab.setNativePtrForTesting(1);
        DeviceInfo.setIsDesktopForTesting(true);
        when(mProfile.isOffTheRecord()).thenReturn(true);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mDelegateFactory.isTabInBrowser()).thenReturn(true);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, mBeforeUnloadCallback);

        LoadUrlResult result = mTab.loadUrl(new LoadUrlParams("chrome://history/"));

        assertEquals(TabLoadStatus.PAGE_LOAD_FAILED, result.tabLoadStatus);
        assertNull(result.navigationHandle);
        verify(mBeforeUnloadCallback, never()).handleBeforeUnload(any(), any());
        verify(mNavigationController, never()).loadUrl(any());
        verify(mObserver, never()).onLoadUrl(any(), any(), any());
    }

    @Test
    public void testGoBack_BeforeUnloadCallback_Cancelled() {
        when(mNavigationController.canGoBack()).thenReturn(true);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);

        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        mTab.goBack();
        verify(mNavigationController, never()).goBack();
    }

    @Test
    public void testGoBack_BeforeUnloadCallback_Proceeded() {
        when(mNavigationController.canGoBack()).thenReturn(true);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);

        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        mTab.goBack();
        verify(mNavigationController).goBack();
    }

    @Test
    public void testGoBack_CannotGoBack_BeforeUnloadNotTriggered() {
        when(mNavigationController.canGoBack()).thenReturn(false);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);

        BeforeUnloadCallback callback = mock(BeforeUnloadCallback.class);
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        mTab.goBack();
        verify(callback, never()).handleBeforeUnload(any(), any());
        verify(mNavigationController, never()).goBack();
    }

    @Test
    public void testGoForward_BeforeUnloadCallback_Cancelled() {
        when(mNavigationController.canGoForward()).thenReturn(true);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);

        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        mTab.goForward();
        verify(mNavigationController, never()).goForward();
    }

    @Test
    public void testGoForward_BeforeUnloadCallback_Proceeded() {
        when(mNavigationController.canGoForward()).thenReturn(true);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);

        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        mTab.goForward();
        verify(mNavigationController).goForward();
    }

    @Test
    public void testGoForward_CannotGoForward_BeforeUnloadNotTriggered() {
        when(mNavigationController.canGoForward()).thenReturn(false);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        mTab.setWebContentsForTesting(mWebContents);

        BeforeUnloadCallback callback = mock(BeforeUnloadCallback.class);
        mTab.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);

        mTab.goForward();
        verify(callback, never()).handleBeforeUnload(any(), any());
        verify(mNavigationController, never()).goForward();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_HANDLE_PDF_IN_IFRAME)
    public void testHandleDidFinishNavigation_PdfBlobUrl_RedownloadTriggered() {
        mTab.setNativePtrForTesting(1);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        String blobUrl = "blob:https://example.com/some-uuid";
        String encodedUrl = PdfUtils.encodePdfPageUrl(blobUrl);
        handleDidFinishNavigation(mTab, new GURL(encodedUrl));

        verify(mNavigationController).loadUrl(argThat(params -> blobUrl.equals(params.getUrl())));
    }

    @Test
    public void testHandleDidFinishNavigation_PdfViewerPath_RedownloadTriggered() {
        mTab.setNativePtrForTesting(1);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        String httpUrl = "https://example.com/test.pdf";
        String encodedUrl =
                PdfUtils.encodePdfPageUrl(httpUrl)
                        .replace("chrome-native://pdf/link", "chrome-native://pdf/pdf-viewer/link");
        handleDidFinishNavigation(mTab, new GURL(encodedUrl));

        verify(mNavigationController).loadUrl(argThat(params -> httpUrl.equals(params.getUrl())));
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ANDROID_HANDLE_PDF_IN_IFRAME,
        ChromeFeatureList.ANDROID_SETTINGS_URL
    })
    public void testHandleDidFinishNavigation_PdfBlobUrl_FeatureDisabled_NoRedownload() {
        mTab.setNativePtrForTesting(1);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        String blobUrl = "blob:https://example.com/some-uuid";
        String encodedUrl = PdfUtils.encodePdfPageUrl(blobUrl);
        handleDidFinishNavigation(mTab, new GURL(encodedUrl));

        verify(mNavigationController, never()).loadUrl(any());
    }

    private void setUpTabWithWebContents() {
        mTab.setNativePtrForTesting(1);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);
    }

    /**
     * The re-download must reuse the initiator recorded on the pdf entry. Dropping it would send
     * the request with no initiator, which net::cookie_util::ComputeSameSiteContext() treats as
     * same-site, handing the target site's SameSite=Strict cookies to a cross-site initiator. See
     * crbug.com/500173014.
     */
    @Test
    public void testHandleDidFinishNavigation_PdfRedownload_PreservesInitiatorOrigin() {
        setUpTabWithWebContents();

        String httpUrl = "https://example.com/test.pdf";
        String encodedUrl = PdfUtils.encodePdfPageUrl(httpUrl);
        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);

        handleDidFinishNavigation(
                mTab, new GURL(encodedUrl), /* isRendererInitiated= */ true, initiatorOrigin);

        verify(mNavigationController)
                .loadUrl(
                        argThat(
                                params ->
                                        httpUrl.equals(params.getUrl())
                                                && params.getIsRendererInitiated()
                                                && initiatorOrigin.equals(
                                                        params.getInitiatorOrigin())));
    }

    /**
     * A browser-initiated traversal legitimately has no initiator, e.g. a PDF opened from the
     * omnibox, a bookmark or an external intent. The re-download must stay browser-initiated with a
     * null initiator so that the site's cookies are still sent; substituting an opaque origin here
     * would strip SameSite=Strict cookies and break authenticated PDFs.
     */
    @Test
    public void testHandleDidFinishNavigation_PdfRedownload_BrowserInitiatedKeepsNullInitiator() {
        setUpTabWithWebContents();

        String httpUrl = "https://example.com/test.pdf";
        String encodedUrl = PdfUtils.encodePdfPageUrl(httpUrl);

        handleDidFinishNavigation(
                mTab,
                new GURL(encodedUrl),
                /* isRendererInitiated= */ false,
                /* initiatorOrigin= */ null);

        verify(mNavigationController)
                .loadUrl(
                        argThat(
                                params ->
                                        httpUrl.equals(params.getUrl())
                                                && !params.getIsRendererInitiated()
                                                && params.getInitiatorOrigin() == null));
    }

    private void showMockNativePage(String url, String title, boolean isPdf, boolean isFrozen) {
        doReturn(isPdf).when(mNativePage).isPdf();
        doReturn(isFrozen).when(mNativePage).isFrozen();
        doReturn(url).when(mNativePage).getUrl();
        doReturn(title).when(mNativePage).getTitle();
        if (!isFrozen) {
            doReturn(new View(mActivity)).when(mNativePage).getView();
        }
        mTab.getNativePageControllerForTesting().showNativePage(mNativePage);
    }

    @Test
    public void testHandleDidFinishNavigation_PdfRedownload_DismissesMismatchedPdfNativePage() {
        setUpTabWithWebContents();

        String previousPdfUrl = "https://other.example/first.pdf";
        String previousEncodedUrl = PdfUtils.encodePdfPageUrl(previousPdfUrl);
        showMockNativePage(
                previousEncodedUrl, "first.pdf", /* isPdf= */ true, /* isFrozen= */ false);
        clearInvocations(mObserver);

        String targetPdfUrl = "https://target.example/second.pdf";
        String targetEncodedUrl = PdfUtils.encodePdfPageUrl(targetPdfUrl);
        handleDidFinishNavigation(mTab, new GURL(targetEncodedUrl));

        assertNull(mTab.getNativePage());
        InOrder inOrder = inOrder(mObserver, mNativePage, mNavigationController);
        inOrder.verify(mObserver).onContentChanged(mTab);
        inOrder.verify(mNativePage).destroy();
        inOrder.verify(mNavigationController)
                .loadUrl(argThat(params -> targetPdfUrl.equals(params.getUrl())));
    }

    @Test
    public void testHandleDidFinishNavigation_PdfRedownload_DismissesNonPdfNativePage() {
        setUpTabWithWebContents();

        showMockNativePage(
                "chrome-native://newtab/", "New tab", /* isPdf= */ false, /* isFrozen= */ false);

        String targetPdfUrl = "https://target.example/second.pdf";
        String targetEncodedUrl = PdfUtils.encodePdfPageUrl(targetPdfUrl);
        handleDidFinishNavigation(mTab, new GURL(targetEncodedUrl));

        assertNull(mTab.getNativePage());
        verify(mNativePage).destroy();
        verify(mNavigationController)
                .loadUrl(argThat(params -> targetPdfUrl.equals(params.getUrl())));
    }

    @Test
    public void testHandleDidFinishNavigation_PdfRedownload_DismissesMatchingLivePdfNativePage() {
        setUpTabWithWebContents();

        String pdfUrl = "https://example.com/test.pdf";
        String encodedUrl = PdfUtils.encodePdfPageUrl(pdfUrl);
        showMockNativePage(encodedUrl, "test.pdf", /* isPdf= */ true, /* isFrozen= */ false);

        handleDidFinishNavigation(mTab, new GURL(encodedUrl));

        assertNull(mTab.getNativePage());
        verify(mNativePage).destroy();
        verify(mNavigationController).loadUrl(argThat(params -> pdfUrl.equals(params.getUrl())));
    }

    @Test
    public void testHandleDidFinishNavigation_PdfRedownload_DismissesFrozenMatchingPdfNativePage() {
        setUpTabWithWebContents();

        String pdfUrl = "https://example.com/test.pdf";
        String encodedUrl = PdfUtils.encodePdfPageUrl(pdfUrl);
        showMockNativePage(encodedUrl, "test.pdf", /* isPdf= */ true, /* isFrozen= */ true);

        handleDidFinishNavigation(mTab, new GURL(encodedUrl));

        assertNull(mTab.getNativePage());
        verify(mNativePage).destroy();
        verify(mNavigationController).loadUrl(argThat(params -> pdfUrl.equals(params.getUrl())));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testLoadUrl_SetsIsPdfWhenNativePageCommitPending() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        setUpTabWithWebContents();
        doReturn(mNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), eq(mTab), any());
        doReturn(new View(mActivity)).when(mNativePage).getView();

        // First loadUrl shows a native page and sets mIsNativePageCommitPending = true.
        LoadUrlParams firstParams = new LoadUrlParams("chrome-native://newtab/");
        mTab.loadUrl(firstParams);
        verify(mDelegateFactory)
                .createNativePage(eq("chrome-native://newtab/"), any(), eq(mTab), any());

        // Second loadUrl for a downloaded PDF arrives before the first navigation commits.
        String pdfUrl = PdfUtils.encodePdfPageUrl("content://media/external/downloads/100");
        LoadUrlParams secondParams = new LoadUrlParams(pdfUrl);
        assertFalse(secondParams.getIsPdf());

        mTab.loadUrl(secondParams);

        assertTrue(secondParams.getIsPdf());
        verify(mNavigationController)
                .loadUrl(argThat(params -> pdfUrl.equals(params.getUrl()) && params.getIsPdf()));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testLoadUrl_PdfPassesInitiatorOriginInPdfInfo() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        setUpTabWithWebContents();
        doReturn(mNativePage)
                .when(mDelegateFactory)
                .createNativePage(any(String.class), any(), eq(mTab), any());
        doReturn(new View(mActivity)).when(mNativePage).getView();

        String pdfUrl = PdfUtils.encodePdfPageUrl("https://example.com/test.pdf");
        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);
        LoadUrlParams params = new LoadUrlParams(pdfUrl);
        params.setIsPdf(true);
        params.setInitiatorOrigin(initiatorOrigin);

        mTab.loadUrl(params);

        verify(mDelegateFactory)
                .createNativePage(
                        eq(pdfUrl),
                        any(),
                        eq(mTab),
                        argThat(
                                pdfInfo ->
                                        pdfInfo != null
                                                && initiatorOrigin.equals(
                                                        pdfInfo.initiatorOrigin)));
    }

    @Test
    public void testUnfreezeContents_RestoreFailed_SetsRendererInitiatedAndOpaqueOrigin() {
        WebContentsFactory.setWebContentsForTesting(mWebContents);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        String fallbackUrl = "https://example.com/";
        WebContentsState mockState = mock(WebContentsState.class);
        when(mockState.restoreWebContents(any(), anyBoolean(), anyBoolean())).thenReturn(null);
        when(mockState.getVirtualUrlFromState()).thenReturn(fallbackUrl);
        when(mockState.getDisplayTitleFromState()).thenReturn("");
        TabState tabState = new TabState();
        tabState.contentsState = mockState;

        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_RESTORE) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    void initWebContents(WebContents webContents) {
                        setWebContentsForTesting(webContents);
                    }
                };
        tab.setNativePtrForTesting(1);
        tab.updateAttachment(mWindowAndroid, mDelegateFactory);
        tab.restoreFieldsFromState(tabState);
        tab.addObserver(mObserver);

        tab.loadIfNeeded(/* forceBackingSize= */ false);

        verify(mObserver).onRestoreFailed(tab);
        assertNull(tab.getWebContentsState());
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNavigationController).loadUrl(paramsCaptor.capture());
        LoadUrlParams params = paramsCaptor.getValue();
        assertEquals(fallbackUrl, params.getUrl());
        assertEquals(PageTransition.GENERATED, params.getTransitionType());
        assertTrue(params.getIsRendererInitiated());
        assertNotNull(params.getInitiatorOrigin());
        assertTrue(params.getInitiatorOrigin().isOpaque());
    }

    @Test
    public void testRestoreFieldsFromState_NullDisplayTitleDefaultsToEmpty() {
        WebContentsState mockState = mock(WebContentsState.class);
        when(mockState.getDisplayTitleFromState()).thenReturn(null);
        TabState tabState = new TabState();
        tabState.contentsState = mockState;

        mTab.restoreFieldsFromState(tabState);

        assertTrue(mTab.isFrozen());
        assertEquals("", mTab.getTitle());
    }

    @Test
    public void testInitialize_RestoredOpenerAppId() {
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        RevenueStats.setInstanceForTesting(mock(RevenueStats.class));

        TabObserver observer = mock(TabObserver.class);
        TabState tabStateEmpty = new TabState();
        tabStateEmpty.contentsState = mock(WebContentsState.class);
        tabStateEmpty.openerAppId = "";

        TabImpl tabWithEmptyAppId = new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_RESTORE);
        tabWithEmptyAppId.updateWindowAndroid(null);
        tabWithEmptyAppId.setNativePtrForTesting(1);
        tabWithEmptyAppId.addObserver(observer);
        tabWithEmptyAppId.initialize(
                /* parent= */ null,
                /* creationState= */ TabCreationState.FROZEN_ON_RESTORE,
                /* loadUrlParams= */ null,
                /* pendingTitle= */ null,
                /* webContents= */ null,
                mDelegateFactory,
                /* initiallyHidden= */ true,
                tabStateEmpty,
                /* initializeRenderer= */ false,
                /* isPinned= */ false);

        assertNull(tabWithEmptyAppId.getUserDataHost().getUserData(TabAssociatedApp.class));
        assertNull(TabAssociatedApp.getAppId(tabWithEmptyAppId));
        verify(observer).onInitialized(tabWithEmptyAppId);

        TabState tabStateWithAppId = new TabState();
        tabStateWithAppId.contentsState = mock(WebContentsState.class);
        tabStateWithAppId.openerAppId = "com.example.app";

        TabImpl tabWithAppId = new TabImpl(TAB2_ID, mProfile, TabLaunchType.FROM_RESTORE);
        tabWithAppId.updateWindowAndroid(null);
        tabWithAppId.setNativePtrForTesting(2);
        tabWithAppId.initialize(
                /* parent= */ null,
                /* creationState= */ TabCreationState.FROZEN_ON_RESTORE,
                /* loadUrlParams= */ null,
                /* pendingTitle= */ null,
                /* webContents= */ null,
                mDelegateFactory,
                /* initiallyHidden= */ true,
                tabStateWithAppId,
                /* initializeRenderer= */ false,
                /* isPinned= */ false);

        assertNotNull(tabWithAppId.getUserDataHost().getUserData(TabAssociatedApp.class));
        assertEquals("com.example.app", TabAssociatedApp.getAppId(tabWithAppId));
    }

    @Test
    public void testSadTabRemovedOnPageLoadAfterReparenting() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        doReturn(mTabWebContentsDelegateAndroid)
                .when(mDelegateFactory)
                .createWebContentsDelegate(any(Tab.class));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.setNativePtrForTesting(1);
        mTab.setWebContentsForTesting(mWebContents);
        mTab.updateAttachment(mWindowAndroid, mDelegateFactory);

        Context themedContext =
                new ContextThemeWrapper(mActivity, R.style.Theme_BrowserUI_DayNight);
        SadTab.from(mTab).show(themedContext, () -> {}, () -> {});
        assertTrue(SadTab.isShowing(mTab));

        // Detach from the first window, as ReparentingTask#detach() does.
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(null);
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);

        // Attach to a new window.
        WindowAndroid newWindow = mock(WindowAndroid.class);
        Activity newActivity = Robolectric.buildActivity(Activity.class).get();
        doReturn(new WeakReference<>(newActivity)).when(newWindow).getActivity();
        doReturn(new WeakReference<>(newActivity)).when(newWindow).getContext();
        doReturn(ObservableSuppliers.alwaysFalse()).when(newWindow).getOcclusionSupplier();
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(newWindow);
        mTab.updateAttachment(newWindow, mDelegateFactory);

        GURL url = new GURL("https://example.com/");
        mTab.didStartPageLoad(url);
        mTab.didFinishPageLoad(url);

        assertFalse(SadTab.isShowing(mTab));
    }

    @Test
    public void testRedirectHandlerTabHelperLazyInitOnInitialAboutNavigation() {
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        TabBrowserControlsConstraintsHelperJni.setInstanceForTesting(
                mock(TabBrowserControlsConstraintsHelper.Natives.class));
        mTab.updateWindowAndroid(null);
        TabHelpers.initTabHelpers(mTab, null);

        mTab.setWebContentsForTesting(mWebContents);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);

        // (a) Handler starts null and stays null on non-about: or lastCommittedEntryIndex > 0
        // navigations.
        assertNull(RedirectHandlerTabHelper.getHandlerFor(mTab));

        NavigationHandle httpNav = mock(NavigationHandle.class);
        when(httpNav.getUrl()).thenReturn(new GURL("https://example.com"));
        when(httpNav.isRendererInitiated()).thenReturn(true);
        when(httpNav.isRedirect()).thenReturn(false);
        when(mNavigationController.getLastCommittedEntryIndex()).thenReturn(0);

        for (TabObserver observer : mTab.mObservers) {
            observer.onDidFinishNavigationInPrimaryMainFrame(mTab, httpNav);
        }
        assertNull(RedirectHandlerTabHelper.getHandlerFor(mTab));

        NavigationHandle lateAboutNav = mock(NavigationHandle.class);
        when(lateAboutNav.getUrl()).thenReturn(new GURL("about:blank"));
        when(lateAboutNav.isRendererInitiated()).thenReturn(true);
        when(lateAboutNav.isRedirect()).thenReturn(false);
        when(mNavigationController.getLastCommittedEntryIndex()).thenReturn(1);

        for (TabObserver observer : mTab.mObservers) {
            observer.onDidFinishNavigationInPrimaryMainFrame(mTab, lateAboutNav);
        }
        assertNull(RedirectHandlerTabHelper.getHandlerFor(mTab));

        // (b) Initial renderer-initiated non-redirect about:blank with lastCommittedEntryIndex == 0
        // lazily creates the handler.
        NavigationHandle initialAboutNav = mock(NavigationHandle.class);
        when(initialAboutNav.getUrl()).thenReturn(new GURL("about:blank"));
        when(initialAboutNav.isRendererInitiated()).thenReturn(true);
        when(initialAboutNav.isRedirect()).thenReturn(false);
        when(initialAboutNav.pageTransition()).thenReturn(PageTransition.LINK);
        when(initialAboutNav.hasUserGesture()).thenReturn(false);
        when(mNavigationController.getLastCommittedEntryIndex()).thenReturn(0);

        for (TabObserver observer : mTab.mObservers) {
            observer.onDidFinishNavigationInPrimaryMainFrame(mTab, initialAboutNav);
        }
        RedirectHandler handler = RedirectHandlerTabHelper.getHandlerFor(mTab);
        assertNotNull(handler);
        assertTrue(handler.isOnNavigation());
        RedirectHandler.InitialNavigationState initialNavState =
                handler.getInitialNavigationState();
        assertNotNull(initialNavState);
        assertTrue(initialNavState.isRendererInitiated);
        assertFalse(initialNavState.hasUserGesture);
    }

    @Test
    public void testRedirectHandlerTabHelperUpdateIntentInTab() {
        RedirectHandlerTabHelper.updateIntentInTab(
                mTab, /* intent= */ null, /* isCustomTab= */ false);
        assertNull(RedirectHandlerTabHelper.getHandlerFor(mTab));

        RedirectHandlerTabHelper.updateIntentInTab(
                mTab, new Intent(Intent.ACTION_MAIN), /* isCustomTab= */ false);
        assertNull(RedirectHandlerTabHelper.getHandlerFor(mTab));

        Intent viewIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        viewIntent.putExtra(IntentHandler.EXTRA_STARTED_TABBED_CHROME_TASK, true);
        RedirectHandlerTabHelper.updateIntentInTab(mTab, viewIntent, /* isCustomTab= */ false);

        RedirectHandler handler = RedirectHandlerTabHelper.getHandlerFor(mTab);
        assertNotNull(handler);
        assertTrue(handler.wasTaskStartedByExternalIntent());

        RedirectHandlerTabHelper.updateIntentInTab(
                mTab, /* intent= */ null, /* isCustomTab= */ false);
        assertFalse(handler.wasTaskStartedByExternalIntent());
    }

    @Test
    public void testReattachAfterDetachWithNullDelegateFactoryNotifiesObservers() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        setUpTabWithWebContents();
        assertFalse(mTab.isDetachedFromActivity());
        clearInvocations(mObserver);

        // Detach (as ReparentingTask#detach() does).
        clearInvocations(mNativeMock);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(null);
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(mTab.isDetachedFromActivity());
        verify(mObserver).onActivityAttachmentChanged(mTab, /* window= */ null);
        verify(mNativeMock).updateColorProviderSource(1);

        // Re-attach to the same window with a null TabDelegateFactory (as
        // ReparentingTask#finishAsNoOp() does when starting the new activity fails).
        clearInvocations(mNativeMock);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        mTab.updateAttachment(mWindowAndroid, /* tabDelegateFactory= */ null);
        assertFalse(mTab.isDetachedFromActivity());
        verify(mObserver).onActivityAttachmentChanged(mTab, mWindowAndroid);
        verify(mNativeMock).updateColorProviderSource(1);
    }

    @Test
    public void testAttachWithNullDelegateFactoryWithoutRegainingActivityDoesNotNotify() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        setUpTabWithWebContents();
        clearInvocations(mObserver);

        // A window-only swap on an attached tab.
        mTab.updateAttachment(mWindowAndroid, /* tabDelegateFactory= */ null);

        // A detached tab given a window that has no activity stays detached.
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(null);
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        doReturn(new WeakReference<>(ContextUtils.getApplicationContext()))
                .when(mWindowWithoutActivity)
                .getContext();
        doReturn(ObservableSuppliers.alwaysFalse())
                .when(mWindowWithoutActivity)
                .getOcclusionSupplier();
        mTab.updateAttachment(mWindowWithoutActivity, /* tabDelegateFactory= */ null);
        assertTrue(mTab.isDetachedFromActivity());

        verify(mObserver, never()).onActivityAttachmentChanged(eq(mTab), notNull());
    }

    @Test
    public void testGetContextFallbackWhenWindowDestroyedOrContextCleared() {
        Context themedAppContext = TabImpl.getThemedApplicationContext();
        assertEquals(themedAppContext, mTab.getContext());

        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        setUpTabWithWebContents();
        assertFalse(mTab.isDetachedFromActivity());
        assertEquals(mActivity, mTab.getContext());

        // Simulate the Activity WeakReference being cleared while attached.
        doReturn(new WeakReference<>(null)).when(mWindowAndroid).getContext();
        assertEquals(themedAppContext, mTab.getContext());

        // Detached tabs retain their WindowAndroid and live Activity context (e.g. for popups).
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getContext();
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(null);
        mTab.updateAttachment(/* window= */ null, /* tabDelegateFactory= */ null);
        assertTrue(mTab.isDetachedFromActivity());
        assertEquals(mActivity, mTab.getContext());

        // Once the retained WindowAndroid is destroyed, fall back to the themed application
        // context.
        doReturn(true).when(mWindowAndroid).isDestroyed();
        assertEquals(themedAppContext, mTab.getContext());
    }

    private TabImpl createThemeColorTestTab(boolean isNativePage) {
        TabImpl tab =
                new TabImpl(TAB1_ID, mProfile, TabLaunchType.FROM_CHROME_UI) {
                    @Override
                    public boolean isInitialized() {
                        return true;
                    }

                    @Override
                    public boolean isNativePage() {
                        return isNativePage;
                    }

                    @Override
                    public WebContents getWebContents() {
                        return mWebContents;
                    }
                };
        tab.addObserver(mObserver);
        return tab;
    }
}
