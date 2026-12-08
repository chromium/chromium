// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;

import java.util.List;

/** Integration tests for {@link TabModelSelector}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@EnableFeatures({ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW})
@Batch(Batch.PER_CLASS)
public class TabModelSelectorTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private WebPageStation mInitialPageStation;
    private TabModelSelector mTabModelSelector;
    private TabModel mRegularModel;

    @Before
    public void setUp() {
        mInitialPageStation = mActivityTestRule.startOnBlankPage();
        mTabModelSelector = mActivityTestRule.getActivity().getTabModelSelector();
        mRegularModel = mTabModelSelector.getModel(/* incognito= */ false);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testForegroundTabsSupplier_SwitchBetweenRegularAndIncognito() {
        // Arrange: create a Split View in regular and incognito models within the same selector.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation regularPage1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = regularPage1.getTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        TabModel incognitoModel = mTabModelSelector.getModel(/* incognito= */ true);
        IncognitoNewTabPageStation incognitoPage0 = regularPage1.openNewIncognitoTabFast();
        Tab incognitoTab0 = incognitoPage0.getTab();
        IncognitoNewTabPageStation incognitoPage1 = incognitoPage0.openNewIncognitoTabFast();
        Tab incognitoTab1 = incognitoPage1.getTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(
                            incognitoModel.createSplit(
                                    List.of(incognitoTab0, incognitoTab1), visualData));
                    incognitoModel.setIndex(
                            incognitoModel.indexOf(incognitoTab1), TabSelectionType.FROM_USER);
                    mTabModelSelector.selectModel(/* incognito= */ false);
                    assertNotNull(mRegularModel.createSplit(List.of(tab0, tab1), visualData));
                    mRegularModel.setIndex(mRegularModel.indexOf(tab0), TabSelectionType.FROM_USER);
                });
        assertEquals(List.of(tab0, tab1), getForegroundTabs());

        // Act & Assert: switch to incognito, then back to regular.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mTabModelSelector.selectModel(/* incognito= */ true));
        assertEquals(List.of(incognitoTab0, incognitoTab1), getForegroundTabs());

        ThreadUtils.runOnUiThreadBlocking(
                () -> mTabModelSelector.selectModel(/* incognito= */ false));
        assertEquals(List.of(tab0, tab1), getForegroundTabs());
    }

    private List<Tab> getForegroundTabs() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mTabModelSelector.getForegroundTabsSupplier().get());
    }
}
