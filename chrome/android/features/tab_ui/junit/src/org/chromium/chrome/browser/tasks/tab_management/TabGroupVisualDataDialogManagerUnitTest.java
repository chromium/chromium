// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;

import android.app.Activity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewTreeObserver.OnWindowFocusChangeListener;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.inputmethod.EditorInfo;
import android.widget.TextView;

import androidx.activity.ComponentDialog;
import androidx.appcompat.widget.DialogTitle;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.sync.DataType;
import org.chromium.components.sync.SyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogManagerObserver;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Collections;

/** Tests for TabGroupVisualDataDialogManager. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
public class TabGroupVisualDataDialogManagerUnitTest {
    private static final Token TAB_GROUP_ID = new Token(34L, 378L);
    private static final String TAB_GROUP_CREATION_DIALOG_SHOWN =
            EventConstants.TAB_GROUP_CREATION_DIALOG_SHOWN;
    private static final String TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE =
            FeatureConstants.TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private Tracker mTracker;
    @Mock private SyncService mSyncService;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private Profile mProfile;
    @Mock private TabModel mTabModel;
    @Mock private ModalDialogProperties.Controller mDialogController;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Captor private ArgumentCaptor<PropertyModel> mModelCaptor;
    @Captor private ArgumentCaptor<ModalDialogManagerObserver> mObserverCaptor;

    private Activity mActivity;
    private TabGroupVisualDataDialogManager mTabGroupVisualDataDialogManager;

    @Before
    public void setUp() {
        TrackerFactory.setTrackerForTests(mTracker);

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_Chromium_Activity);
        mTabGroupVisualDataDialogManager =
                new TabGroupVisualDataDialogManager(
                        mActivity,
                        mModalDialogManager,
                        TabGroupVisualDataDialogManager.DialogType.TAB_GROUP_CREATION,
                        R.string.tab_group_creation_dialog_title);
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        KeyboardVisibilityDelegate.setInstanceForTesting(mKeyboardVisibilityDelegate);

        doReturn(true).when(mTabModel).containsTabGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID));
        doReturn(UNSET_TAB_GROUP_TITLE)
                .when(mTabModel)
                .getTabGroupTitle(TabGroupId.fromRawToken(TAB_GROUP_ID));
        doReturn(mProfile).when(mTabModel).getProfile();
        doReturn(true).when(mTabGroupSyncFeaturesJniMock).isTabGroupSyncEnabled(mProfile);
    }

    @Test
    public void testVisualDataDialogDelegate_showDialog() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        Assert.assertEquals(
                mActivity
                        .getResources()
                        .getString(R.string.tab_group_creation_positive_button_text),
                model.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));

        DialogTitle title =
                model.get(ModalDialogProperties.CUSTOM_VIEW)
                        .findViewById(R.id.visual_data_dialog_title);
        Assert.assertEquals(
                mActivity.getResources().getString(R.string.tab_group_creation_dialog_title),
                title.getText());
    }

    @Test
    public void testVisualDataDialogDelegate_doubleShowDismissed() {
        // Mock a double trigger for the creation dialog observer method for the same group action,
        // but show dialog is only called once.
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager, times(1))
                .showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));
    }

    @Test
    public void testVisualDataDialog_descriptionTextNotSet() {
        // Set the opposite values for the conditional statement to be true.
        doReturn(true).when(mTabModel).isIncognitoBranded();
        doReturn(false)
                .when(mTracker)
                .shouldTriggerHelpUi(TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE);

        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        TextView description =
                model.get(ModalDialogProperties.CUSTOM_VIEW)
                        .findViewById(R.id.visual_data_dialog_description);
        Assert.assertEquals(View.GONE, description.getVisibility());
        verify(mTracker, never()).notifyEvent(eq(TAB_GROUP_CREATION_DIALOG_SHOWN));

        mTabGroupVisualDataDialogManager.onHideDialog();
        verify(mTracker, never()).dismissed(eq(TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE));
    }

    @Test
    public void testVisualDataDialog_descriptionTextSetButNotSyncing() {
        doReturn(false).when(mTabModel).isIncognitoBranded();
        doReturn(true)
                .when(mTracker)
                .shouldTriggerHelpUi(TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE);
        when(mSyncService.getActiveDataTypes()).thenReturn(Collections.emptySet());

        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        TextView description =
                model.get(ModalDialogProperties.CUSTOM_VIEW)
                        .findViewById(R.id.visual_data_dialog_description);
        Assert.assertEquals(View.VISIBLE, description.getVisibility());
        Assert.assertEquals(
                mActivity
                        .getResources()
                        .getString(R.string.tab_group_creation_dialog_description_text_sync_off),
                description.getText());
        verify(mTracker).notifyEvent(eq(TAB_GROUP_CREATION_DIALOG_SHOWN));

        mTabGroupVisualDataDialogManager.onHideDialog();
        verify(mTracker).dismissed(eq(TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE));
    }

    @Test
    public void testVisualDataDialog_descriptionTextSetAndSyncing() {
        doReturn(false).when(mTabModel).isIncognitoBranded();
        doReturn(true)
                .when(mTracker)
                .shouldTriggerHelpUi(TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE);
        when(mSyncService.getActiveDataTypes())
                .thenReturn(Collections.singleton(DataType.SAVED_TAB_GROUP));

        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        TextView description =
                model.get(ModalDialogProperties.CUSTOM_VIEW)
                        .findViewById(R.id.visual_data_dialog_description);
        Assert.assertEquals(View.VISIBLE, description.getVisibility());
        Assert.assertEquals(
                mActivity
                        .getResources()
                        .getString(R.string.tab_group_creation_dialog_description_text_sync_on),
                description.getText());
        verify(mTracker).notifyEvent(eq(TAB_GROUP_CREATION_DIALOG_SHOWN));

        mTabGroupVisualDataDialogManager.onHideDialog();
        verify(mTracker).dismissed(eq(TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE));
    }

    @Test
    public void testVisualDataDialogDelegate_accessibilityDelegate() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView editTextView = customView.findViewById(R.id.title_input_text);

        View.AccessibilityDelegate delegate = editTextView.getAccessibilityDelegate();
        Assert.assertNotNull(delegate);

        AccessibilityNodeInfo info = AccessibilityNodeInfo.obtain();
        delegate.onInitializeAccessibilityNodeInfo(editTextView, info);

        String expectedText =
                mActivity.getString(R.string.accessibility_tab_group_title_field, "0 tabs");
        Assert.assertEquals(expectedText, info.getText().toString());
    }

    @Test
    public void testVisualDataDialogDelegate_editorActionDone() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView editTextView = customView.findViewById(R.id.title_input_text);

        editTextView.onEditorAction(EditorInfo.IME_ACTION_DONE);
        verify(mDialogController).onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
    }

    @Test
    public void testVisualDataDialogDelegate_keyEventEnter() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView editTextView = customView.findViewById(R.id.title_input_text);

        KeyEvent enterDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER);
        boolean consumed = editTextView.dispatchKeyEvent(enterDown);
        Assert.assertTrue(consumed);
        verify(mDialogController).onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
    }

    @Test
    public void testVisualDataDialogDelegate_unhandledEditorAction() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView editTextView = customView.findViewById(R.id.title_input_text);

        editTextView.onEditorAction(EditorInfo.IME_ACTION_NEXT);
        verify(mDialogController, never()).onClick(any(), anyInt());
    }

    @Test
    public void testVisualDataDialogDelegate_focusAndShowKeyboard() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).addObserver(mObserverCaptor.capture());
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView editTextView = customView.findViewById(R.id.title_input_text);
        ModalDialogManagerObserver observer = mObserverCaptor.getValue();

        ComponentDialog dialog = new ComponentDialog(mActivity);
        dialog.setContentView(customView);
        observer.onDialogCreated(model, dialog);
        dialog.show();

        OnWindowFocusChangeListener listener =
                mTabGroupVisualDataDialogManager.getWindowFocusChangeListenerForTesting();
        Assert.assertNotNull(listener);
        listener.onWindowFocusChanged(true);

        Assert.assertTrue(editTextView.isFocused());
        verify(mKeyboardVisibilityDelegate).showKeyboard(editTextView);
        Assert.assertNull(
                mTabGroupVisualDataDialogManager.getWindowFocusChangeListenerForTesting());
    }

    @Test
    public void testVisualDataDialogDelegate_hideDialogRemovesFocusListener() {
        mTabGroupVisualDataDialogManager.showDialog(TAB_GROUP_ID, mTabModel, mDialogController);
        verify(mModalDialogManager).addObserver(mObserverCaptor.capture());
        verify(mModalDialogManager).showDialog(mModelCaptor.capture(), eq(ModalDialogType.APP));

        PropertyModel model = mModelCaptor.getValue();
        View customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
        TextView editTextView = customView.findViewById(R.id.title_input_text);
        ModalDialogManagerObserver observer = mObserverCaptor.getValue();

        ComponentDialog dialog = new ComponentDialog(mActivity);
        dialog.setContentView(customView);
        observer.onDialogCreated(model, dialog);
        dialog.show();

        Assert.assertNotNull(
                mTabGroupVisualDataDialogManager.getWindowFocusChangeListenerForTesting());
        mTabGroupVisualDataDialogManager.onHideDialog();

        Assert.assertNull(
                mTabGroupVisualDataDialogManager.getWindowFocusChangeListenerForTesting());
        verify(mKeyboardVisibilityDelegate, never()).showKeyboard(editTextView);
    }
}
