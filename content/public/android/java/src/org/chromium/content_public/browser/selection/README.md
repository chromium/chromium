# Android selection menu code

Overview of the Android text selection menu architecture in `content/`, covering
where code lives, how menus are structured and displayed, notable features, and
how to add new menu items. This document focuses on the selection menu; the
selection directories also contain non-menu selection code such as touch
handles, magnifier classes (`Magnifier*`), `SelectionIndicesConverter`, and
`SelectAroundCaretResult`.

[TOC]

## Background

"Selection menu" typically refers to the menu that shows utility actions when
text is highlighted. Because the code is shared, the term also refers to the
menu shown without an active selection, which can display items such as paste or
autofill at a caret.

Android displays the selection menu in one of two ways:

*   **Floating menu:** Appears above or below the selection. It is also called
    the action mode or action menu because the relevant platform APIs use the
    `ActionMode` prefix.
*   **Dropdown menu:** Looks and behaves like a right-click menu on desktop
    Chrome. It is anchored at a point and shows a list of options with optional
    flyout submenus.

## Where code lives

### Core `content/` directories

*   **Public Java API:** [`content_public/browser/selection/`][public-selection]
    — Java classes exposed to higher Chromium layers, such as embedders.
*   **Internal Java implementation:**
    [`content/browser/selection/`][internal-selection] — Implementations of the
    public classes used internally in the `content/` layer.
*   **Native C++ and JNI:**
    [`content/browser/android/selection/`][cpp-selection] — C++ code related to
    selection, including JNI counterparts to the Java classes above.

### Related files and tests

*   **Shared constants:** [`SelectionActionMenuClientWrapper.java`][wrapper] —
    Defines `DefaultItem` and `MenuType` in `//base`.
*   **Native dropdown delegate:** [`selection_popup_delegate.h`][popup-delegate]
    — Public C++ interface for supplying extra dropdown menu items.
*   **Resource IDs:** [`ids.xml`][selection-ids] — Menu item and group IDs.
*   **Tests:** Robolectric/JUnit tests in [`junit/.../selection/`][junit-tests]
    and instrumentation tests in
    [`ContentTextSelectionTest.java`][instrumentation-tests].

[public-selection]: /content/public/android/java/src/org/chromium/content_public/browser/selection/
[internal-selection]: /content/public/android/java/src/org/chromium/content/browser/selection/
[cpp-selection]: /content/browser/android/selection/
[wrapper]: /base/android/java/src/org/chromium/base/SelectionActionMenuClientWrapper.java
[selection-ids]: /content/public/android/java/res/values/ids.xml
[junit-tests]: /content/public/android/junit/src/org/chromium/content/browser/selection/
[instrumentation-tests]: /content/public/android/javatests/src/org/chromium/content/browser/ContentTextSelectionTest.java

## Menu structure

Both floating and dropdown menus are split into the following logical sections.
In dropdown menus, a divider may be shown between each section:

*   **Primary assist items:** The most likely action as determined by the
    `SelectionClient`. There may be more than one primary assist item in rare
    cases.
*   **Default items:** General-utility items that apply in most cases, such as
    "Copy", "Paste", and "Select all".
*   **Secondary assist items:** Other items returned by the `SelectionClient`'s
    classification, ordered from most helpful to least helpful.
*   **Text processing items:** Items that launch activities capable of handling
    the `PROCESS_TEXT` intent. These come from other apps on the device and
    depend on the host app's ability to enumerate matching activities.

While the sections above describe the menu as seen by a user,
`SelectionMenuItem` (the data class for an individual item) also has a `groupId`
field. An item's `groupId` **does not** determine its visual section; only its
`order` determines which section it belongs to. Instead, `groupId` acts as
metadata identifying the source of the item and is used for:

*   Click dispatch in `SelectionPopupControllerImpl#handleMenuItemClick`.
*   Clearing previously added groups in
    `SelectActionMenuHelper.removeAllAddedGroupsFromMenu`.
*   Showing icons for secondary assist items, which require
    `android.R.id.textAssist` as their `groupId` due to Android framework
    behavior.

## Life of a selection menu

```text
Blink (ShowContextMenu)
  -> C++ SelectionPopupController::ShowSelectionMenu
    -> Java SelectionPopupControllerImpl
         |-- SelectionClient (text classification; optional)
         |-- SelectActionMenuHelper -> PendingSelectionMenu
         |-- Floating: ActionMode (via ActionModeCallback)
         `-- Dropdown: SelectionDropdownMenuDelegate#show
```

1.  **Signal from Blink:** The signal to initiate a selection menu originates in
    Blink, which invokes `ShowContextMenu` (defined in
    [`frame.mojom`][frame-mojom]) when the user requests a context menu. This
    IPC covers more than selection menus (for example, hyperlink menus), and
    eventually calls `ShowSelectionMenu` in
    [`selection_popup_controller.h`][native-controller], which delegates to its
    Java counterpart.

2.  **`SelectionPopupController`:** `SelectionPopupController` (implemented by
    `SelectionPopupControllerImpl`) acts as the central controller and
    coordinator for creating the selection menu and handing it off for display.

    *   It first checks whether the selection menu is valid and selects a menu
        type (floating or dropdown) based on factors such as screen size and
        input source (mouse or touch). See also
        [Text classification](#text-classification) and
        [Selection menu caching](#selection-menu-caching).
    *   Execution then splits by menu type into
        `SelectionPopupControllerImpl#showActionModeOrClearOnFailure` or
        `SelectionPopupControllerImpl#createAndShowDropdownMenu`.
    *   Both branches (indirectly via `onPrepareActionMode` for floating) call
        `getPendingSelectionMenu` to get or create a `PendingSelectionMenu`,
        which is a menu-type-agnostic representation of a menu waiting to be
        shown.
    *   `SelectionPopupControllerImpl` uses the static utility class
        `SelectActionMenuHelper` to populate the `PendingSelectionMenu`, which
        is then used to show the correct items either via `ActionMode`
        (floating) or `SelectionDropdownMenuDelegate` (dropdown).

