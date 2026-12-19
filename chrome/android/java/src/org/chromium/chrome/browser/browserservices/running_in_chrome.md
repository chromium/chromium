# Running in Chrome

When a Trusted Web Activity (TWA) is launched to Chrome, it it shares Chrome's
Profile and storage partition.
This means that if you're logged into a website in Chrome, you're logged into
that website in the Trusted Web Activity.
To give the users an understanding of how their data is used and shared, we
must inform them of this.
(The behaviour described here is carried out independently for each TWA the
user installs and runs.)

## Chrome before version 84

From Chrome 72 (when TWAs were launched) to Chrome 84, we informed the users by
showing them a "Running in Chrome" Infobar.
This Infobar would be shown to the users the first time they launched the TWA
and would persist until they dismissed it.

## Chrome since version 84

Developers found the previous behavior intrusive and annoying, reducing the
amount of the screen that shows the webpage.
The new behavior now depends on whether the user has notifications for Chrome
enabled.

### If notifications are enabled

The first time a user opens a TWA in Chrome, they will get a silent, high
priority notification informing them that their data is being shared.
If the user taps on the notification or dismisses it, they won't trigger this
behavior again.
If the user does not interact with the notification, the next time they open a
TWA, they will get a similar notification, except it will now be low priority.

### If notifications are not enabled

The first time a user opens a TWA in Chrome, they will see a Snackbar informing
them that their data is shared with Chrome.
If the user interacts with the Snackbar, it is gone for good, if they do not,
it returns the next time the TWA is launched.

A Snackbar is different from an Infobar (what was shown before Chrome 84) in that a
Snackbar will dismiss itself after some time (in this case, 7 seconds) whereas
an Infobar will not.

## Code

The `TrustedWebActivityDisclosureController` determines whether a disclosure should be shown (eg, 
checking if a disclosure has already been accepted).
This state is pushed into the `TrustedWebActivityModel`.

One of three View classes will then read from the `TrustedWebActivityModel`, depending on which UI 
is appropriate:

* The `DisclosureNotification` if notifications are enabled.
* The `DisclosureSnackbar` if notifications are not enabled.
* The `DisclosurePersistentSnackbar` containing the persistent fallback behavior.

The `DisclosureUiPicker` is responsible for choosing which View to instantiate.

## Ownership and bug routing

The `browserservices` tree splits bug routing between Custom Tabs and Trusted
Web Activities (TWAs) while keeping shared root ownership. Check the
referenced `DIR_METADATA`, `COMMON_METADATA`, and `OWNERS` files for the
authoritative lists.

1. **Root bug routing (`CustomTabs`):** Root `COMMON_METADATA` routes to
   `UI>Browser>Mobile>CustomTabs` (component `1457300`). Files directly in
   the root, `ui/`, and `ui/controller/` inherit this component so shared
   Custom Tabs and AuthTab code stays in `CustomTabs`.
2. **Subdirectory bug routing (`TrustedWebActivities`):** TWA,
   installed-webapp, Digital Goods, permission delegation, splashscreen, and
   disclosure view subdirectories override `DIR_METADATA` by mixing in
   `trustedwebactivityui/COMMON_METADATA`, which routes to
   `UI>Browser>Mobile>TrustedWebActivities` (component `1457354`). Existing
   matching subdirectories under `junit/` and `javatests/` use the same
   mixin.
3. **Code ownership (`OWNERS`):** Root `OWNERS` lists `dmurph@chromium.org`
   and adds `per-file` entries pointing to `customtabs/OWNERS` for shared
   Custom Tabs and AuthTab files. Because `file://` does not import `per-file`
   rules, `junit/.../browserservices/OWNERS` repeats those entries for matching
   unit tests.
4. **Related directory:** The sister directory
   `chrome/browser/android/browserservices/` routes to
   `UI>Browser>Mobile>TrustedWebActivities` (component `1457354`) via its
   root `DIR_METADATA`. Its `OWNERS` file imports the global owner via
   `file://` and defines its own `per-file` entries pointing to
   `customtabs/OWNERS` for shared intent data and origin verification classes.

## Links

* [Bug for the Running in Chrome v2 implementation.](https://crbug.com/40125323)
