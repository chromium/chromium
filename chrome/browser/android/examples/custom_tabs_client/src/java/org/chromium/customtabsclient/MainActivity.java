// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.customtabsclient;

import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_HEIGHT_FIXED;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_NONE;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_END;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_START;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_TOP;
import static androidx.browser.customtabs.CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE;
import static androidx.browser.customtabs.CustomTabsIntent.CONTENT_TARGET_TYPE_LINK;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_POSITION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_CLOSE_BUTTON_POSITION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_TOOLBAR_CORNER_RADIUS_DP;
import static androidx.browser.customtabs.CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF;
import static androidx.browser.customtabs.CustomTabsIntent.OPEN_IN_BROWSER_STATE_ON;
import static androidx.browser.customtabs.CustomTabsIntent.SHARE_STATE_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.SHARE_STATE_OFF;
import static androidx.browser.customtabs.CustomTabsIntent.SHARE_STATE_ON;

import android.Manifest;
import android.app.ActivityManager;
import android.app.ActivityOptions;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Point;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.RemoteException;
import android.text.TextUtils;
import android.util.DisplayMetrics;
import android.util.Pair;
import android.view.Display;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowMetrics;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.webkit.URLUtil;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.AutoCompleteTextView;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.SeekBar;
import android.widget.SeekBar.OnSeekBarChangeListener;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.DrawableRes;
import androidx.annotation.Px;
import androidx.appcompat.app.AppCompatActivity;
import androidx.browser.auth.AuthTabCallback;
import androidx.browser.auth.AuthTabColorSchemeParams;
import androidx.browser.auth.AuthTabIntent;
import androidx.browser.auth.AuthTabSession;
import androidx.browser.customtabs.CustomContentAction;
import androidx.browser.customtabs.CustomTabColorSchemeParams;
import androidx.browser.customtabs.CustomTabsCallback;
import androidx.browser.customtabs.CustomTabsClient;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsService;
import androidx.browser.customtabs.CustomTabsServiceConnection;
import androidx.browser.customtabs.CustomTabsSession;
import androidx.browser.customtabs.EngagementSignalsCallback;
import androidx.core.content.ContextCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;

import com.google.android.material.button.MaterialButtonToggleGroup;
import com.google.android.material.color.DynamicColors;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.customtabsclient.shared.CustomTabsHelper;
import org.chromium.customtabsclient.shared.ServiceConnection;
import org.chromium.customtabsclient.shared.ServiceConnectionCallback;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.function.BiConsumer;

