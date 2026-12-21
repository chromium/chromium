// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.action;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.content.Context;
import android.content.Intent;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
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

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtilsJni;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionDelegateImpl.BringTabToFrontCallback;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.ui.lens.LensOverlayCoordinator;
import org.chromium.chrome.browser.ui.lens.LensOverlayInvocationSource;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.TestActivity;
import org.chromium.url.GURL;

import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Consumer;

/** Tests for {@link OmniboxActionDelegateImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OmniboxActionDelegateImplUnitTest {
    private static final int TEST_TAB_ID = 1;
    private static final int TEST_WINDOW_ID = 2;
    private static final GURL TEST_URL = new GURL("https://www.example.com/");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private Consumer<String> mMockOpenUrl;
    @Mock private Runnable mMockOpenIncognitoPage;
    @Mock private Runnable mMockOpenPasswordSettings;
    @Mock private Runnable mMockOpenQuickDeleteDialog;
    @Mock private TabWindowManager mTabManager;
    @Mock private BringTabToFrontCallback mBringTabToFrontCallback;
    @Mock private SettingsNavigation mMockSettingsNavigation;
    @Mock private TabModel mTabModel;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private LensOverlayCoordinator mLensOverlayCoordinator;
    @Mock private ContextualTasksUtils.Natives mContextualTasksUtilsJni;
    @Mock private WebContents mWebContents;
    @Captor private ArgumentCaptor<LoadUrlParams> mLoadParamsCaptor;

    private final AtomicReference<Tab> mTabReference = new AtomicReference<>();
    private SettableMonotonicObservableSupplier<TabWindowManager> mTabManagerSupplier;
    private Context mContext;
    private OmniboxActionDelegateImpl mDelegate;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mTabReference.set(mTab);
        mTabManagerSupplier = ObservableSuppliers.createMonotonic();
        mDelegate =
                new OmniboxActionDelegateImpl(
                        mContext,
                        () -> mTabReference.get(),
                        mMockOpenUrl,
                        mMockOpenIncognitoPage,
                        mMockOpenPasswordSettings,
                        mMockOpenQuickDeleteDialog,
                        mTabManagerSupplier,
                        mBringTabToFrontCallback);
        SettingsNavigationFactory.setInstanceForTesting(mMockSettingsNavigation);
    }

    @After
    public void cleanUp() {
        verifyNoMoreInteractions(mMockOpenIncognitoPage);
        verifyNoMoreInteractions(mMockOpenPasswordSettings);
        verifyNoMoreInteractions(mMockOpenUrl);
        verifyNoMoreInteractions(mMockOpenQuickDeleteDialog);
    }

    @Test
    public void openIncognitoTab() {
        mDelegate.openIncognitoTab();
        verify(mMockOpenIncognitoPage).run();
    }

    @Test
    public void openPasswordManager() {
        mDelegate.openPasswordManager();
        verify(mMockOpenPasswordSettings).run();
    }

    @Test
    public void openSettingsPage() {
        mDelegate.openSettingsPage(SettingsFragment.ACCESSIBILITY);
        verify(mMockSettingsNavigation).startSettings(mContext, SettingsFragment.ACCESSIBILITY);
    }

    @Test
    public void isIncognito() {
        doReturn(true).when(mTab).isIncognito();
        assertTrue(mDelegate.isIncognito());

        doReturn(false).when(mTab).isIncognito();
        assertFalse(mDelegate.isIncognito());

        mTabReference.set(null);
        assertFalse(mDelegate.isIncognito());
    }

    @Test
    public void loadPageInCurrentTab_useCurrentInteractableTab() {
        doReturn(true).when(mTab).isUserInteractable();
        mDelegate.loadPageInCurrentTab("url");

        verify(mTab).isUserInteractable();
        verify(mTab).loadUrl(mLoadParamsCaptor.capture());
        assertEquals("url", mLoadParamsCaptor.getValue().getUrl());
        verifyNoMoreInteractions(mTab);
    }

    @Test
    public void loadPageInCurrentTab_openNewTabIfNonInteractable() {
        doReturn(false).when(mTab).isUserInteractable();
        mDelegate.loadPageInCurrentTab("url");

        verify(mTab).isUserInteractable();
        verifyNoMoreInteractions(mTab);
        verify(mMockOpenUrl).accept("url");
    }

    @Test
    public void loadPageInCurrentTab_openNewTabIfNoTabs() {
        mTabReference.set(null);
        mDelegate.loadPageInCurrentTab("url");
        verifyNoMoreInteractions(mTab);
        verify(mMockOpenUrl).accept("url");
    }

    @Test
    public void openQuickDeleteDialog() {
        mDelegate.handleClearBrowsingData();
        verify(mMockOpenQuickDeleteDialog).run();
    }

    @Test
    public void issueContextualSearchQuery_forwardsToContextualTasks() {
        ContextualTasksUtilsJni.setInstanceForTesting(mContextualTasksUtilsJni);
        doReturn(mWebContents).when(mTab).getWebContents();
        mDelegate.issueContextualSearchQuery(TEST_URL);
        verify(mContextualTasksUtilsJni).issueOmniboxContextualQuery(mWebContents, TEST_URL);
    }

    @Test
    public void issueContextualSearchQuery_loadsUrlInCurrentTabWithoutWebContents() {
        doReturn(null).when(mTab).getWebContents();
        doReturn(true).when(mTab).isUserInteractable();
        mDelegate.issueContextualSearchQuery(TEST_URL);
        verify(mTab).loadUrl(mLoadParamsCaptor.capture());
        assertEquals(TEST_URL.getSpec(), mLoadParamsCaptor.getValue().getUrl());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    public void openLensOverlay() {
        ContextualTasksUtilsJni.setInstanceForTesting(mContextualTasksUtilsJni);
        doReturn(mWebContents).when(mTab).getWebContents();
        // Provide a UserDataHost to prevent LensOverlayCoordinator from crashing on
        // getOrCreateForTab.
        UserDataHost userDataHost = new UserDataHost();
        userDataHost.setUserData(LensOverlayCoordinator.class, mLensOverlayCoordinator);
        doReturn(userDataHost).when(mTab).getUserDataHost();
        mDelegate.openLensOverlay();
        verify(mLensOverlayCoordinator).start(LensOverlayInvocationSource.OMNIBOX_PAGE_ACTION);
        verify(mContextualTasksUtilsJni, never()).openAskGoogleAboutThisPage(any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    public void openLensOverlay_noOpWithoutWebContents() {
        doReturn(null).when(mTab).getWebContents();
        mDelegate.openLensOverlay();
        verify(mTab, never()).getUserDataHost();
        verify(mLensOverlayCoordinator, never()).start(anyInt());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    public void openLensOverlay_noOpWhenLensOverlayDisabled() {
        doReturn(mWebContents).when(mTab).getWebContents();
        mDelegate.openLensOverlay();
        verify(mTab, never()).getUserDataHost();
        verify(mLensOverlayCoordinator, never()).start(anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTEXTUAL_TASKS_ENTRY_POINTS)
    public void openLensOverlay_routesToAskGoogleWhenEligible() {
        ContextualTasksUtilsJni.setInstanceForTesting(mContextualTasksUtilsJni);
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(true).when(mContextualTasksUtilsJni).shouldShowAskGoogleEntryPoints(mWebContents);

        mDelegate.openLensOverlay();

        verify(mContextualTasksUtilsJni)
                .openAskGoogleAboutThisPage(
                        mWebContents, LensOverlayInvocationSource.OMNIBOX_PAGE_ACTION);
    }

    @Test
    public void startActivity_targetSelf() {
        shadowOf((Application) ApplicationProvider.getApplicationContext()).checkActivities(true);
        Intent i = new Intent();
        i.setClass(mContext, TestActivity.class);
        i.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        assertTrue(IntentUtils.intentTargetsSelf(i));
        assertTrue(mDelegate.startActivity(i));
        // Added during intent invocation.
        assertTrue(i.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void startActivity_targetOther() {
        // Do not arm the package resolution.
        shadowOf((Application) ApplicationProvider.getApplicationContext()).checkActivities(false);
        Intent i = new Intent("some magic here");
        i.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        assertFalse(IntentUtils.intentTargetsSelf(i));
        assertTrue(mDelegate.startActivity(i));
        // Might be added during intent invocation.
        assertFalse(i.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void startActivity_failure() {
        shadowOf((Application) ApplicationProvider.getApplicationContext()).checkActivities(true);
        Intent i = new Intent("some magic here");
        i.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        assertFalse(mDelegate.startActivity(i));
    }

    @Test
    public void switchToTab_noTabManager() {
        assertFalse(mDelegate.switchToTab(TEST_TAB_ID, TEST_URL));
    }

    @Test
    public void switchToTab_noTargetTab() {
        mTabManagerSupplier.set(mTabManager);
        doReturn(null).when(mTabManager).getTabWindowInfoById(TEST_TAB_ID);
        assertFalse(mDelegate.switchToTab(TEST_TAB_ID, TEST_URL));
    }

    @Test
    public void switchToTab_invalidWindowId() {
        mTabManagerSupplier.set(mTabManager);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(
                        TabWindowManager.INVALID_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        doReturn(tabWindowInfo).when(mTabManager).getTabWindowInfoById(TEST_TAB_ID);
        assertFalse(mDelegate.switchToTab(TEST_TAB_ID, TEST_URL));
    }

    @Test
    public void switchToTab_success() {
        mTabManagerSupplier.set(mTabManager);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        doReturn(tabWindowInfo).when(mTabManager).getTabWindowInfoById(TEST_TAB_ID);
        doReturn(true).when(mBringTabToFrontCallback).onResult(any(), any());
        assertTrue(mDelegate.switchToTab(TEST_TAB_ID, TEST_URL));
        verify(mBringTabToFrontCallback).onResult(any(), any());
    }

    @Test
    public void switchToTab_callbackRejected() {
        mTabManagerSupplier.set(mTabManager);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        doReturn(tabWindowInfo).when(mTabManager).getTabWindowInfoById(TEST_TAB_ID);
        doReturn(false).when(mBringTabToFrontCallback).onResult(any(), any());
        assertFalse(mDelegate.switchToTab(TEST_TAB_ID, TEST_URL));
        verify(mBringTabToFrontCallback).onResult(any(), any());
    }
}