3.  **Handoff:**

    *   **`ActionMode`:** The OS orchestrates `ActionMode` and calls three key
        lifecycle callbacks: `onCreateActionMode`, `onPrepareActionMode`, and
        `onDestroyActionMode`. Embedders typically implement these and register
        them via `SelectionPopupController#setActionModeCallback`.
        `SelectionPopupControllerImpl` implements `ActionModeCallbackHelper`,
        which an `ActionModeCallback` can use to reuse helper logic in
        `SelectionPopupControllerImpl`.

        The `onPrepareActionMode` callback receives a `Menu` object that
        `SelectionPopupControllerImpl` populates with the `PendingSelectionMenu`
        contents. `ActionMode` then displays the menu to the user.

    *   **`SelectionDropdownMenuDelegate`:** Implementations of
        `SelectionDropdownMenuDelegate` define a `show` method that takes the
        menu items as a `ModelList` and renders them. This completely abstracts
        the process away from `SelectionPopupControllerImpl` and lets embedders
        customize menu presentation.

[frame-mojom]: /third_party/blink/public/mojom/frame/frame.mojom
[native-controller]: /content/browser/android/selection/selection_popup_controller.h

## Notable features

### Selection menu caching

The code currently caches the last menu shown. If the user selects the same text
again immediately, the code checks a number of conditions and, upon success, the
the same menu object as before is used. Caching has caused state synchronization
issues in the past; the `ContentFeatures.NO_SELECTION_MENU_CACHING`
(`kNoSelectionMenuCaching`) feature flag disables it to support per-platform
latency and memory analysis of cached versus uncached menus.

### Text classification

`SelectionPopupControllerImpl` delegates classification of selected text to the
`SelectionClient`, which may classify the text itself or use the Android
platform text classifier. In either case, it returns a list of actions for the
text. The primary action (for example, "Call" for a phone number) goes at the
start of the menu, and any secondary actions go into the secondary assist
section.

### OEM customization

Do not change existing `DefaultItem`, `MenuType` or `ItemGroupOffset` constants:
a platform API added in 2025 allows OEMs to customize WebView's selection menu
so that presentation remains consistent between native views and WebViews on the
device. For details on this API, see [SelectionActionMenuClient.java]. Part of
this API relies on these constants remaining the same over time.

[SelectionActionMenuClient.java]: https://cs.android.com/android/platform/superproject/+/android-latest-release:frameworks/base/core/java/android/webkit/SelectionActionMenuClient.java

## New additions to the menu

### Java delegate items (recommended)

Add new menu items via the `SelectionActionMenuDelegate` interface so features
can be enabled conditionally by embedder, feature flag, menu type or similar
criteria:

*   Return extra items from `getAdditionalMenuItems` with `groupId` set to
    `R.id.select_action_menu_delegate_items` so clicks route to
    `SelectionActionMenuDelegate#handleMenuItemClick`.
*   Prefer `SelectionMenuItem.Builder#setOrderAndCategory` over raw `setOrder`
    so item orders are clamped within their target section. Items with equal
    order preserve insertion order via a stable sort.
*   Update `canReuseCachedSelectionMenu` if the added items are dynamic or
    conditional.
*   Override `buildItem` to modify or filter existing default and
    text-processing items (assist items and items added by delegates do not pass
    through `buildItem`). The default implementation of `buildItem` removes
    disabled items. If a delegate override doesn't include this check, disabled
    items will appear in dropdown menus.

### Native dropdown-only items

For C++-backed extra items in dropdown menus (including flyout submenus),
implement `SelectionPopupDelegate::GetSelectionPopupExtraItems` in
[`selection_popup_delegate.h`][popup-delegate].

### New default items

To add a new core default item, add a constant to the `DefaultItem` `@IntDef`,
wire it into `SelectActionMenuHelper#addDefaultItems` and
`SelectionPopupControllerImpl#handleDefaultMenuItemClick`, and add it to
each implementation of `SelectionActionMenuDelegate` that overrides
`getDefaultMenuItemOrder` (including the default implementation).

Any delegate overriding `getDefaultMenuItemOrder(menuType)` with a hardcoded
array must also include new items or they'll be silently omitted. In WebView,
coordinate new values with Android's `SelectionActionMenuClient` API (see
[OEM customization](#oem-customization)); existing OEM clients will not return
newly added upstream-only items.

## See also

*   **Ownership and issue tracking:** Controlled by
    [`content/browser/selection/OWNERS`][selection-owners] (included by
    [`OWNERS`](OWNERS)) for Java, with parent fallback to
    [`content/public/android/OWNERS`][public-owners], and
    [`content/browser/android/OWNERS`][browser-owners] for C++ (see
    [`DIR_METADATA`][dir-metadata], component `Internals>Core`).
*   **Layering guidelines:** [Content API README][content-public-readme].

[selection-owners]: /content/public/android/java/src/org/chromium/content/browser/selection/OWNERS
[public-owners]: /content/public/android/OWNERS
[browser-owners]: /content/browser/android/OWNERS
[dir-metadata]: /content/public/android/DIR_METADATA
[content-public-readme]: /content/public/README.md
[popup-delegate]: /content/public/browser/android/selection_popup_delegate.h