/** Example client activity for using Chrome Custom Tabs. */
@NullUnmarked
public class MainActivity extends AppCompatActivity
        implements OnClickListener, ServiceConnectionCallback {
    private static final String TAG = "CustomTabsClientExample";
    private static final String DEFAULT_URL = "https://www.google.com";
    private static final String SHARED_PREF_BACKGROUND_INTERACT = "BackgroundInteract";
    private static final String SHARED_PREF_BOTTOM_TOOLBAR = "BottomToolbar";
    private static final String SHARED_PREF_CCT = "Cct";
    private static final String SHARED_PREF_CLOSE_ICON = "CloseIcon";
    private static final String SHARED_PREF_CLOSE_POSITION = "ClosePosition";
    private static final String SHARED_PREF_SIDE_SHEET_POSITION = "SideSheetPosition";
    private static final String SHARED_PREF_COLOR = "Color";
    private static final String SHARED_PREF_SECONDARY_TOOLBAR_COLOR = "SecondaryToolbarColor";
    private static final String SHARED_PREF_NAVIGATION_BAR_COLOR = "NavigationBarColor";
    private static final String SHARED_PREF_NAVIGATION_BAR_DIVIDER_COLOR =
            "NavigationBarDividerColor";
    private static final String SHARED_PREF_COLOR_SECTION_EXPANDED = "ColorSectionExpanded";
    private static final String SHARED_PREF_LIGHT_COLOR_PREFIX = "Light";
    private static final String SHARED_PREF_DARK_COLOR_PREFIX = "Dark";
    private static final String SHARED_PREF_CUSTOM_HEX_SUFFIX = "CustomHex";
    private static final String COLOR_OPTION_CUSTOM = "Custom";
    private static final String SHARED_PREF_DECORATION = "Decoration";
    private static final String SHARED_PREF_HEIGHT = "Height";
    private static final String SHARED_PREF_WIDTH = "Width";
    private static final String SHARED_PREF_BREAKPOINT = "Breakpoint";
    private static final String SHARED_PREF_PROGRESS = "Progress";
    private static final String SHARED_PREF_HEIGHT_RESIZABLE = "HeightResizable";
    private static final String SHARED_PREF_SITES = "Sites";
    private static final String SHARED_PREF_SHOW_TITLE = "ShowTitle";
    private static final String SHARED_PREF_THEME = "Theme";
    private static final String SHARED_PREF_URL_HIDING = "UrlHiding";
    private static final String SHARED_PREF_SIDE_SHEET_MAX_BUTTON = "SideSheetMaxButton";
    private static final String SHARED_PREF_OPEN_IN_BROWSER_STATE = "OpenInBrowserToggle";
    private static final String SHARED_PREF_SHOW_ACTION_BUTTON = "ShowActionButton";
    private static final String SHARED_PREF_SHOW_ADDITIONAL_ACTION_BUTTON =
            "ShowAdditionalActionButton";
    private static final String SHARED_PREF_SHOW_CLOSE_BUTTON = "ShowCloseButton";
    private static final String SHARED_PREF_EPHEMERAL_BROWSING = "EphemeralBrowsing";
    private static final String SHARED_PREF_SHARE_STATE = "ShareStateToggle";
    private static final String SHARED_PREF_SIDE_SHEET_ROUNDED_CORNER = "RoundedCorner";
    private static final String SHARED_PREF_CONTENT_SCROLL = "ContentScrollMayResizeTab";
    private static final String SHARED_PREF_SEND_TO_EXTERNAL_APP = "SendToExternalApp";
    private static final String SHARED_PREF_SHARE_IDENTITY = "ShareIdentity";
    private static final String SHARED_PREF_CONNECT_BUTTON = "ConnectButton";
    private static final String SHARED_PREF_DISCONNECT_BUTTON = "DisconnectButton";
    private static final String SHARED_PREF_WARMUP_BUTTON = "WarmupButton";
    private static final String SHARED_PREF_MAY_LAUNCH_BUTTON = "MayLaunchButton";
    private static final String SHARED_PREF_ENGAGEMENT_SIGNALS_BUTTON = "EngagementSignalsButton";
    private static final String SHARED_PREF_CUSTOM_SCHEME = "CustomScheme";
    private static final String SHARED_PREF_USE_SEPARATE_TASK_BUTTON = "SeparateTaskButton";
    private static final String SHARED_PREF_IMAGE_CONTEXTUAL_MENU_ITEM_BUTTON =
            "ImageMenuItemButton";
    private static final String SHARED_PREF_ADDITIONAL_IMAGE_CONTEXTUAL_MENU_ITEM_BUTTON =
            "AdditionalImageMenuItemButton";
    private static final String SHARED_PREF_LINK_CONTEXTUAL_MENU_ITEM_BUTTON = "LinkMenuItemButton";
    private static final String SHARED_PREF_ADDITIONAL_LINK_CONTEXTUAL_MENU_ITEM_BUTTON =
            "AdditionalLinkMenuItemButton";
    private static final String SHARED_PREF_OVERFLOW_CONTEXTUAL_MENU_ITEM_BUTTON =
            "OverflowMenuItemButton";
    private static final String SHARED_PREF_CAN_LEAVE = "CanLeave";
    private static final String SHARED_PREF_ENABLED_TABBED_CCT = "EnabledTabbedCct";
    private static final String CCT_OPTION_REGULAR = "CCT";
    private static final String CCT_OPTION_PARTIAL = "Partial CCT";
    private static final String CCT_OPTION_INCOGNITO = "Incognito CCT";
    private static final String CCT_OPTION_AUTHTAB = "AuthTab";
    private static final int CLOSE_ICON_X = 0;
    private static final int CLOSE_ICON_BACK = 1;
    private static final int CLOSE_ICON_CHECK = 2;
    private static final int UNCHECKED = 0;
    private static final int CHECKED = 1;

    /** Minimal height the bottom sheet CCT should show is half of the display height. */
    private static final float MINIMAL_HEIGHT_RATIO = 0.5f;

    /** Minimal height the side sheet CCT should show is a third of the display height. */
    private static final float MINIMAL_WIDTH_RATIO = 0.33f;

    private static final int DEFAULT_BREAKPOINT = 840;
    private static CustomTabsClient sClient;
    private static @Nullable WeakReference<MainActivity> sCurrentActivity;
    private AutoCompleteTextView mEditUrl;
    private boolean mLastStartActivityForResult;
    private AuthTabSession mAuthTabSession;
    private CustomTabsSession mCustomTabsSession;
    private CustomTabsServiceConnection mConnection;
    private String mPackageNameToBind;
    private String mPackageTitle;
    private ColorSchemeConfig mDefaultColorConfig;
    private ColorSchemeConfig mLightColorConfig;
    private ColorSchemeConfig mDarkColorConfig;
    private String mCctType;
    private Button mConnectButton;
    private Button mDisconnectButton;
    private Button mMayLaunchButton;
    private Button mWarmupButton;
    private Button mLaunchButton;
    private Button mResultLaunchButton;
    private Button mEngagementSignalsButton;
    private String mCustomScheme;
    private MediaPlayer mMediaPlayer;
    private MaterialButtonToggleGroup mCloseButtonPositionToggle;
    private MaterialButtonToggleGroup mCloseButtonIcon;
    private MaterialButtonToggleGroup mDecorationType;
    private MaterialButtonToggleGroup mThemeButton;
    private MaterialButtonToggleGroup mSideSheetPositionToggle;
    private MaterialButtonToggleGroup mShareStateButton;
    private MaterialButtonToggleGroup mOpenInBrowserToggle;

    private MaterialButtonToggleGroup mBottomToolbarToggle;
    private TextView mToolbarCornerRadiusLabel;
    private SeekBar mToolbarCornerRadiusSlider;
    private CheckBox mPcctHeightResizableCheckbox;
    private CheckBox mShowTitleCheckbox;
    private CheckBox mUrlHidingCheckbox;
    private CheckBox mBackgroundInteractCheckbox;
    private CheckBox mSideSheetMaxButtonCheckbox;
    private CheckBox mShowActionButtonCheckbox;
    private CheckBox mShowAdditionalActionButtonCheckbox;
    private CheckBox mShowCloseButtonCheckbox;
    private CheckBox mEphemeralCctCheckbox;
    private CheckBox mSideSheetRoundedCornerCheckbox;
    private CheckBox mContentScrollCheckbox;
    private CheckBox mSendToExternalAppCheckbox;
    private CheckBox mShareIdentityCheckbox;
    private CheckBox mUseSeparateTaskCheckbox;
    private CheckBox mImageContextualMenuItemCheckbox;
    private CheckBox mAdditionalImageContextualMenuItemCheckbox;
    private CheckBox mLinkContextualMenuItemCheckbox;
    private CheckBox mAdditionalLinkContextualMenuItemCheckbox;
    private CheckBox mOverflowContextualMenuItemCheckbox;
    private CheckBox mInitialIntentCanLeaveBrowser;
    private CheckBox mEnabledTabbedCctCheckbox;
    private TextView mPcctBreakpointLabel;
    private SeekBar mPcctBreakpointSlider;
    private TextView mPcctInitialHeightLabel;
    private SeekBar mPcctInitialHeightSlider;
    private SeekBar mPcctInitialWidthSlider;
    private TextView mPcctInitialWidthLabel;
    private SharedPreferences mSharedPref;
    private CustomTabsPackageHelper mCustomTabsPackageHelper;
    private @Px int mMaxHeight;
    private @Px int mInitialHeight;
    private @Px int mMaxWidth;
    private @Px int mInitialWidth;

    public static final String EXTRA_ACTIVITY_SCROLL_CONTENT_RESIZE =
            "androidx.browser.customtabs.extra.ACTIVITY_SCROLL_CONTENT_RESIZE";
    private static final String EXTRA_TRANSLUCENT_BACKGROUND =
            "androidx.browser.customtabs.extra.TRANSLUCENT_BACKGROUND";
    private static int sNextRequestCode = 100;
    private static final String EXTRA_TABBED_CCT_ACCOUNT_ID =
            "androidx.browser.customtabs.extra.EXTRA_TABBED_CCT_ACCOUNT_ID";

    private final ActivityResultLauncher<Intent> mLauncher =
            AuthTabIntent.registerActivityResultLauncher(this, this::handleAuthResult);

    private final ActivityResultLauncher<String> mRequestPermissionLauncher =
            registerForActivityResult(
                    new ActivityResultContracts.RequestPermission(),
                    isGranted -> {
                        if (isGranted) {
                            Toast.makeText(
                                            this,
                                            "Notification permission granted!",
                                            Toast.LENGTH_LONG)
                                    .show();
                        } else {
                            Toast.makeText(
                                            this,
                                            "Notification permission denied.",
                                            Toast.LENGTH_LONG)
                                    .show();
                        }
                    });

    private void handleAuthResult(AuthTabIntent.AuthResult result) {
        int messageRes =
                switch (result.resultCode) {
                    case AuthTabIntent.RESULT_OK -> R.string.auth_tab_result;
                    case AuthTabIntent.RESULT_CANCELED -> R.string.auth_tab_canceled;
                    case AuthTabIntent.RESULT_VERIFICATION_FAILED -> R.string
                            .auth_tab_verification_failed;
                    case AuthTabIntent.RESULT_VERIFICATION_TIMED_OUT -> R.string
                            .auth_tab_verification_timed_out;
                    default -> R.string.auth_tab_unknown_result;
                };
        String message = getResources().getString(messageRes);
        if (result.resultCode == AuthTabIntent.RESULT_OK) {
            message += " Uri: " + result.resultUri;
        }
        Toast.makeText(this, message, Toast.LENGTH_LONG).show();
        Log.i(TAG, message);
    }

    /** Once per second, asks the framework for the process importance, and logs any change. */
    private final Runnable mLogImportance =
            new Runnable() {
                private int mPreviousImportance = -1;
                private boolean mPreviousServiceInUse;
                private final Handler mHandler = new Handler(Looper.getMainLooper());

                @Override
                public void run() {
                    ActivityManager.RunningAppProcessInfo state =
                            new ActivityManager.RunningAppProcessInfo();
                    ActivityManager.getMyMemoryState(state);
                    int importance = state.importance;
                    boolean serviceInUse =
                            state.importanceReasonCode
                                    == ActivityManager.RunningAppProcessInfo.REASON_SERVICE_IN_USE;
                    if (importance != mPreviousImportance
                            || serviceInUse != mPreviousServiceInUse) {
                        mPreviousImportance = importance;
                        mPreviousServiceInUse = serviceInUse;
                        String message = "New importance = " + importance;
                        if (serviceInUse) message += " (Reason: Service in use)";
                        Log.w(TAG, message);
                    }
                    mHandler.postDelayed(this, 1000);
                }
            };

    private static class AuthTabNavigationCallback implements AuthTabCallback {
        @Override
        public void onExtraCallback(String callbackName, Bundle args) {}

        @Override
        public Bundle onExtraCallbackWithResult(String callbackName, Bundle args) {
            // Return a signal to signal that the callback was successfully handled.
            Bundle result = new Bundle();
            result.putBoolean(CustomTabsService.KEY_SUCCESS, true);

            return result;
        }

        @Override
        public void onNavigationEvent(int navigationEvent, Bundle extras) {
            Log.w(TAG, "onNavigationEvent: Code = " + navigationEvent);
        }

        @Override
        public void onWarmupCompleted(Bundle extras) {
            Log.w(TAG, "onWarmUpCompleted");
        }
    }

    private static class NavigationCallback extends CustomTabsCallback {
        @Override
        public void onNavigationEvent(int navigationEvent, @Nullable Bundle extras) {
            Log.w(TAG, "onNavigationEvent: Code = " + navigationEvent);
        }

        @Override
        public void onActivityResized(int height, int width, Bundle extras) {
            Log.w(TAG, "onActivityResized: height = " + height + " width: " + width);
        }

        @Override
        public void onActivityLayout(
                int left,
                int top,
                int right,
                int bottom,
                @ActivityLayoutState int state,
                Bundle extras) {
            logOnActivityLayout("onActivityLayout:", left, top, right, bottom, state);
        }

        @Override
        public void onMinimized(Bundle extras) {
            Log.w(TAG, "onMinimized");
        }

        @Override
        public void onUnminimized(Bundle extras) {
            Log.w(TAG, "onUnminimized");
        }

        @Override
        public void extraCallback(String callbackName, @Nullable Bundle args) {
            if (args == null) return;

            // CustomTabsConnection#ON_RESIZED_CALLBACK
            if (callbackName.equals("onResized")) {
                // CustomTabsConnection#ON_RESIZED_SIZE_EXTRA
                Log.w(TAG, "onResized: size = " + args.getInt("size"));
                // CustomTabsConnection#ON_ACTIVITY_LAYOUT_CALLBACK
            } else if (callbackName.equals("onActivityLayout")) {
                logOnActivityLayout(
                        "onActivityLayout extraCallback:",
                        args.getInt("left"),
                        args.getInt("top"),
                        args.getInt("right"),
                        args.getInt("bottom"),
                        args.getInt("state"));
            } else {
                StringBuilder sb = new StringBuilder();
                sb.append("extra-callback: ").append(callbackName).append(" args: ");
                for (String key : args.keySet()) {
                    sb.append(" [").append(key).append("]: [").append(args.get(key)).append("]");
                }
                Log.w(TAG, sb.toString());
            }
        }

        private void logOnActivityLayout(
                String callbackName,
                int left,
                int top,
                int right,
                int bottom,
                @ActivityLayoutState int state) {
            Log.w(
                    TAG,
                    callbackName
                            // CustomTabsConnection#ON_ACTIVITY_LAYOUT_LEFT_EXTRA
                            + " left = "
                            + left
                            // CustomTabsConnection#ON_ACTIVITY_LAYOUT_TOP_EXTRA
                            + " top = "
                            + top
                            // CustomTabsConnection#ON_ACTIVITY_LAYOUT_RIGHT_EXTRA
                            + " right = "
                            + right
                            // CustomTabsConnection#ON_ACTIVITY_LAYOUT_BOTTOM_EXTRA
                            + " bottom = "
                            + bottom
                            // CustomTabsConnection#ON_ACTIVITY_LAYOUT_STATE_EXTRA
                            + " state = "
                            + state);
        }
    }

    private static class EngagementCallback implements EngagementSignalsCallback {
        @Override
        public void onVerticalScrollEvent(boolean isDirectionUp, Bundle extras) {
            Log.w(
                    TAG,
                    "EngagementSignalsCallback#onVerticalScrollEvent: isDirectionUp = "
                            + isDirectionUp);
        }

        @Override
        public void onGreatestScrollPercentageIncreased(int scrollPercentage, Bundle extras) {
            Log.w(
                    TAG,
                    "EngagementSignalsCallback#onGreatestScrollPercentageIncreased: "
                            + "scrollPercentage = "
                            + scrollPercentage);
        }

        @Override
        public void onSessionEnded(boolean didUserInteract, Bundle extras) {
            Log.w(
                    TAG,
                    "EngagementSignalsCallback#onSessionEnded: didUserInteract = "
                            + didUserInteract);
        }
    }

    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        sCurrentActivity = new WeakReference<>(this);
        DynamicColors.applyToActivityIfAvailable(this);
        setContentView(R.layout.main);
        ViewCompat.setOnApplyWindowInsetsListener(
                findViewById(android.R.id.content),
                (v, insets) -> {
                    var systemBars = insets.getInsets(WindowInsetsCompat.Type.systemBars());
                    v.setPadding(
                            systemBars.left, systemBars.top, systemBars.right, systemBars.bottom);
                    return WindowInsetsCompat.CONSUMED;
                });

        mSharedPref = getPreferences(Context.MODE_PRIVATE);
        mMediaPlayer = MediaPlayer.create(this, R.raw.amazing_grace);
        mCustomTabsPackageHelper = new CustomTabsPackageHelper(this, mSharedPref);
        initializeUrlEditTextView();
        initializePackageSpinner();
        initializeColorSpinner();
        initializeToggles();
        initializeCornerRadiusSlider();
        initializeHeightSlider();
        initializeWidthSlider();
        initializeBreakpointSlider();
        initializeCheckBoxes();
        initializeCctSpinner();
        initializeButtons(savedInstanceState != null);
        mLogImportance.run();
        askNotificationPermission();
    }

    private void askNotificationPermission() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            if (ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS)
                    != PackageManager.PERMISSION_GRANTED) {
                mRequestPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS);
            }
        }
    }

    private void initializeUrlEditTextView() {
        // Populate the dropdown menu with most recently used URLs up to 5.
        String recent = "";
        ArrayList<String> urlsDropdown = new ArrayList<>();
        HashSet<String> stringSet =
                (HashSet<String>) mSharedPref.getStringSet(SHARED_PREF_SITES, null);
        if (stringSet != null) {
            for (String site : stringSet) {
                // We use prefixes with numbers on the StringSet in order to track the ordering
                if (site.charAt(0) == '1') {
                    recent = site.substring(1);
                } else {
                    urlsDropdown.add(site.substring(1));
                }
            }
        }

        mEditUrl = findViewById(R.id.autocomplete_url);
        mEditUrl.setText(urlsDropdown.size() > 0 ? recent : DEFAULT_URL);
        mEditUrl.requestFocus();
        ArrayAdapter<String> adapter =
                new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, urlsDropdown);
        mEditUrl.setAdapter(adapter);
        mEditUrl.setOnClickListener(v -> mEditUrl.showDropDown());
        mEditUrl.setOnEditorActionListener(
                (v, actionId, event) -> {
                    if (actionId == EditorInfo.IME_ACTION_DONE) {
                        mEditUrl.clearFocus();
                        // Hide the keyboard
                        InputMethodManager imm =
                                (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                        imm.hideSoftInputFromWindow(mEditUrl.getWindowToken(), 0);
                        return true;
                    }
                    return false;
                });
    }

    private void updateUrlsList() {
        String url = mEditUrl.getText().toString();
        HashSet<String> savedUrlSet;
        SharedPreferences.Editor editor = mSharedPref.edit();
        if (mSharedPref.getStringSet(SHARED_PREF_SITES, null) != null) {
            savedUrlSet = (HashSet<String>) mSharedPref.getStringSet(SHARED_PREF_SITES, null);
            boolean duplicate = false;
            int duplicatePos = -1;
            for (String s : savedUrlSet) {
                if (s.substring(1).equals(url)) {
                    duplicate = true;
                    duplicatePos = Integer.parseInt(s.substring(0, 1));
                }
            }
            if (!duplicate) {
                String[] savedUrlArr = savedUrlSet.toArray(new String[5]);
                if (!TextUtils.isEmpty(url)) {
                    // Populate new entry into array - 3 steps:
                    //  1. Found empty spot in array, just add new url and STOP
                    //  2. Array full, replace oldest entry with newest
                    //  3. Increment position of other entries
                    for (int i = 0; i < savedUrlArr.length; i++) {
                        if (savedUrlArr[i] == null) {
                            savedUrlArr[i] = "1" + url;
                            break;
                        } else if (savedUrlArr[i].substring(0, 1).equals("5")) {
                            savedUrlArr[i] = "1" + url;
                        } else {
                            int position = Integer.parseInt(savedUrlArr[i].substring(0, 1));
                            savedUrlArr[i] = (position + 1) + savedUrlArr[i].substring(1);
                        }
                    }
                    savedUrlSet.clear();
                    for (String entry : savedUrlArr) {
                        if (entry != null) savedUrlSet.add(entry);
                    }
                    editor.remove(SHARED_PREF_SITES);
                    editor.apply();
                    editor.putStringSet(SHARED_PREF_SITES, savedUrlSet);
                    editor.apply();
                }
            } else if (duplicatePos > 1) {
                String previousMainUrl = "";
                savedUrlSet.remove(duplicatePos + url);
                for (String s : savedUrlSet) {
                    if (s.charAt(0) == '1') {
                        previousMainUrl = s;
                        break;
                    }
                }
                savedUrlSet.remove(previousMainUrl);
                savedUrlSet.add(duplicatePos + previousMainUrl.substring(1));
                savedUrlSet.add("1" + url);
                editor.remove(SHARED_PREF_SITES);
                editor.apply();
                editor.putStringSet(SHARED_PREF_SITES, savedUrlSet);
                editor.apply();
            }
        } else {
            // TODO(crbug.com/40240792) Refactor the way ordering is stored so it's not mixed with
            // URLs
            savedUrlSet = new HashSet<>();
            if (!TextUtils.isEmpty(url)) {
                savedUrlSet.add("1" + url);
                editor.putStringSet(SHARED_PREF_SITES, savedUrlSet);
                editor.apply();
            }
        }
    }

    private void initializePackageSpinner() {
        Spinner packageSpinner = findViewById(R.id.package_spinner);
        List<Pair<String, String>> packagesSupportingCustomTabs =
                mCustomTabsPackageHelper.getCustomTabsSupportingPackages();
        ArrayAdapter<Pair<String, String>> adapter =
                new ArrayAdapter<>(this, 0, packagesSupportingCustomTabs) {

                    @Override
                    public View getView(
                            int position, @Nullable View convertView, ViewGroup parent) {
                        View view = convertView;
                        if (view == null) {
                            view =
                                    LayoutInflater.from(MainActivity.this)
                                            .inflate(
                                                    android.R.layout.simple_list_item_2,
                                                    parent,
                                                    false);
                        }
                        Pair<String, String> data = getItem(position);
                        ((TextView) view.findViewById(android.R.id.text1)).setText(data.first);
                        ((TextView) view.findViewById(android.R.id.text2)).setText(data.second);
                        return view;
                    }

                    @Override
                    public View getDropDownView(int position, View convertView, ViewGroup parent) {
                        return getView(position, convertView, parent);
                    }
                };

        packageSpinner.setAdapter(adapter);
        packageSpinner.setOnItemSelectedListener(
                new AdapterView.OnItemSelectedListener() {
                    @Override
                    public void onItemSelected(
                            AdapterView<?> parent, View view, int position, long id) {
                        Pair<String, String> item = adapter.getItem(position);
                        if (TextUtils.isEmpty(item.second)) {
                            onNothingSelected(parent);
                            return;
                        }
                        mPackageTitle = item.first;
                        mPackageNameToBind = item.second;
                    }

                    @Override
                    public void onNothingSelected(AdapterView<?> parent) {
                        mPackageNameToBind = null;
                    }
                });
    }

    private void initializeCollapsibleSection(
            View header,
            View content,
            TextView indicator,
            String prefKey,
            boolean defaultExpanded) {
        boolean isExpanded = mSharedPref.getBoolean(prefKey, defaultExpanded);
        content.setVisibility(isExpanded ? View.VISIBLE : View.GONE);
        indicator.setText(isExpanded ? "▼" : "▶");
        header.setOnClickListener(
                v -> {
                    boolean expanded = content.getVisibility() != View.VISIBLE;
                    content.setVisibility(expanded ? View.VISIBLE : View.GONE);
                    indicator.setText(expanded ? "▼" : "▶");
                    mSharedPref.edit().putBoolean(prefKey, expanded).apply();
                });
    }

    private void initializeColorSpinner() {
        LinkedHashMap<String, String> colors = new LinkedHashMap<>();
        colors.put("No custom color", "");
        colors.put("White (AGA Light)", "#ffffff");
        colors.put("Black", "#000000");
        colors.put("Orange", "#ef6c00");
        colors.put("Red", "#c63d3c");
        colors.put("Green", "#369f3d");
        colors.put("Blue", "#3d3bad");
        colors.put(COLOR_OPTION_CUSTOM, "");

        mDefaultColorConfig =
                initializeColorSection(
                        R.id.default_color_section,
                        R.string.default_color_section_title,
                        "",
                        false,
                        colors);
        mLightColorConfig =
                initializeColorSection(
                        R.id.light_color_section,
                        R.string.light_color_section_title,
                        SHARED_PREF_LIGHT_COLOR_PREFIX,
                        false,
                        colors);
        mDarkColorConfig =
                initializeColorSection(
                        R.id.dark_color_section,
                        R.string.dark_color_section_title,
                        SHARED_PREF_DARK_COLOR_PREFIX,
                        false,
                        colors);
    }

    private ColorSchemeConfig initializeColorSection(
            int sectionId,
            int titleResId,
            String prefPrefix,
            boolean defaultExpanded,
            LinkedHashMap<String, String> colors) {
        View section = findViewById(sectionId);
        ((TextView) section.findViewById(R.id.color_section_title)).setText(titleResId);
        initializeCollapsibleSection(
                section.findViewById(R.id.color_section_header),
                section.findViewById(R.id.color_section_content),
                section.findViewById(R.id.color_section_indicator),
                prefPrefix + SHARED_PREF_COLOR_SECTION_EXPANDED,
                defaultExpanded);

        return new ColorSchemeConfig(
                setupColorOption(
                        section,
                        R.id.color_spinner,
                        R.id.color_custom_hex,
                        prefPrefix + SHARED_PREF_COLOR,
                        colors),
                setupColorOption(
                        section,
                        R.id.secondary_toolbar_color_spinner,
                        R.id.secondary_toolbar_color_custom_hex,
                        prefPrefix + SHARED_PREF_SECONDARY_TOOLBAR_COLOR,
                        colors),
                setupColorOption(
                        section,
                        R.id.navigation_bar_color_spinner,
                        R.id.navigation_bar_color_custom_hex,
                        prefPrefix + SHARED_PREF_NAVIGATION_BAR_COLOR,
                        colors),
                setupColorOption(
                        section,
                        R.id.navigation_bar_divider_color_spinner,
                        R.id.navigation_bar_divider_color_custom_hex,
                        prefPrefix + SHARED_PREF_NAVIGATION_BAR_DIVIDER_COLOR,
                        colors));
    }

    private ColorOptionState setupColorOption(
            View section,
            int spinnerId,
            int customHexId,
            String prefKey,
            LinkedHashMap<String, String> colors) {
        String customPrefKey = prefKey + SHARED_PREF_CUSTOM_HEX_SUFFIX;
        EditText customHexInput = section.findViewById(customHexId);
        customHexInput.setText(mSharedPref.getString(customPrefKey, ""));
        ColorOptionState state = new ColorOptionState(prefKey, customPrefKey, customHexInput);

        setupColorSpinner(
                section.findViewById(spinnerId),
                prefKey,
                colors,
                (name, value) -> {
                    state.mSelectedName = name;
                    state.mPresetHex = value;
                    customHexInput.setVisibility(
                            COLOR_OPTION_CUSTOM.equals(name) ? View.VISIBLE : View.GONE);
                });
        return state;
    }

    private Spinner setupColorSpinner(
            Spinner colorSpinner,
            String prefKey,
            LinkedHashMap<String, String> colors,
            BiConsumer<String, String> onSelected) {
        String prefColor = mSharedPref.getString(prefKey, "");
        String[] colorsArr = colors.keySet().toArray(new String[0]);
        int selectedIndex = 0;
        for (int i = 0; i < colorsArr.length; i++) {
            if (colorsArr[i].equals(prefColor)) {
                selectedIndex = i;
                break;
            }
        }

        final ArrayAdapter<String> colorAdapter =
                new ArrayAdapter<>(this, 0, colorsArr) {
                    @Override
                    public View getView(
                            int position, @Nullable View convertView, ViewGroup parent) {
                        View view = convertView;
                        if (view == null) {
                            view =
                                    LayoutInflater.from(MainActivity.this)
                                            .inflate(
                                                    android.R.layout.simple_list_item_1,
                                                    parent,
                                                    false);
                        }
                        String data = getItem(position);
                        ((TextView) view.findViewById(android.R.id.text1)).setText(data);
                        return view;
                    }

                    @Override
                    public View getDropDownView(int position, View convertView, ViewGroup parent) {
                        return getView(position, convertView, parent);
                    }
                };
        colorSpinner.setAdapter(colorAdapter);
        colorSpinner.setSelection(selectedIndex);
        String initialName = colorsArr[selectedIndex];
        onSelected.accept(initialName, colors.get(initialName));
        colorSpinner.setOnItemSelectedListener(
                new AdapterView.OnItemSelectedListener() {
                    @Override
                    public void onItemSelected(
                            AdapterView<?> parent, View view, int position, long id) {
                        String item = colorAdapter.getItem(position);
                        if (TextUtils.isEmpty(item)) {
                            onNothingSelected(parent);
                            return;
                        }
                        onSelected.accept(item, colors.get(item));
                    }

                    @Override
                    public void onNothingSelected(AdapterView<?> parent) {}
                });
        return colorSpinner;
    }

    private class ColorOptionState {
        final String mPrefKey;
        final String mCustomPrefKey;
        final EditText mCustomHexInput;
        String mSelectedName = "";
        String mPresetHex = "";

        ColorOptionState(String prefKey, String customPrefKey, EditText customHexInput) {
            mPrefKey = prefKey;
            mCustomPrefKey = customPrefKey;
            mCustomHexInput = customHexInput;
        }

        @Nullable Integer parseColor() {
            boolean isCustom = COLOR_OPTION_CUSTOM.equals(mSelectedName);
            String rawHex = isCustom ? mCustomHexInput.getText().toString().trim() : mPresetHex;
            if (isCustom) {
                mCustomHexInput.setError(null);
            }
            if (TextUtils.isEmpty(rawHex)) {
                return null;
            }
            String normalizedHex = rawHex.startsWith("#") ? rawHex : "#" + rawHex;
            try {
                return Color.parseColor(normalizedHex);
            } catch (IllegalArgumentException e) {
                String message = getString(R.string.invalid_color_hex, rawHex);
                if (isCustom) {
                    mCustomHexInput.setError(message);
                }
                Toast.makeText(MainActivity.this, message, Toast.LENGTH_SHORT).show();
                return null;
            }
        }

        void savePreferences(SharedPreferences.Editor editor) {
            editor.putString(mPrefKey, mSelectedName);
            editor.putString(mCustomPrefKey, mCustomHexInput.getText().toString().trim());
        }
    }

    private static class ColorSchemeConfig {
        private final ColorOptionState mToolbarColor;
        private final ColorOptionState mSecondaryToolbarColor;
        private final ColorOptionState mNavigationBarColor;
        private final ColorOptionState mNavigationBarDividerColor;

        ColorSchemeConfig(
                ColorOptionState toolbarColor,
                ColorOptionState secondaryToolbarColor,
                ColorOptionState navigationBarColor,
                ColorOptionState navigationBarDividerColor) {
            mToolbarColor = toolbarColor;
            mSecondaryToolbarColor = secondaryToolbarColor;
            mNavigationBarColor = navigationBarColor;
            mNavigationBarDividerColor = navigationBarDividerColor;
        }

        @Nullable CustomTabColorSchemeParams buildCustomTabParams() {
            var builder = new CustomTabColorSchemeParams.Builder();
            boolean hasParams = false;
            Integer toolbar = mToolbarColor.parseColor();
            if (toolbar != null) {
                builder.setToolbarColor(toolbar);
                hasParams = true;
            }
            Integer secondaryToolbar = mSecondaryToolbarColor.parseColor();
            if (secondaryToolbar != null) {
                builder.setSecondaryToolbarColor(secondaryToolbar);
                hasParams = true;
            }
            Integer navBar = mNavigationBarColor.parseColor();
            if (navBar != null) {
                builder.setNavigationBarColor(navBar);
                hasParams = true;
            }
            Integer navBarDivider = mNavigationBarDividerColor.parseColor();
            if (navBarDivider != null) {
                builder.setNavigationBarDividerColor(navBarDivider);
                hasParams = true;
            }
            return hasParams ? builder.build() : null;
        }

        @Nullable AuthTabColorSchemeParams buildAuthTabParams() {
            var builder = new AuthTabColorSchemeParams.Builder();
            boolean hasParams = false;
            Integer toolbar = mToolbarColor.parseColor();
            if (toolbar != null) {
                builder.setToolbarColor(toolbar);
                hasParams = true;
            }
            Integer navBar = mNavigationBarColor.parseColor();
            if (navBar != null) {
                builder.setNavigationBarColor(navBar);
                hasParams = true;
            }
            Integer navBarDivider = mNavigationBarDividerColor.parseColor();
            if (navBarDivider != null) {
                builder.setNavigationBarDividerColor(navBarDivider);
                hasParams = true;
            }
            return hasParams ? builder.build() : null;
        }

        void savePreferences(SharedPreferences.Editor editor) {
            mToolbarColor.savePreferences(editor);
            mSecondaryToolbarColor.savePreferences(editor);
            mNavigationBarColor.savePreferences(editor);
            mNavigationBarDividerColor.savePreferences(editor);
        }
    }

    private void initializeToggles() {
        mThemeButton = findViewById(R.id.theme_toggle);
        if (mSharedPref.getInt(SHARED_PREF_THEME, CustomTabsIntent.COLOR_SCHEME_SYSTEM)
                == CustomTabsIntent.COLOR_SCHEME_SYSTEM) {
            mThemeButton.check(R.id.system_button);
        } else if (mSharedPref.getInt(SHARED_PREF_THEME, -1)
                == CustomTabsIntent.COLOR_SCHEME_LIGHT) {
            mThemeButton.check(R.id.light_button);
        } else {
            mThemeButton.check(R.id.dark_button);
        }

        initializeBottomToolbarToggle();

        mShareStateButton = findViewById(R.id.share_state_button);
        int desiredShareStateValue =
                mSharedPref.getInt(SHARED_PREF_SHARE_STATE, SHARE_STATE_DEFAULT);
        int desiredShareState =
                desiredShareStateValue == SHARE_STATE_DEFAULT
                        ? R.id.share_state_default_button
                        : desiredShareStateValue == SHARE_STATE_ON
                                ? R.id.share_state_on_button
                                : R.id.share_state_off_button;
        mShareStateButton.check(desiredShareState);

        mOpenInBrowserToggle = findViewById(R.id.open_in_browser_toggle);
        int desiredOpenInBrowserStateValue =
                mSharedPref.getInt(
                        SHARED_PREF_OPEN_IN_BROWSER_STATE, OPEN_IN_BROWSER_STATE_DEFAULT);

        int desiredOpenInBrowserState;

        if (desiredOpenInBrowserStateValue == OPEN_IN_BROWSER_STATE_ON) {
            desiredOpenInBrowserState = R.id.open_in_browser_on_button;
        } else if (desiredOpenInBrowserStateValue == OPEN_IN_BROWSER_STATE_OFF) {
            desiredOpenInBrowserState = R.id.open_in_browser_off_button;
        } else {
            // If the value is OPEN_IN_BROWSER_STATE_DEFAULT, or any other unexpected
            // value, it will fall through to this else case.
            desiredOpenInBrowserState = R.id.open_in_browser_default_button;
        }
        mOpenInBrowserToggle.check(desiredOpenInBrowserState);

        mCloseButtonPositionToggle = findViewById(R.id.close_button_position_toggle);
        int buttonType =
                mSharedPref.getInt(
                                        SHARED_PREF_CLOSE_POSITION,
                                        CustomTabsIntent.CLOSE_BUTTON_POSITION_START)
                                == CustomTabsIntent.CLOSE_BUTTON_POSITION_START
                        ? R.id.start_button
                        : R.id.end_button;
        mCloseButtonPositionToggle.check(buttonType);

        mCloseButtonIcon = findViewById(R.id.close_button_icon_toggle);
        if (mSharedPref.getInt(SHARED_PREF_CLOSE_ICON, CLOSE_ICON_X) == CLOSE_ICON_X) {
            mCloseButtonIcon.check(R.id.x_button);
        } else if (mSharedPref.getInt(SHARED_PREF_CLOSE_ICON, -1) == CLOSE_ICON_BACK) {
            mCloseButtonIcon.check(R.id.back_button);
        } else {
            mCloseButtonIcon.check(R.id.check_button);
        }

        mSideSheetPositionToggle = findViewById(R.id.side_sheet_position_toggle);
        int sideSheetPositionType =
                mSharedPref.getInt(
                                        SHARED_PREF_SIDE_SHEET_POSITION,
                                        ACTIVITY_SIDE_SHEET_POSITION_END)
                                == ACTIVITY_SIDE_SHEET_POSITION_START
                        ? R.id.side_sheet_start_button
                        : R.id.side_sheet_end_button;
        mSideSheetPositionToggle.check(sideSheetPositionType);

        mDecorationType = findViewById(R.id.decoration_type_toggle);
        if (mSharedPref.getInt(SHARED_PREF_DECORATION, ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW)
                == ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW) {
            mDecorationType.check(R.id.decoration_type_shadow_button);
        } else if (mSharedPref.getInt(
                        SHARED_PREF_DECORATION, ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW)
                == ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER) {
            mDecorationType.check(R.id.decoration_type_divider_button);
        } else {
            mDecorationType.check(R.id.decoration_type_none_button);
        }
    }

    private void initializeCornerRadiusSlider() {
        mToolbarCornerRadiusLabel = findViewById(R.id.corner_radius_slider_label);
        mToolbarCornerRadiusSlider = findViewById(R.id.corner_radius_slider);
        int savedProgress = mSharedPref.getInt(SHARED_PREF_PROGRESS, -1);
        if (savedProgress != -1) mToolbarCornerRadiusSlider.setProgress(savedProgress);

        mToolbarCornerRadiusLabel.setText(
                getString(R.string.dp_template, mToolbarCornerRadiusSlider.getProgress()));
        mToolbarCornerRadiusSlider.setOnSeekBarChangeListener(
                new OnSeekBarChangeListener() {

                    @Override
                    public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                        mToolbarCornerRadiusLabel.setText(
                                getString(R.string.dp_template, progress));
                    }

                    @Override
                    public void onStartTrackingTouch(SeekBar seekBar) {}

                    @Override
                    public void onStopTrackingTouch(SeekBar seekBar) {}
                });
    }

    private void initializeCheckBoxes() {
        mPcctHeightResizableCheckbox = findViewById(R.id.pcct_height_resizable_checkbox);
        mPcctHeightResizableCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_HEIGHT_RESIZABLE, CHECKED) == CHECKED);
        mShowTitleCheckbox = findViewById(R.id.show_title_checkbox);
        mShowTitleCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SHOW_TITLE, CHECKED) == CHECKED);
        mUrlHidingCheckbox = findViewById(R.id.url_hiding_checkbox);
        mUrlHidingCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_URL_HIDING, CHECKED) == CHECKED);
        mBackgroundInteractCheckbox = findViewById(R.id.background_interact_checkbox);
        mBackgroundInteractCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_BACKGROUND_INTERACT, CHECKED) == CHECKED);
        mSideSheetMaxButtonCheckbox = findViewById(R.id.side_sheet_max_button_checkbox);
        mSideSheetMaxButtonCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SIDE_SHEET_MAX_BUTTON, CHECKED) == CHECKED);
        mShowActionButtonCheckbox = findViewById(R.id.show_action_button_checkbox);
        mShowActionButtonCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SHOW_ACTION_BUTTON, CHECKED) == CHECKED);
        mShowAdditionalActionButtonCheckbox =
                findViewById(R.id.show_additional_action_button_checkbox);
        mShowAdditionalActionButtonCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SHOW_ADDITIONAL_ACTION_BUTTON, CHECKED) == CHECKED);
        mShowCloseButtonCheckbox = findViewById(R.id.show_close_button_checkbox);
        mShowCloseButtonCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SHOW_CLOSE_BUTTON, CHECKED) == CHECKED);
        mEphemeralCctCheckbox = findViewById(R.id.ephemeral_cct_checkbox);
        mEphemeralCctCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_EPHEMERAL_BROWSING, UNCHECKED) == CHECKED);
        mSideSheetRoundedCornerCheckbox = findViewById(R.id.side_sheet_rounded_corner_checkbox);
        mSideSheetRoundedCornerCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SIDE_SHEET_ROUNDED_CORNER, CHECKED) == CHECKED);
        mContentScrollCheckbox = findViewById(R.id.content_scroll_checkbox);
        mContentScrollCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_CONTENT_SCROLL, UNCHECKED) == CHECKED);
        mShareIdentityCheckbox = findViewById(R.id.share_identity_checkbox);
        mShareIdentityCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SHARE_IDENTITY, UNCHECKED) == CHECKED);
        mSendToExternalAppCheckbox = findViewById(R.id.send_to_external_app_checkbox);
        mSendToExternalAppCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_SEND_TO_EXTERNAL_APP, UNCHECKED) == CHECKED);
        mCustomScheme = mSharedPref.getString(SHARED_PREF_CUSTOM_SCHEME, "myscheme");
        mUseSeparateTaskCheckbox = findViewById(R.id.use_separate_task_checkbox);
        mUseSeparateTaskCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_USE_SEPARATE_TASK_BUTTON, UNCHECKED) == CHECKED);
        mImageContextualMenuItemCheckbox = findViewById(R.id.add_image_custom_menu_item_checkbox);
        mImageContextualMenuItemCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_IMAGE_CONTEXTUAL_MENU_ITEM_BUTTON, CHECKED)
                        == CHECKED);
        mAdditionalImageContextualMenuItemCheckbox =
                findViewById(R.id.add_extra_image_custom_menu_item_checkbox);
        mAdditionalImageContextualMenuItemCheckbox.setChecked(
                mSharedPref.getInt(
                                SHARED_PREF_ADDITIONAL_IMAGE_CONTEXTUAL_MENU_ITEM_BUTTON, CHECKED)
                        == CHECKED);
        mLinkContextualMenuItemCheckbox = findViewById(R.id.add_link_custom_menu_item_checkbox);
        mLinkContextualMenuItemCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_LINK_CONTEXTUAL_MENU_ITEM_BUTTON, CHECKED)
                        == CHECKED);
        mAdditionalLinkContextualMenuItemCheckbox =
                findViewById(R.id.add_extra_link_custom_menu_item_checkbox);
        mAdditionalLinkContextualMenuItemCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_ADDITIONAL_LINK_CONTEXTUAL_MENU_ITEM_BUTTON, CHECKED)
                        == CHECKED);
        mOverflowContextualMenuItemCheckbox =
                findViewById(R.id.add_overflow_custom_menu_item_checkbox);
        mOverflowContextualMenuItemCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_OVERFLOW_CONTEXTUAL_MENU_ITEM_BUTTON, CHECKED)
                        == CHECKED);
        EditText customSchemeEdit = findViewById(R.id.custom_scheme);
        customSchemeEdit.setText(mCustomScheme, TextView.BufferType.NORMAL);
        mInitialIntentCanLeaveBrowser = findViewById(R.id.allow_initial_navigation_to_leave);
        mInitialIntentCanLeaveBrowser.setChecked(
                mSharedPref.getInt(SHARED_PREF_CAN_LEAVE, UNCHECKED) == CHECKED);
        mEnabledTabbedCctCheckbox = findViewById(R.id.enabled_tabbed_cct_checkbox);
        mEnabledTabbedCctCheckbox.setChecked(
                mSharedPref.getInt(SHARED_PREF_ENABLED_TABBED_CCT, UNCHECKED) == CHECKED);
    }

    private void initializeCctSpinner() {
        Spinner cctSpinner = findViewById(R.id.cct_spinner);
        String[] cctOptions =
                new String[] {
                    CCT_OPTION_REGULAR, CCT_OPTION_PARTIAL, CCT_OPTION_INCOGNITO, CCT_OPTION_AUTHTAB
                };
        String prefCct = mSharedPref.getString(SHARED_PREF_CCT, "");
        for (int i = 0; i < cctOptions.length; i++) {
            if (cctOptions[i].equals(prefCct)) {
                cctOptions[i] = cctOptions[0];
                cctOptions[0] = prefCct;
                break;
            }
        }

        final ArrayAdapter<String> cctAdapter =
                new ArrayAdapter<>(this, 0, cctOptions) {
                    @Override
                    public View getView(
                            int position, @Nullable View convertView, ViewGroup parent) {
                        View view = convertView;
                        if (view == null) {
                            view =
                                    LayoutInflater.from(MainActivity.this)
                                            .inflate(
                                                    android.R.layout.simple_list_item_2,
                                                    parent,
                                                    false);
                        }
                        ((TextView) view.findViewById(android.R.id.text1))
                                .setText(getItem(position));
                        return view;
                    }

                    @Override
                    public View getDropDownView(int position, View convertView, ViewGroup parent) {
                        return getView(position, convertView, parent);
                    }
                };
        cctSpinner.setAdapter(cctAdapter);
        cctSpinner.setOnItemSelectedListener(
                new AdapterView.OnItemSelectedListener() {
                    @Override
                    public void onItemSelected(
                            AdapterView<?> parent, View view, int position, long id) {
                        String item = cctAdapter.getItem(position);
                        if (TextUtils.isEmpty(item)) {
                            onNothingSelected(parent);
                            return;
                        }
                        mCctType = item;
                        int vis = CCT_OPTION_AUTHTAB.equals(mCctType) ? View.VISIBLE : View.GONE;
                        findViewById(R.id.custom_scheme_container).setVisibility(vis);
                    }

                    @Override
                    public void onNothingSelected(AdapterView<?> parent) {}
                });
    }

    private void initializeButtons(boolean configChange) {
        mConnectButton = (Button) findViewById(R.id.connect_button);
        mDisconnectButton = (Button) findViewById(R.id.disconnect_button);
        mWarmupButton = (Button) findViewById(R.id.warmup_button);
        mMayLaunchButton = (Button) findViewById(R.id.may_launch_button);
        mLaunchButton = (Button) findViewById(R.id.launch_button);
        mResultLaunchButton = (Button) findViewById(R.id.result_launch_button);
        mEngagementSignalsButton = (Button) findViewById(R.id.engagement_signals_button);
        mConnectButton.setOnClickListener(this);
        mDisconnectButton.setOnClickListener(this);
        mWarmupButton.setOnClickListener(this);
        mMayLaunchButton.setOnClickListener(this);
        mLaunchButton.setOnClickListener(this);
        mResultLaunchButton.setOnClickListener(this);
        mEngagementSignalsButton.setOnClickListener(this);
        if (configChange) {
            mConnectButton.setEnabled(mSharedPref.getBoolean(SHARED_PREF_CONNECT_BUTTON, true));
            mDisconnectButton.setEnabled(
                    mSharedPref.getBoolean(SHARED_PREF_DISCONNECT_BUTTON, false));
            mWarmupButton.setEnabled(mSharedPref.getBoolean(SHARED_PREF_WARMUP_BUTTON, false));
            mMayLaunchButton.setEnabled(
                    mSharedPref.getBoolean(SHARED_PREF_MAY_LAUNCH_BUTTON, false));
            mEngagementSignalsButton.setEnabled(
                    mSharedPref.getBoolean(SHARED_PREF_ENGAGEMENT_SIGNALS_BUTTON, false));
        }
        findViewById(R.id.test_asm_button).setOnClickListener(this);
    }

    private void initializeHeightSlider() {
        mMaxHeight = getMaximumPossibleSizePx();
        mInitialHeight = (int) (mMaxHeight * MINIMAL_HEIGHT_RATIO);
        mPcctInitialHeightSlider = findViewById(R.id.pcct_initial_height_slider);
        mPcctInitialHeightLabel = findViewById(R.id.pcct_initial_height_slider_label);
        mPcctInitialHeightSlider.setMax(mMaxHeight);
        int sharedHeight = mSharedPref.getInt(SHARED_PREF_HEIGHT, -1);
        mPcctInitialHeightSlider.setProgress(sharedHeight != -1 ? sharedHeight : mInitialHeight);
        mPcctInitialHeightLabel.setText(
                getString(R.string.px_template, mPcctInitialHeightSlider.getProgress()));
        mPcctInitialHeightSlider.setOnSeekBarChangeListener(
                new OnSeekBarChangeListener() {

                    @Override
                    public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                        mPcctInitialHeightLabel.setText(getString(R.string.px_template, progress));
                    }

                    @Override
                    public void onStartTrackingTouch(SeekBar seekBar) {}

                    @Override
                    public void onStopTrackingTouch(SeekBar seekBar) {}
                });
    }

    private void initializeWidthSlider() {
        mMaxWidth = getMaximumPossibleSizePx();
        mInitialWidth = (int) (mMaxWidth * MINIMAL_WIDTH_RATIO);
        mPcctInitialWidthSlider = findViewById(R.id.pcct_initial_width_slider);
        mPcctInitialWidthLabel = findViewById(R.id.pcct_initial_width_slider_label);
        mPcctInitialWidthSlider.setMax(mMaxWidth);
        int sharedWidth = mSharedPref.getInt(SHARED_PREF_WIDTH, -1);
        mPcctInitialWidthSlider.setProgress(sharedWidth != -1 ? sharedWidth : mInitialWidth);
        mPcctInitialWidthLabel.setText(
                getString(R.string.px_template, mPcctInitialWidthSlider.getProgress()));
        mPcctInitialWidthSlider.setOnSeekBarChangeListener(
                new OnSeekBarChangeListener() {
                    @Override
                    public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                        mPcctInitialWidthLabel.setText(getString(R.string.px_template, progress));
                    }

                    @Override
                    public void onStartTrackingTouch(SeekBar seekBar) {}

                    @Override
                    public void onStopTrackingTouch(SeekBar seekBar) {}
                });
    }

    private void initializeBreakpointSlider() {
        int maxBreakpointDp =
                (int) (getMaximumPossibleSizePx() / getResources().getDisplayMetrics().density);
        mPcctBreakpointSlider = findViewById(R.id.pcct_breakpoint_slider);
        mPcctBreakpointLabel = findViewById(R.id.pcct_breakpoint_slider_label);
        mPcctBreakpointSlider.setMax(maxBreakpointDp);
        int sharedBreakpoint = mSharedPref.getInt(SHARED_PREF_BREAKPOINT, -1);
        mPcctBreakpointSlider.setProgress(
                sharedBreakpoint != -1 ? sharedBreakpoint : DEFAULT_BREAKPOINT);
        mPcctBreakpointLabel.setText(
                getString(R.string.dp_template, mPcctBreakpointSlider.getProgress()));
        mPcctBreakpointSlider.setOnSeekBarChangeListener(
                new OnSeekBarChangeListener() {
                    @Override
                    public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                        mPcctBreakpointLabel.setText(getString(R.string.dp_template, progress));
                    }

                    @Override
                    public void onStartTrackingTouch(SeekBar seekBar) {}

                    @Override
                    public void onStopTrackingTouch(SeekBar seekBar) {}
                });
    }

    @Override
    protected void onDestroy() {
        if (sCurrentActivity != null && sCurrentActivity.get() == this) {
            sCurrentActivity = null;
        }
        if (!isChangingConfigurations()) {
            mMediaPlayer.release();
            unbindCustomTabsService();
        } else {
            SharedPreferences.Editor editor = mSharedPref.edit();
            editor.putBoolean(SHARED_PREF_CONNECT_BUTTON, mConnectButton.isEnabled());
            editor.putBoolean(SHARED_PREF_DISCONNECT_BUTTON, mDisconnectButton.isEnabled());
            editor.putBoolean(SHARED_PREF_WARMUP_BUTTON, mWarmupButton.isEnabled());
            editor.putBoolean(SHARED_PREF_MAY_LAUNCH_BUTTON, mMayLaunchButton.isEnabled());
            editor.putBoolean(
                    SHARED_PREF_ENGAGEMENT_SIGNALS_BUTTON, mEngagementSignalsButton.isEnabled());
            editor.putInt(
                    SHARED_PREF_EPHEMERAL_BROWSING,
                    mEphemeralCctCheckbox.isChecked() ? CHECKED : UNCHECKED);
            editor.apply();
        }
        super.onDestroy();
    }

    private CustomTabsSession getSession() {
        if (sClient == null) {
            mCustomTabsSession = null;
        } else if (mCustomTabsSession == null) {
            mCustomTabsSession = sClient.newSession(new NavigationCallback());
            SessionHelper.setCurrentSession(mCustomTabsSession);
        }
        return mCustomTabsSession;
    }

    private @Nullable AuthTabSession getAuthSession() {
        if (sClient == null) {
            mAuthTabSession = null;
        } else if (mAuthTabSession == null) {
            mAuthTabSession = sClient.newAuthTabSession(new AuthTabNavigationCallback(), null);
            SessionHelper.setCurrentAuthSession(mAuthTabSession);
        }
        return mAuthTabSession;
    }

    private void bindCustomTabsService() {
        if (sClient != null) return;

        if (TextUtils.isEmpty(mPackageNameToBind)) {
            mPackageNameToBind = CustomTabsHelper.getPackageNameToUse(this);
            if (mPackageNameToBind == null) return;
        }

        mConnection = new ServiceConnection(this);
        boolean ok = CustomTabsClient.bindCustomTabsService(this, mPackageNameToBind, mConnection);
        mCustomTabsPackageHelper.saveLastUsedPackage(mPackageTitle);
        if (ok) {
            mConnectButton.setEnabled(false);
            mWarmupButton.setEnabled(true);
        } else {
            mConnection = null;
        }
    }

    private void unbindCustomTabsService() {
        sClient = null;
        mCustomTabsSession = null;
        mConnectButton.setEnabled(true);
        mDisconnectButton.setEnabled(false);
        mWarmupButton.setEnabled(false);
        mEngagementSignalsButton.setEnabled(false);

        if (mConnection == null) return;
        unbindService(mConnection);
    }

    @Override
    public void onClick(View v) {
        String url = mEditUrl.getText().toString();

        int viewId = v.getId();
        SharedPreferences.Editor editor = mSharedPref.edit();

        if (viewId == R.id.connect_button) {
            updateUrlsList();
            bindCustomTabsService();
        } else if (viewId == R.id.disconnect_button) {
            unbindCustomTabsService();
        } else if (viewId == R.id.warmup_button) {
            boolean success = false;
            if (sClient != null) success = sClient.warmup(0);
            if (!success) mWarmupButton.setEnabled(false);
        } else if (viewId == R.id.may_launch_button) {
            CustomTabsSession session = getSession();
            boolean success = false;
            if (sClient != null) success = session.mayLaunchUrl(Uri.parse(url), null, null);
            if (!success) mMayLaunchButton.setEnabled(false);
        } else if (viewId == R.id.test_asm_button) {
            launchCct(url, editor, false);
            new Handler().postDelayed(() -> launchCct("https://abc.xyz", editor, false), 5000);
        } else if (viewId == R.id.launch_button) {
            updateUrlsList();
            launchCct(url, editor, false);
        } else if (viewId == R.id.result_launch_button) {
            updateUrlsList();
            launchCct(url, editor, true);
        } else if (viewId == R.id.engagement_signals_button) {
            try {
                getSession().setEngagementSignalsCallback(new EngagementCallback(), Bundle.EMPTY);
            } catch (RemoteException e) {
                Log.w(TAG, "The Service died while responding to the request.", e);
            }
        }
    }

    private void launchCct(
            String url, SharedPreferences.Editor editor, boolean startActivityForResult) {
        mLastStartActivityForResult = startActivityForResult;
        launchCct(url, editor, startActivityForResult, /* forceNewSession= */ false);
    }

    private void launchAnotherTabbedCct(@Nullable String url) {
        if (isFinishing() || isDestroyed()) return;
        String targetUrl = !TextUtils.isEmpty(url) ? url : mEditUrl.getText().toString();
        launchCct(
                targetUrl,
                mSharedPref.edit(),
                mLastStartActivityForResult,
                /* forceNewSession= */ true);
    }

    private void launchCct(
            String url,
            SharedPreferences.Editor editor,
            boolean startActivityForResult,
            boolean forceNewSession) {
        url = mayPrependUrl(url);
        CustomTabsSession session =
                forceNewSession
                        ? (sClient != null ? sClient.newSession(new NavigationCallback()) : null)
                        : getSession();
        CustomTabsIntent.Builder builder = new CustomTabsIntent.Builder(session);
        prepareMenuItems(builder);
        handleContextualMenuItems(builder);
        if (mEnabledTabbedCctCheckbox.isChecked()) {
            prepareTabbedCctActionButton(this, builder, url);
        } else {
            if (mShowActionButtonCheckbox.isChecked()) {
                prepareActionButton(builder);
            }
            if (mShowAdditionalActionButtonCheckbox.isChecked()) {
                addToolbarItem(builder, 0);
            }
        }
        boolean isPcct = mCctType.equals(CCT_OPTION_PARTIAL);
        prepareAesthetics(builder, isPcct);

        // @CloseButtonPosition
        int closeButtonPosition =
                mCloseButtonPositionToggle.getCheckedButtonId() == R.id.end_button
                        ? CustomTabsIntent.CLOSE_BUTTON_POSITION_END
                        : CustomTabsIntent.CLOSE_BUTTON_POSITION_START;
        int sideSheetPosition =
                mSideSheetPositionToggle.getCheckedButtonId() == R.id.side_sheet_end_button
                        ? ACTIVITY_SIDE_SHEET_POSITION_END
                        : ACTIVITY_SIDE_SHEET_POSITION_START;
        int decorationType = ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW;
        if (mDecorationType.getCheckedButtonId() == R.id.decoration_type_divider_button) {
            decorationType = ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER;
        } else if (mDecorationType.getCheckedButtonId() == R.id.decoration_type_none_button) {
            decorationType = ACTIVITY_SIDE_SHEET_DECORATION_TYPE_NONE;
        }

        if (mShareIdentityCheckbox.isChecked()) builder.setShareIdentityEnabled(true);
        if (!mShowCloseButtonCheckbox.isChecked()) builder.setCloseButtonEnabled(false);
        if (mSendToExternalAppCheckbox.isChecked()) {
            builder.setSendToExternalDefaultHandlerEnabled(true);
        }

        if (mEphemeralCctCheckbox.isChecked()
                && (mCctType.equals(CCT_OPTION_REGULAR) || mCctType.equals(CCT_OPTION_PARTIAL))) {
            builder.setEphemeralBrowsingEnabled(true);
        }

        if (mInitialIntentCanLeaveBrowser.isChecked()) {
            builder.setInitialNavigationAllowedToLeaveBrowser(true);
        }

        CustomTabsIntent customTabsIntent;
        editor.putString(SHARED_PREF_CCT, mCctType);

        if (isPcct) {
            int pcctInitialWidthPx = mPcctInitialWidthSlider.getProgress();
            if (pcctInitialWidthPx != 0) {
                builder.setInitialActivityWidthPx(pcctInitialWidthPx);
            }

            int pcctBreakpointDp = mPcctBreakpointSlider.getProgress();
            if (pcctBreakpointDp != 0) {
                builder.setActivitySideSheetBreakpointDp(pcctBreakpointDp);
            }

            builder.setBackgroundInteractionEnabled(mBackgroundInteractCheckbox.isChecked());

            customTabsIntent = builder.build();
            int toolbarCornerRadiusDp = mToolbarCornerRadiusSlider.getProgress();
            customTabsIntent.intent.putExtra(EXTRA_CLOSE_BUTTON_POSITION, closeButtonPosition);
            customTabsIntent.intent.putExtra(EXTRA_TOOLBAR_CORNER_RADIUS_DP, toolbarCornerRadiusDp);
            int pcctInitialHeightPx = mPcctInitialHeightSlider.getProgress();
            if (pcctInitialHeightPx != 0) {
                customTabsIntent.intent.putExtra(
                        EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, pcctInitialHeightPx);
            }

            if (mSideSheetMaxButtonCheckbox.isChecked()) {
                customTabsIntent.intent.putExtra(
                        EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION, true);
            }

            if (!mPcctHeightResizableCheckbox.isChecked()) {
                customTabsIntent.intent.putExtra(
                        EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR, ACTIVITY_HEIGHT_FIXED);
            }
            if (mSideSheetRoundedCornerCheckbox.isChecked()) {
                customTabsIntent.intent.putExtra(
                        EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION,
                        ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_TOP);
            }
            if (mContentScrollCheckbox.isChecked()) {
                customTabsIntent.intent.putExtra(EXTRA_ACTIVITY_SCROLL_CONTENT_RESIZE, true);
            }
            customTabsIntent.intent.putExtra(EXTRA_ACTIVITY_SIDE_SHEET_POSITION, sideSheetPosition);
            customTabsIntent.intent.putExtra(
                    EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE, decorationType);
        } else {
            int bottomBarType = getBottomBarTypeFromToggle();
            if (bottomBarType == BottomBarManager.BOTTOM_BAR_ITEMS) {
                addBottomToolbarItems(builder);
            } else if (bottomBarType != BottomBarManager.BOTTOM_BAR_NONE) {
                prepareBottombar(builder, bottomBarType);
                Intent broadcastIntent = new Intent(this, BottomBarManager.SwipeUpReceiver.class);
                PendingIntent pi =
                        PendingIntent.getBroadcast(
                                this, 0, broadcastIntent, PendingIntent.FLAG_MUTABLE);
                builder.setSecondaryToolbarSwipeUpGesture(pi);
            }
            customTabsIntent = builder.build();
            if (bottomBarType == BottomBarManager.BOTTOM_BAR_ITEMS) {
                customTabsIntent.intent.putExtra(CustomTabsIntent.EXTRA_TINT_ACTION_BUTTON, true);
            }
            if (!forceNewSession && mUseSeparateTaskCheckbox.isChecked()) {
                customTabsIntent.intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            }
            customTabsIntent.intent.putExtra(
                    "com.google.android.apps.chrome.EXTRA_OPEN_NEW_INCOGNITO_TAB",
                    mCctType.equals(CCT_OPTION_INCOGNITO));

            customTabsIntent.intent.putExtra(EXTRA_CLOSE_BUTTON_POSITION, closeButtonPosition);
        }

        CheckBox bgAlpha = findViewById(R.id.bgalpha_checkbox);
        if (bgAlpha.isChecked()) {
            EditText bgAlphaText = findViewById(R.id.bgalpha_text);
            int bgColor = Color.parseColor(bgAlphaText.getText().toString());
            customTabsIntent.intent.putExtra(EXTRA_TRANSLUCENT_BACKGROUND, bgColor);
        }
        if (mEnabledTabbedCctCheckbox.isChecked()) {
            customTabsIntent.intent.putExtra(EXTRA_TABBED_CCT_ACCOUNT_ID, "default_account");
        }
        if (mCctType.equals(CCT_OPTION_AUTHTAB)) {
            launchAuthTab(url);
            editor.putString(SHARED_PREF_CUSTOM_SCHEME, mCustomScheme);
        } else if (startActivityForResult) {
            if (!TextUtils.isEmpty(mPackageNameToBind)) {
                customTabsIntent.intent.setPackage(mPackageNameToBind);
            }
            customTabsIntent.intent.setData(Uri.parse(url));
            startActivityForResult(customTabsIntent.intent, 0);
        } else {
            configSessionConnection(session, customTabsIntent);
            customTabsIntent.launchUrl(this, Uri.parse(url));
        }

        editor.putInt(SHARED_PREF_HEIGHT, mPcctInitialHeightSlider.getProgress());
        editor.putInt(SHARED_PREF_WIDTH, mPcctInitialWidthSlider.getProgress());
        editor.putInt(SHARED_PREF_BREAKPOINT, mPcctBreakpointSlider.getProgress());
        editor.putInt(SHARED_PREF_PROGRESS, mToolbarCornerRadiusSlider.getProgress());
        editor.putInt(SHARED_PREF_BOTTOM_TOOLBAR, getBottomBarTypeFromToggle());
        editor.putInt(SHARED_PREF_CLOSE_POSITION, closeButtonPosition);
        editor.putInt(SHARED_PREF_SIDE_SHEET_POSITION, sideSheetPosition);
        editor.putInt(
                SHARED_PREF_HEIGHT_RESIZABLE,
                mPcctHeightResizableCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_SIDE_SHEET_MAX_BUTTON,
                mSideSheetMaxButtonCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_SIDE_SHEET_ROUNDED_CORNER,
                mSideSheetRoundedCornerCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_SHOW_ACTION_BUTTON,
                mShowActionButtonCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_SHOW_ADDITIONAL_ACTION_BUTTON,
                mShowAdditionalActionButtonCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_SHOW_CLOSE_BUTTON,
                mShowCloseButtonCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_EPHEMERAL_BROWSING,
                mEphemeralCctCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_USE_SEPARATE_TASK_BUTTON,
                mUseSeparateTaskCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_IMAGE_CONTEXTUAL_MENU_ITEM_BUTTON,
                mImageContextualMenuItemCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_ADDITIONAL_IMAGE_CONTEXTUAL_MENU_ITEM_BUTTON,
                mAdditionalImageContextualMenuItemCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_LINK_CONTEXTUAL_MENU_ITEM_BUTTON,
                mLinkContextualMenuItemCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_ADDITIONAL_LINK_CONTEXTUAL_MENU_ITEM_BUTTON,
                mAdditionalLinkContextualMenuItemCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_OVERFLOW_CONTEXTUAL_MENU_ITEM_BUTTON,
                mOverflowContextualMenuItemCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_CAN_LEAVE,
                mInitialIntentCanLeaveBrowser.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(
                SHARED_PREF_ENABLED_TABBED_CCT,
                mEnabledTabbedCctCheckbox.isChecked() ? CHECKED : UNCHECKED);
        editor.putInt(SHARED_PREF_DECORATION, decorationType);
        editor.apply();
    }

    private void launchAuthTab(String url) {
        int colorScheme = getColorSchemeFromButton(null);
        int closeButton = mCloseButtonIcon.getCheckedButtonId();
        @DrawableRes int closeIconId;
        if (closeButton == R.id.check_button) {
            closeIconId = R.drawable.baseline_check_white;
        } else if (closeButton == R.id.back_button) {
            closeIconId = R.drawable.ic_arrow_back;
        } else {
            closeIconId = R.drawable.baseline_close_white;
        }
        Bitmap closeIcon = BitmapFactory.decodeResource(getResources(), closeIconId);
        var intentBuilder =
                new AuthTabIntent.Builder()
                        .setColorScheme(colorScheme)
                        .setCloseButtonIcon(closeIcon)
                        .setEphemeralBrowsingEnabled(mEphemeralCctCheckbox.isChecked());
        AuthTabColorSchemeParams defaultColorParams = mDefaultColorConfig.buildAuthTabParams();
        if (defaultColorParams != null) {
            intentBuilder.setDefaultColorSchemeParams(defaultColorParams);
        }
        AuthTabColorSchemeParams lightColorParams = mLightColorConfig.buildAuthTabParams();
        if (lightColorParams != null) {
            intentBuilder.setColorSchemeParams(
                    CustomTabsIntent.COLOR_SCHEME_LIGHT, lightColorParams);
        }
        AuthTabColorSchemeParams darkColorParams = mDarkColorConfig.buildAuthTabParams();
        if (darkColorParams != null) {
            intentBuilder.setColorSchemeParams(CustomTabsIntent.COLOR_SCHEME_DARK, darkColorParams);
        }
        var authSession = getAuthSession();
        if (authSession != null) {
            intentBuilder.setSession(authSession);
        }
        var authIntent = intentBuilder.build();
        authIntent.intent.setPackage(mPackageNameToBind);
        String scheme = ((EditText) findViewById(R.id.custom_scheme)).getText().toString();
        if (TextUtils.isEmpty(scheme)) {
            String message = getResources().getString(R.string.missing_scheme);
            Toast.makeText(this, message, Toast.LENGTH_SHORT).show();
            return;
        }
        authIntent.launch(mLauncher, Uri.parse(url), scheme);
        mCustomScheme = scheme;
    }

    private String mayPrependUrl(String url) {
        if (!URLUtil.isValidUrl(url)) {
            url = "https://" + url;
        }

        return url;
    }

    private void prepareAesthetics(CustomTabsIntent.Builder builder, boolean isPcct) {
        SharedPreferences.Editor editor = mSharedPref.edit();
        boolean urlHiding = mUrlHidingCheckbox.isChecked();
        if (urlHiding) {
            editor.putInt(SHARED_PREF_URL_HIDING, CHECKED);
        } else {
            editor.putInt(SHARED_PREF_URL_HIDING, UNCHECKED);
        }
        boolean backgroundInteract = mBackgroundInteractCheckbox.isChecked();
        if (backgroundInteract) {
            editor.putInt(SHARED_PREF_BACKGROUND_INTERACT, CHECKED);
        } else {
            editor.putInt(SHARED_PREF_BACKGROUND_INTERACT, UNCHECKED);
        }
        boolean showTitle = mShowTitleCheckbox.isChecked();
        if (showTitle) {
            editor.putInt(SHARED_PREF_SHOW_TITLE, CHECKED);
        } else {
            editor.putInt(SHARED_PREF_SHOW_TITLE, UNCHECKED);
        }
        int closeButton = mCloseButtonIcon.getCheckedButtonId();
        int colorScheme = getColorSchemeFromButton(editor);
        int shareState = getShareStateFromButton(editor);
        int openInBrowserState = getOpenInBrowserStateFromToggle(editor);
        if (!CCT_OPTION_AUTHTAB.equals(mCctType)) {
            CustomTabColorSchemeParams defaultColorParams =
                    mDefaultColorConfig.buildCustomTabParams();
            if (defaultColorParams != null) {
                builder.setDefaultColorSchemeParams(defaultColorParams);
            }
            CustomTabColorSchemeParams lightColorParams = mLightColorConfig.buildCustomTabParams();
            if (lightColorParams != null) {
                builder.setColorSchemeParams(CustomTabsIntent.COLOR_SCHEME_LIGHT, lightColorParams);
            }
            CustomTabColorSchemeParams darkColorParams = mDarkColorConfig.buildCustomTabParams();
            if (darkColorParams != null) {
                builder.setColorSchemeParams(CustomTabsIntent.COLOR_SCHEME_DARK, darkColorParams);
            }
        }
        mDefaultColorConfig.savePreferences(editor);
        mLightColorConfig.savePreferences(editor);
        mDarkColorConfig.savePreferences(editor);
        builder.setShowTitle(showTitle)
                .setColorScheme(colorScheme)
                .setUrlBarHidingEnabled(urlHiding);
        builder.setShareState(shareState);
        builder.setOpenInBrowserButtonState(openInBrowserState);
        if (isPcct) {
            builder.setStartAnimations(this, R.anim.slide_in_up, R.anim.slide_out_bottom);
            builder.setExitAnimations(this, R.anim.slide_in_bottom, R.anim.slide_out_up);
        } else {
            builder.setStartAnimations(this, R.anim.slide_in_right, R.anim.slide_out_left);
            builder.setExitAnimations(this, R.anim.slide_in_left, R.anim.slide_out_right);
        }
        if (closeButton == R.id.check_button) {
            builder.setCloseButtonIcon(
                    BitmapFactory.decodeResource(getResources(), R.drawable.baseline_check_white));
            editor.putInt(SHARED_PREF_CLOSE_ICON, CLOSE_ICON_CHECK);
        } else if (closeButton == R.id.back_button) {
            builder.setCloseButtonIcon(
                    BitmapFactory.decodeResource(getResources(), R.drawable.ic_arrow_back));
            editor.putInt(SHARED_PREF_CLOSE_ICON, CLOSE_ICON_BACK);
        } else {
            builder.setCloseButtonIcon(
                    BitmapFactory.decodeResource(getResources(), R.drawable.baseline_close_white));
            editor.putInt(SHARED_PREF_CLOSE_ICON, CLOSE_ICON_X);
        }
        editor.apply();
    }

    private int getColorSchemeFromButton(SharedPreferences.Editor editor) {
        int colorScheme = CustomTabsIntent.COLOR_SCHEME_SYSTEM;
        if (mThemeButton.getCheckedButtonId() == R.id.light_button) {
            colorScheme = CustomTabsIntent.COLOR_SCHEME_LIGHT;
        } else if (mThemeButton.getCheckedButtonId() == R.id.dark_button) {
            colorScheme = CustomTabsIntent.COLOR_SCHEME_DARK;
        }
        if (editor != null) {
            editor.putInt(SHARED_PREF_THEME, colorScheme);
        }
        return colorScheme;
    }

    private int getShareStateFromButton(SharedPreferences.Editor editor) {
        int shareState = SHARE_STATE_DEFAULT;
        if (mShareStateButton.getCheckedButtonId() == R.id.share_state_on_button) {
            shareState = SHARE_STATE_ON;
        } else if (mShareStateButton.getCheckedButtonId() == R.id.share_state_off_button) {
            shareState = SHARE_STATE_OFF;
        }
        if (editor != null) {
            editor.putInt(SHARED_PREF_SHARE_STATE, shareState);
        }
        return shareState;
    }

    private int getOpenInBrowserStateFromToggle(SharedPreferences.Editor editor) {
        int openInBrowserState;
        int checkedButtonId = mOpenInBrowserToggle.getCheckedButtonId();

        if (checkedButtonId == R.id.open_in_browser_on_button) {
            openInBrowserState = OPEN_IN_BROWSER_STATE_ON;
        } else if (checkedButtonId == R.id.open_in_browser_off_button) {
            openInBrowserState = OPEN_IN_BROWSER_STATE_OFF;
        } else {
            // This handles the default case, including R.id.open_in_browser_default_button
            // or any other unexpected button ID.
            openInBrowserState = OPEN_IN_BROWSER_STATE_DEFAULT;
        }
        if (editor != null) {
            editor.putInt(SHARED_PREF_OPEN_IN_BROWSER_STATE, openInBrowserState);
        }
        return openInBrowserState;
    }

    private void prepareMenuItems(CustomTabsIntent.Builder builder) {
        Intent menuIntent = new Intent();
        menuIntent.setClass(getApplicationContext(), this.getClass());
        // Optional animation configuration when the user clicks menu items.
        Bundle menuBundle =
                ActivityOptions.makeCustomAnimation(
                                this, android.R.anim.slide_in_left, android.R.anim.slide_out_right)
                        .toBundle();
        PendingIntent pi =
                PendingIntent.getActivity(
                        getApplicationContext(),
                        0,
                        menuIntent,
                        PendingIntent.FLAG_MUTABLE,
                        menuBundle);
        builder.addMenuItem("Menu entry 1", pi);
    }

    private void prepareActionButton(CustomTabsIntent.Builder builder) {
        // An example intent that sends an email.
        Intent actionIntent = new Intent(Intent.ACTION_SEND);
        actionIntent.setType("*/*");
        actionIntent.putExtra(Intent.EXTRA_EMAIL, "example@example.com");
        actionIntent.putExtra(Intent.EXTRA_SUBJECT, "example");
        PendingIntent pi =
                PendingIntent.getActivity(this, 0, actionIntent, PendingIntent.FLAG_IMMUTABLE);
        Bitmap icon = BitmapFactory.decodeResource(getResources(), R.drawable.baseline_send_white);
        builder.setActionButton(icon, "send email", pi, true);
    }

    /** BroadcastReceiver that launches a new Custom Tab on top of the current task. */
    public static class NewCctReceiver extends BroadcastReceiver {
        static final String EXTRA_URL = "extra_url";

        @Override
        public void onReceive(Context context, Intent intent) {
            MainActivity activity = sCurrentActivity != null ? sCurrentActivity.get() : null;
            if (activity == null) return;
            String url = intent != null ? intent.getStringExtra(EXTRA_URL) : null;
            activity.launchAnotherTabbedCct(url);
        }
    }

    private static void prepareTabbedCctActionButton(
            Context context, CustomTabsIntent.Builder builder, String url) {
        Intent intent = new Intent(context, NewCctReceiver.class);
        intent.putExtra(NewCctReceiver.EXTRA_URL, url);
        PendingIntent pi =
                PendingIntent.getBroadcast(
                        context,
                        sNextRequestCode++,
                        intent,
                        PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Drawable drawable = ContextCompat.getDrawable(context, R.drawable.tab);
        int iconSizePx = Math.round(36 * context.getResources().getDisplayMetrics().density);
        Bitmap icon = Bitmap.createBitmap(iconSizePx, iconSizePx, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(icon);
        drawable.setBounds(0, 0, canvas.getWidth(), canvas.getHeight());
        drawable.draw(canvas);
        builder.setActionButton(icon, "Open another CCT", pi, true);
    }

    private void addToolbarItem(CustomTabsIntent.Builder builder, int id) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.example.com/item1"));
        PendingIntent pi = PendingIntent.getActivity(this, 0, intent, PendingIntent.FLAG_IMMUTABLE);
        Bitmap firstIcon =
                BitmapFactory.decodeResource(getResources(), R.drawable.baseline_check_white);
        builder.addToolbarItem(id, firstIcon, "View Item 1", pi);
    }

    private void addBottomToolbarItems(CustomTabsIntent.Builder builder) {
        int[] icons = {
            R.drawable.baseline_check_white, R.drawable.ic_share, R.drawable.baseline_send_white,
        };
        String[] descriptions = {"Item 1", "Item 2", "Item 3"};
        for (int i = 0; i < icons.length; i++) {
            Intent intent =
                    new Intent(
                            Intent.ACTION_VIEW,
                            Uri.parse("https://www.example.com/item" + (i + 1)));
            PendingIntent pi =
                    PendingIntent.getActivity(
                            this, sNextRequestCode++, intent, PendingIntent.FLAG_IMMUTABLE);
            Bitmap icon = BitmapFactory.decodeResource(getResources(), icons[i]);
            builder.addToolbarItem(i + 1, icon, descriptions[i], pi);
        }
    }

    private void initializeBottomToolbarToggle() {
        mBottomToolbarToggle = findViewById(R.id.bottom_toolbar_toggle);
        int bottomBarType =
                mSharedPref.getInt(SHARED_PREF_BOTTOM_TOOLBAR, BottomBarManager.BOTTOM_BAR_NONE);
        int buttonId =
                switch (bottomBarType) {
                    case BottomBarManager.BOTTOM_BAR_MEDIA -> R.id.bottom_toolbar_media_button;
                    case BottomBarManager.BOTTOM_BAR_COMPACT -> R.id.bottom_toolbar_compact_button;
                    case BottomBarManager.BOTTOM_BAR_ITEMS -> R.id.bottom_toolbar_items_button;
                    default -> R.id.bottom_toolbar_none_button;
                };
        mBottomToolbarToggle.check(buttonId);
    }

    private int getBottomBarTypeFromToggle() {
        int checkedId = mBottomToolbarToggle.getCheckedButtonId();
        if (checkedId == R.id.bottom_toolbar_media_button) {
            return BottomBarManager.BOTTOM_BAR_MEDIA;
        } else if (checkedId == R.id.bottom_toolbar_compact_button) {
            return BottomBarManager.BOTTOM_BAR_COMPACT;
        } else if (checkedId == R.id.bottom_toolbar_items_button) {
            return BottomBarManager.BOTTOM_BAR_ITEMS;
        }
        return BottomBarManager.BOTTOM_BAR_NONE;
    }

    private void prepareBottombar(CustomTabsIntent.Builder builder, int bottomBarType) {
        BottomBarManager.setMediaPlayer(mMediaPlayer);
        Intent broadcastIntent = new Intent(this, BottomBarManager.class);
        PendingIntent pi =
                PendingIntent.getBroadcast(this, 0, broadcastIntent, PendingIntent.FLAG_MUTABLE);
        builder.setSecondaryToolbarViews(
                BottomBarManager.createRemoteViewsForType(this, bottomBarType),
                BottomBarManager.getClickableIDsForType(bottomBarType),
                pi);
    }

    private void configSessionConnection(
            CustomTabsSession session, CustomTabsIntent customTabsIntent) {
        if (session != null) {
            CustomTabsHelper.addKeepAliveExtra(this, customTabsIntent.intent);
        } else {
            if (!TextUtils.isEmpty(mPackageNameToBind)) {
                customTabsIntent.intent.setPackage(mPackageNameToBind);
            }
        }
    }

    private void handleContextualMenuItems(CustomTabsIntent.Builder builder) {
        addMenuItemIfChecked(
                builder,
                mImageContextualMenuItemCheckbox,
                ContextualMenuItemReceiver.ACTION_IMAGE_ITEM_CLICKED,
                101,
                1,
                "Image contextual menu item",
                CONTENT_TARGET_TYPE_IMAGE);

        addMenuItemIfChecked(
                builder,
                mAdditionalImageContextualMenuItemCheckbox,
                ContextualMenuItemReceiver.ACTION_IMAGE_ITEM_CLICKED,
                102,
                2,
                "Additional image contextual menu item",
                CONTENT_TARGET_TYPE_IMAGE);

        addMenuItemIfChecked(
                builder,
                mLinkContextualMenuItemCheckbox,
                ContextualMenuItemReceiver.ACTION_LINK_ITEM_CLICKED,
                201,
                3,
                "Link contextual menu item",
                CONTENT_TARGET_TYPE_LINK);

        addMenuItemIfChecked(
                builder,
                mAdditionalLinkContextualMenuItemCheckbox,
                ContextualMenuItemReceiver.ACTION_LINK_ITEM_CLICKED,
                202,
                4,
                "Additional link contextual menu item",
                CONTENT_TARGET_TYPE_LINK);

        addMenuItemIfChecked(
                builder,
                mOverflowContextualMenuItemCheckbox,
                ContextualMenuItemReceiver.ACTION_IMAGE_ITEM_CLICKED,
                301,
                5,
                "Overflow contextual menu item",
                CONTENT_TARGET_TYPE_IMAGE);
    }

    /**
     * A helper method to create and add a CustomContentAction to the builder if the corresponding
     * checkbox is checked.
     *
     * @param builder The CustomTabsIntent.Builder to add the action to.
     * @param checkbox The CheckBox to check for state.
     * @param action The Intent action string.
     * @param requestCode A unique request code for the PendingIntent.
     * @param actionId A unique ID for the CustomContentAction.
     * @param description The user-visible description of the menu item.
     * @param targetType The type of content this action targets (e.g., image or link).
     */
    private void addMenuItemIfChecked(
            CustomTabsIntent.Builder builder,
            CheckBox checkbox,
            String action,
            int requestCode,
            int actionId,
            String description,
            @CustomTabsIntent.ContentTargetType int targetType) {

        if (checkbox.isChecked()) {
            Intent contextualMenuItemIntent = new Intent(this, ContextualMenuItemReceiver.class);
            contextualMenuItemIntent.setAction(action);

            PendingIntent pi =
                    PendingIntent.getBroadcast(
                            this,
                            requestCode,
                            contextualMenuItemIntent,
                            PendingIntent.FLAG_MUTABLE);

            CustomContentAction cca =
                    new CustomContentAction.Builder(actionId, description, pi, targetType).build();

            builder.addCustomContentAction(cca);
        }
    }

    @Override
    public void onServiceConnected(CustomTabsClient client) {
        sClient = client;
        mConnectButton.setEnabled(false);
        mWarmupButton.setEnabled(true);
        mDisconnectButton.setEnabled(true);
        mMayLaunchButton.setEnabled(true);
        try {
            if (getSession().isEngagementSignalsApiAvailable(Bundle.EMPTY)) {
                mEngagementSignalsButton.setEnabled(true);
            }
        } catch (RemoteException e) {
            Log.w(TAG, "The Service died while responding to the request.", e);
        } catch (UnsupportedOperationException e) {
            Log.w(TAG, "Engagement Signals API isn't supported by the browser.", e);
        }
    }

    @Override
    public void onServiceDisconnected() {
        mConnectButton.setEnabled(true);
        mWarmupButton.setEnabled(false);
        mMayLaunchButton.setEnabled(false);
        mEngagementSignalsButton.setEnabled(false);
        sClient = null;
    }

    private @Px int getMaximumPossibleSizePx() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowMetrics windowMetrics = getWindowManager().getCurrentWindowMetrics();
            Insets navbarInsets =
                    windowMetrics
                            .getWindowInsets()
                            .getInsets(
                                    WindowInsets.Type.navigationBars()
                                            | WindowInsets.Type.displayCutout());
            int navbarWidth = navbarInsets.left + navbarInsets.right;
            Rect windowBounds = getWindowManager().getCurrentWindowMetrics().getBounds();
            int width = windowBounds.width() - navbarWidth;
            int height = windowMetrics.getBounds().height();
            return Math.max(width, height);
        } else {
            Display display = getWindowManager().getDefaultDisplay();
            Point size = new Point();
            display.getSize(size);
            int width = size.x;

            DisplayMetrics displayMetrics = new DisplayMetrics();
            if (isInMultiWindowMode()) {
                display.getMetrics(displayMetrics);
            } else {
                display.getRealMetrics(displayMetrics);
            }
            int height = displayMetrics.heightPixels;
            return Math.max(width, height);
        }
    }
}
