// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextmenu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.listmenu.ListMenuItemProperties.ENABLED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.MENU_ITEM_ID;
import static org.chromium.ui.listmenu.ListMenuItemProperties.START_ICON_ID;

import android.content.res.Resources;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink_public.common.ContextMenuDataMediaFlags;
import org.chromium.blink_public.common.ContextMenuDataMediaType;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator.ContextMenuMode;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator.ContextMenuUma;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.glic.GlicMetricsJni;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileJni;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.components.embedder_support.contextmenu.ContextMenuNativeDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuParams;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.mojom.MenuSourceType;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.List;
import java.util.function.Predicate;

/** Robolectric unit tests for {@link ChromeContextMenuPopulator} Glic entry point metrics. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.ANDROID_KEYBOARD_SHORTCUT_HINTS,
    ChromeFeatureList.CONTEXTUAL_TASKS_ENTRY_POINTS,
    ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU,
})
public class ChromeContextMenuPopulatorUnitTest {
    private static final GURL IMAGE_URL = new GURL("https://www.example.com/image.png");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabContextMenuItemDelegate mItemDelegate;
    @Mock private Tab mTab;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private ContextMenuNativeDelegate mNativeDelegate;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private Profile mProfile;
    @Mock private Profile.Natives mProfileNatives;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private GlicMetrics.Natives mGlicMetricsJni;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsJni;
    @Mock private ForcedSigninStatusProvider mForcedSigninStatusProvider;
    @Mock private MenuModelBridge mMenuModelBridge;

    @Before
    public void setUp() {
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.FALSE);
        FirstRunStatus.setFirstRunFlowComplete(true);
        ForcedSigninStatusProvider.setInstanceForTesting(mForcedSigninStatusProvider);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        ProfileJni.setInstanceForTesting(mProfileNatives);
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        when(mProfileNatives.fromWebContents(mWebContents)).thenReturn(mProfile);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicMetricsJni.setInstanceForTesting(mGlicMetricsJni);
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsJni);

        when(mItemDelegate.getWebContents()).thenReturn(mWebContents);
        lenient().when(mItemDelegate.getTab()).thenReturn(mTab);
    }

    @After
    public void tearDown() {
        FirstRunStatus.setFirstRunFlowComplete(false);
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.NOT_SET);
    }

    private ChromeContextMenuPopulator createPopulator(ContextMenuParams params) {
        return createPopulator(ContextMenuMode.NORMAL, params);
    }

    private ChromeContextMenuPopulator createPopulator(
            @ContextMenuMode int mode, ContextMenuParams params) {
        return new ChromeContextMenuPopulator(
                mItemDelegate,
                () -> mShareDelegate,
                List.of(),
                mode,
                ContextUtils.getApplicationContext(),
                params,
                mNativeDelegate);
    }

    private ContextMenuParams createLinkParams() {
        return new ContextMenuParams(
                /* nativePtr= */ null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                JUnitTestGURLs.EXAMPLE_URL,
                JUnitTestGURLs.URL_1,
                /* linkText= */ "Link",
                /* unfilteredLinkUrl= */ JUnitTestGURLs.URL_1,
                /* srcUrl= */ GURL.emptyGURL(),
                /* titleText= */ "",
                /* referrer= */ null,
                /* canSaveMedia= */ false,
                /* triggeringTouchXDp= */ 0,
                /* triggeringTouchYDp= */ 0,
                MenuSourceType.MOUSE,
                /* openedFromHighlight= */ false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams createPageParams(GURL pageUrl) {
        return new ContextMenuParams(
                /* nativePtr= */ null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                pageUrl,
                /* linkUrl= */ GURL.emptyGURL(),
                /* linkText= */ "",
                /* unfilteredLinkUrl= */ GURL.emptyGURL(),
                /* srcUrl= */ GURL.emptyGURL(),
                /* titleText= */ "",
                /* referrer= */ null,
                /* canSaveMedia= */ false,
                /* triggeringTouchXDp= */ 0,
                /* triggeringTouchYDp= */ 0,
                MenuSourceType.MOUSE,
                /* openedFromHighlight= */ false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams createImageParams() {
        return new ContextMenuParams(
                /* nativePtr= */ null,
                mMenuModelBridge,
                ContextMenuDataMediaType.IMAGE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                JUnitTestGURLs.EXAMPLE_URL,
                /* linkUrl= */ GURL.emptyGURL(),
                /* linkText= */ "",
                /* unfilteredLinkUrl= */ GURL.emptyGURL(),
                IMAGE_URL,
                /* titleText= */ "Image",
                /* referrer= */ null,
                /* canSaveMedia= */ false,
                /* triggeringTouchXDp= */ 0,
                /* triggeringTouchYDp= */ 0,
                MenuSourceType.MOUSE,
                /* openedFromHighlight= */ false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    @Test
    public void testAskGeminiLink_consumerProfileRecordsConsumerMetric() {
        when(mGlicMetricsJni.getMetricsInfix(mProfile)).thenReturn("Consumer");
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        ChromeContextMenuPopulator populator = createPopulator(createLinkParams());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini));

        verify(mGlicKeyedService).invoke(mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK);
        watcher.assertExpected();
    }

    @Test
    public void testAskGeminiLink_enterpriseProfileRecordsEnterpriseMetric() {
        when(mGlicMetricsJni.getMetricsInfix(mProfile)).thenReturn("Enterprise");
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        ChromeContextMenuPopulator populator = createPopulator(createLinkParams());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectIntRecord(
                                "Glic.Enterprise.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Other")
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini));

        verify(mGlicKeyedService).invoke(mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK);
        watcher.assertExpected();
    }

    @Test
    public void testAskGeminiPage_enterpriseProfileOnNtpRecordsEnterpriseNtpMetric() {
        when(mGlicMetricsJni.getMetricsInfix(mProfile)).thenReturn("Enterprise");
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        ChromeContextMenuPopulator populator =
                createPopulator(createPageParams(JUnitTestGURLs.NTP_URL));
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Ntp",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .expectIntRecord(
                                "Glic.Enterprise.EntryPoint.Click.Ntp",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Ntp")
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini));

        verify(mGlicKeyedService).invoke(mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE);
        watcher.assertExpected();
    }

    @Test
    public void testAskGeminiImage_enterpriseProfileRecordsEnterpriseMetric() {
        when(mGlicMetricsJni.getMetricsInfix(mProfile)).thenReturn("Enterprise");
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mNativeDelegate.getRenderFrameHost()).thenReturn(mRenderFrameHost);
        ChromeContextMenuPopulator populator = createPopulator(createImageParams());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other", GlicInvocationSource.SHARED_IMAGE)
                        .expectIntRecord(
                                "Glic.Enterprise.EntryPoint.Click.Other",
                                GlicInvocationSource.SHARED_IMAGE)
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Other")
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini_image));

        verify(mGlicKeyedService).shareContextImage(mTab, mRenderFrameHost, IMAGE_URL);
        watcher.assertExpected();
    }

    @Test
    public void testAskGeminiLink_nullProfileWhenWebContentsClosedSkipsActionAndMetrics() {
        ChromeContextMenuPopulator populator = Mockito.spy(createPopulator(createLinkParams()));
        when(mMenuModelBridge.populateModelList()).thenReturn(new ModelList());
        doReturn(false).when(populator).shouldShowDeveloperMenu();
        doReturn(true).when(populator).shouldShowAskGeminiForLink();
        populator.buildContextMenu();

        when(mItemDelegate.getWebContents()).thenReturn(null);
        when(mProfileNatives.fromWebContents(null)).thenReturn(null);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Glic.EntryPoint.Click.Other")
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Other")
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .expectIntRecord("Glic.WebContentsContextMenu.Link", 0)
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini));
        populator.onMenuClosed();

        verify(mGlicKeyedService, never()).invoke(any(), anyInt());
        watcher.assertExpected();
    }

    @Test
    public void testAskGeminiImage_nullProfileWhenWebContentsClosedSkipsActionAndMetrics() {
        ChromeContextMenuPopulator populator = Mockito.spy(createPopulator(createImageParams()));
        when(mMenuModelBridge.populateModelList()).thenReturn(new ModelList());
        doReturn(false).when(populator).shouldShowDeveloperMenu();
        doReturn(true).when(populator).shouldShowAskGeminiForImage();
        populator.buildContextMenu();

        when(mItemDelegate.getWebContents()).thenReturn(null);
        when(mProfileNatives.fromWebContents(null)).thenReturn(null);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Glic.EntryPoint.Click.Other")
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Other")
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .expectIntRecord("Glic.WebContentsContextMenu.Image", 0)
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini_image));
        populator.onMenuClosed();

        verify(mGlicKeyedService, never()).shareContextImage(any(), any(), any());
        watcher.assertExpected();
    }

    @Test
    public void testAskGeminiLink_nullTabUrlRecordsUnderOther() {
        when(mGlicMetricsJni.getMetricsInfix(mProfile)).thenReturn("Enterprise");
        when(mTab.getUrl()).thenReturn(null);
        ChromeContextMenuPopulator populator = createPopulator(createLinkParams());
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectIntRecord(
                                "Glic.Enterprise.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Other")
                        .expectNoRecords("Glic.EntryPoint.Click.Ntp")
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Ntp")
                        .build();

        assertTrue(populator.onItemSelected(R.id.contextmenu_ask_gemini));

        verify(mGlicKeyedService).invoke(mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK);
        watcher.assertExpected();
    }

    private void assertHiddenOutsideNormalMode(
            ContextMenuParams params, Predicate<ChromeContextMenuPopulator> shouldShow) {
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.CUSTOM_TAB, params)));
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.WEB_APP, params)));
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.NETWORK_BOUND_TAB, params)));
        assertFalse(shouldShow.test(createPopulator(ContextMenuMode.THIN_WEB_VIEW, params)));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, ChromeFeatureList.TAB_BOTTOM_SHEET})
    public void testShouldShowAskGeminiForLink_hiddenOutsideNormalMode() {
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = createLinkParams();

        assertTrue(createPopulator(ContextMenuMode.NORMAL, params).shouldShowAskGeminiForLink());
        assertHiddenOutsideNormalMode(
                params, ChromeContextMenuPopulator::shouldShowAskGeminiForLink);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true",
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
    })
    public void testShouldShowAskGeminiForPage_hiddenOutsideNormalMode() {
        DeviceInfo.setIsDesktopForTesting(true);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = createPageParams(JUnitTestGURLs.EXAMPLE_URL);

        assertTrue(createPopulator(ContextMenuMode.NORMAL, params).shouldShowAskGeminiForPage());
        assertHiddenOutsideNormalMode(
                params, ChromeContextMenuPopulator::shouldShowAskGeminiForPage);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET,
    })
    public void testShouldShowAskGeminiForImage_hiddenOutsideNormalMode() {
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = createImageParams();

        assertTrue(createPopulator(ContextMenuMode.NORMAL, params).shouldShowAskGeminiForImage());
        assertHiddenOutsideNormalMode(
                params, ChromeContextMenuPopulator::shouldShowAskGeminiForImage);
    }

    @Test
    public void testSearchTabWithGoogleLens_recordsSearchTabWithGoogleLensUma() {
        when(mItemDelegate.getTab()).thenReturn(null);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        ChromeContextMenuPopulator populator =
                createPopulator(createPageParams(JUnitTestGURLs.EXAMPLE_URL));
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "ContextMenu.SelectedOptionAndroid.Page",
                        ContextMenuUma.Action.SEARCH_TAB_WITH_GOOGLE_LENS);

        assertTrue(populator.onItemSelected(R.id.contextmenu_search_tab_with_google_lens));

        watcher.assertExpected();
    }

    private List<ModelList> buildLinkContextMenu(boolean isIncognito) {
        when(mMenuModelBridge.populateModelList()).thenReturn(new ModelList());
        when(mItemDelegate.isIncognito()).thenReturn(isIncognito);
        ChromeContextMenuPopulator populator = Mockito.spy(createPopulator(createLinkParams()));
        doReturn(false).when(populator).shouldShowDeveloperMenu();
        doReturn(false).when(populator).shouldShowAskGeminiForLink();
        return populator.buildContextMenu();
    }

    private @Nullable ListItem findItemById(List<ModelList> groups, int menuItemId) {
        for (ModelList group : groups) {
            for (ListItem item : group) {
                if (item.model.containsKey(MENU_ITEM_ID)
                        && item.model.get(MENU_ITEM_ID) == menuItemId) {
                    return item;
                }
            }
        }
        return null;
    }

    private void assertLinkItemState(
            List<ModelList> groups, int menuItemId, boolean expectedEnabled, int expectedIconId) {
        ListItem item = findItemById(groups, menuItemId);
        assertNotNull("Expected menu item " + menuItemId, item);
        assertEquals(expectedEnabled, item.model.get(ENABLED));
        assertEquals(expectedIconId, item.model.get(START_ICON_ID));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testLinkContextMenu_incognitoTab_forcedIncognito_keepsLinkOpenItemsEnabled() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        when(mItemDelegate.supportsOpenInSplitView()).thenReturn(true);
        // Stubbed leniently because the `!isIncognito()` check short-circuits before querying
        // `isIncognitoSupported()` or `getIncognitoModeForced()`.
        lenient().when(mItemDelegate.isIncognitoSupported()).thenReturn(true);
        lenient().when(mIncognitoUtilsJni.getIncognitoModeForced(mProfile)).thenReturn(true);

        List<ModelList> groups = buildLinkContextMenu(/* isIncognito= */ true);

        assertLinkItemState(groups, R.id.contextmenu_open_in_new_tab, true, Resources.ID_NULL);
        assertLinkItemState(
                groups, R.id.contextmenu_open_in_new_tab_in_group, true, Resources.ID_NULL);
        assertLinkItemState(groups, R.id.contextmenu_open_in_new_window, true, Resources.ID_NULL);
        assertLinkItemState(groups, R.id.contextmenu_open_in_split_view, true, Resources.ID_NULL);
        assertNull(findItemById(groups, R.id.contextmenu_open_in_incognito_tab));
        assertNull(findItemById(groups, R.id.contextmenu_open_in_incognito_window));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testLinkContextMenu_regularTab_forcedIncognito_disablesRegularLinkOpenItems() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        when(mItemDelegate.isIncognitoSupported()).thenReturn(true);
        when(mItemDelegate.supportsOpenInSplitView()).thenReturn(true);
        when(mIncognitoUtilsJni.getIncognitoModeForced(mProfile)).thenReturn(true);

        List<ModelList> groups = buildLinkContextMenu(/* isIncognito= */ false);

        assertLinkItemState(groups, R.id.contextmenu_open_in_new_tab, false, R.drawable.ic_domain);
        assertLinkItemState(
                groups, R.id.contextmenu_open_in_new_tab_in_group, false, R.drawable.ic_domain);
        assertLinkItemState(
                groups, R.id.contextmenu_open_in_new_window, false, R.drawable.ic_domain);
        assertLinkItemState(
                groups, R.id.contextmenu_open_in_split_view, false, R.drawable.ic_domain);
        assertLinkItemState(
                groups, R.id.contextmenu_open_in_incognito_tab, true, Resources.ID_NULL);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testLinkContextMenu_otherWindow_forcedIncognito_matchesTabIncognitoState() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        when(mItemDelegate.isOpenInOtherWindowSupported()).thenReturn(true);
        when(mIncognitoUtilsJni.getIncognitoModeForced(mProfile)).thenReturn(true);

        List<ModelList> regularGroups = buildLinkContextMenu(/* isIncognito= */ false);
        assertLinkItemState(
                regularGroups, R.id.contextmenu_open_in_other_window, false, R.drawable.ic_domain);

        List<ModelList> incognitoGroups = buildLinkContextMenu(/* isIncognito= */ true);
        assertLinkItemState(
                incognitoGroups, R.id.contextmenu_open_in_other_window, true, Resources.ID_NULL);
    }
}
