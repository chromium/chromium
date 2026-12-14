# Feature Engagement

The Feature Engagement component provides a client-side backend for displaying
feature enlightenment or In-Product Help (IPH) with a clean and easy to use API
to be consumed by the UI frontend. The backend behaves as a black box and takes
input about user behavior. Whenever the frontend gives a trigger signal that
In-Product Help could be displayed, the backend will provide an answer to
whether it is appropriate to show it or not.

**Important Note for Desktop Developers:** This system is not used directly on
Desktop. Instead, use the [User Education](/components/user_education/README.md)
component. If you need to create UI that uses Feature Engagement outside of User
Education, please use
[NonIphPromo](/chrome/browser/feature_engagement/non_iph_promo.h)
rather than calling this system directly.

[TOC]

## Objectives

We often add new features, but some are hard to find. Both new and old features
could benefit from being surfaced for users that we believe would be the ones
who benefit the most. This has led to the effort of providing direct in-product
help to our end users that should be extremely context aware to maximize the
value of the new information.

Conceptually one could implement tracking whether In-Product Help should be
displayed or not through a single preference for whether it has been shown
before. However, that leads to a few issues that this component tries to solve:

*   Make showing In-Product Help context aware.
    *   If a user is continuously using a feature, there is no reason for Chrome
        to display In-Product Help for it.
    *   Other events might be required to have happened first that would make it
        more likely that the end user would be surprised and delighted when the
        In-Product Help in fact does show up.
        *   Example: Having seen the Chrome offline dino 10 times the last week,
            the user might be happier if they are informed that they can
            download web pages exactly as a page successfully loads.
*   Tackle interactions between different In-Product Help features.
    *   If other In-Product Help has been shown within the current session, we
        might not want to show a different one.
    *   Whether we have shown a particular In-Product Help or not might be a
        precondition for whether we should show a different one.
*   Users should be able to try out a feature on their own for some time before
    they see help.
    *   We should show In-Product Help only if they don't seem to use it, but we
        believe it would be helpful to them.
*   Share the same statistics framework across all of Chrome.
    *   Sharing a framework within Chrome makes it easier to track statistics
        and share queries about In-Product Help in a common way.
*   Make it simpler to add new In-Product Help for developers, but still
    enabling them to have a complex decision tree for when to show it.

## Overview

Each In-Product Help is called a feature in this documentation. Every feature
will have a few important things that are tracked, particularly whether the
In-Product Help has been displayed, whether the feature the IPH highlights has
been used, and whether any required preconditions have been met. All of these are
tracked within **daily buckets**. This tracking is done only **locally on the
device** itself.

The client-side backend is feature agnostic and has no special logic for any
specific features, but instead provides a generic API and uses a special
configuration format to control how often IPH should be shown for end users. The
configuration provides thresholds in the experiment params and compare these
numbers to the local state and can be specified either on the client side, or on
the server side.

Whenever the triggering condition for possibly showing IPH happens, the frontend
asks the backend whether it should display the IPH. The backend then compares
the current local state with the experiment params to see if they are within the
given thresholds. If they are, the frontend is informed that it should display
the IPH. The backend does not display any UI.

To ensure that there are not multiple IPHs displayed at the same time, the
frontend also needs to inform the backend whenever the IPH has been dismissed.

In addition, since each feature might have preconditions that must be met within
the time window configured for the experiment, the frontend needs to inform the
backend whenever such events happen.

To ensure that it is possible to know whether a feature has been used or not as
input to the algorithm to decide whether to show IPH and for tracking purposes,
the frontend needs to inform the backend whenever the feature has been used.

Lastly, some preconditions might require something to never have happened. The
first time a user has an IPH available, that will typically be true, since the
event just started being tracked so no interactions have been recorded yet. E.g.
if a precondition is "the user has never opened the menu", and this has not been
tracked before, the number of times that we have so far recorded that the
user has opened the menu is 0, even if that is a common action for the user.
Therefore, the framework supports requiring the IPH to have been available for a
certain amount of days before being applicable. With the opening of menu
scenario described above, we can configure the IPH to only be valid after the
IPH has been available for at least `N=14` days, before we say that the user has
never opened the menu.

The backend will track all the state in-memory and flush it to disk when
necessary to ensure the data is consistent across restarts of the application.
The time window for how long this data is stored is configurable per IPH.

All of the local tracking of data will happen per Chrome user profile.

## Developing a new In-Product Help Feature

### The Easy Way (Recommended)

We have a helper script that automates almost all of the boilerplate setup. It
will register your feature, add it to the required lists, and set up the basic
UMA configurations.

Just run:
```sh
python3 tools/feature_engagement/generate_iph_entry.py
```

It will prompt you for a feature name (e.g., `GoatTeleportation`), a
description, and whether you want to export to Java (choose yes if your IPH
is used on Android).

After it runs, you will still need to:
1.  Address the `TODO`s it left in `feature_configurations.cc` (and
`EventConstants.java` if you opted for Java export) to define your feature's
specific rules.
2.  Start using the tracker in your code to trigger the IPH (see [Using the
 tracker](#Using-the-feature_engagement_Tracker) below).
3.  Set up your field trial config.

### The Manual Way

If you prefer to do it by hand (or want to know what the script just did),
you need to:

*   [Declare your feature](#Declaring-your-feature) and make it available to the
    `feature_engagement::Tracker`.
*   [Start using the `feature_engagement::Tracker` class](#Using-the-feature_engagement_Tracker)
    by notifying about events, and checking whether In-Product Help should be
    displayed.
*   [Configure UMA](#Required-UMA-Changes).
*   [Add a field trial configuration](#field-trial-configuration).

### Declaring your feature

#### Naming

You need to create a `base::Feature` that represents your In-Product Help
feature, that enables the whole feature to be controlled server side. The name
of the constant should be of the form:

1.  `kIPH` prefix
2.  Your unique CamelCased name, for example `GoatTeleportation`.
3.  `Feature` variant (suffix).

The example listed above would end up as `kIPHGoatTeleportationFeature`.

The name member of the `base::Feature` struct should match the constant name,
and be on the form:

1.  `IPH_` prefix
2.  Your unique CamelCased name, for example `GoatTeleportation`.

#### Required Code Changes

> **NOTE:**
> The `generate_iph_entry.py` script handles all of these code changes for you.

There are also a few more places where the feature should be added, so overall
you would have to add it to the following places (all entries should be added
alphabetically within the appropriate `BUILDFLAG` block):

1.  `//components/feature_engagement/public/feature_constants.h`:

    ```c++
    FEATURE_CONSTANTS_DECLARE_FEATURE(kIPHGoatTeleportationFeature);
    ```

2.  `//components/feature_engagement/public/feature_constants.cc`:

    To find the option that fits best for your use case, please read the section
    [Configuring when to show In-Product Help](#Configuring-when-to-show-in-product-help)
    below. The section explains when to use client side, server side, or a mix
    of client side and server side configuration, and guidance on whether the
    feature should be enabled or disabled by default.

    For features configured only on the client side:

    ```c++
    BASE_FEATURE(kIPHGoatTeleportationFeature, "IPH_GoatTeleportation",
                 base::FEATURE_ENABLED_BY_DEFAULT);
    ```

    For features configured only on the server side:

    ```c++
    BASE_FEATURE(kIPHGoatTeleportationFeature, "IPH_GoatTeleportation",
                 base::FEATURE_DISABLED_BY_DEFAULT);
    ```

3.  `//components/feature_engagement/public/feature_list.h`:

    ```c++
    DEFINE_VARIATION_PARAM(kIPHGoatTeleportationFeature,
                           "IPH_GoatTeleportation");
    ```

    In the `kIPHDemoModeChoiceVariations` array:

    ```c++
    VARIATION_ENTRY(kIPHGoatTeleportationFeature)
    ```

4.  `//components/feature_engagement/public/feature_list.cc`:

    In the `kAllFeatures` array:

    ```c++
    &kIPHGoatTeleportationFeature,
    ```

#### (Java-Only) Additional code changes

If the feature will also be used from Java, also add it (alphabetically) to:
[FeatureConstants.java](https://source.chromium.org/chromium/chromium/src/+/main:components/feature_engagement/public/android/java/src/org/chromium/components/feature_engagement/FeatureConstants.java)
as a `String` constant:

1. `//components/feature_engagement/public/android/java/src/org/chromium/components/feature_engagement/FeatureConstants.java`:

    Add a `StringDef` entry:

    ```Java
    @StringDef({
        // ...
        FeatureConstants.IPH_GOAT_TELEPORTATION_FEATURE
        // ...
    })
    ```

    Add the definition within the interface:
    ```Java

    public @interface FeatureConstants {
        // ...
        String IPH_GOAT_TELEPORTATION_FEATURE = "IPH_GoatTeleportation";
        // ...
    }
    ```

In most cases, your feature will also have a concept of `used`, which signals
that the user has used the feature you are trying to educate them on and
therefore no longer needs to see the IPH (see
[Using the tracker](#Using-the-feature_engagement_Tracker) below). If that
action is triggered within the Java code, the `Event` also needs to be exported
to Java.

2. `//components/feature_engagement/public/android/java/src/org/chromium/components/feature_engagement/EventConstants.java`:

    Add an entry (alphabetically) to the `EventConstants` class:
    ```Java
    public final class EventConstants {
        // ...
        /** The user interacted with the Goat Teleportation feature. */
        public static final String GOAT_TELEPORTATION_USED = "goat_teleportation_used";
        // ...
    }
    ```


#### Required UMA Changes

> **NOTE:**
> The `generate_iph_entry.py` script handles these UMA changes for you.

To enable UMA tracking, you need to make the following changes to the metrics
configuration (entries should be added alphabetically):

1.  `//tools/metrics/histograms/metadata/feature_engagement/histograms.xml`:

    Add feature to the histogram variant `IPHFeature`:
    ```xml
    <variants name="IPHFeature">
        ...
        <variant name="IPH_GoatTeleportation"
            summary="Enables the IPH for the Goat Teleportation feature."/>
        ...
    </variants>
    ```
    The variant `name` must match the `base::Feature` **`feature_name`** member
    of your feature (the String, _not_ the variable name).

2.  `//tools/metrics/actions/actions.xml`.

    Add feature to the action variant `InProductHelp_Type`:
    ```xml
    <variants name="InProductHelp_Type">
        ...
        <variant name="_GoatTeleportation"
            summary="For the Goat Teleportation feature."/>
        ...
    </variants>
    ```
    The variant `name` must match the `base::Feature` **`feature_name`** member
    of your feature (the String, _not_ the variable name), with the `IPH`
    stripped but the `_` prefix included.

These variants are used by the following actions:
```
InProductHelp.NotifyEvent.IPH
InProductHelp.NotifyUsedEvent.IPH
InProductHelp.ShouldTriggerHelpUI.IPH
InProductHelp.ShouldTriggerHelpUIResult.NotTriggered.IPH
InProductHelp.ShouldTriggerHelpUIResult.Triggered.IPH
InProductHelp.ShouldTriggerHelpUIResult.WouldHaveTriggered.IPH
```

Note that the action includes `IPH` already, which is why we do **not** include
that portion of the `feature_name` in the `actions.xml` file above.

For a full description of these actions and the histograms recorded by the tracker, see [Metrics and Telemetry](#metrics-and-telemetry) below.

### Using the feature_engagement::Tracker

To retrieve the `feature_engagement::Tracker` you need to use your platform
specific way for how to retrieve a `KeyedService`. For example for Android, you
can use the `feature_engagement::TrackerFactory` in
`//chrome/browser/feature_engagement/tracker_factory.h` to retrieve it from the
`Profile` or `BrowserContext`:

```c++
feature_engagement::Tracker* tracker =
    feature_engagement::TrackerFactory::GetForBrowserContext(profile);
```

That service can be first of all used to notify the backend about events:

```c++
tracker->NotifyEvent("your_event_name");
```

In addition, it can tell you whether it is a good time to trigger the help UI:

```c++
bool trigger_help_ui =
    tracker->ShouldTriggerHelpUI(feature_engagement::kIPHGoatTeleportationFeature);
if (trigger_help_ui) {
    // Show IPH UI.
}
```

If `feature_engagement::Tracker::ShouldTriggerHelpUI` returns `true`, you must
display the In-Product Help, as it will be tracked as if you showed it. In
addition you are required to inform when the feature has been dismissed:

```c++
tracker->Dismissed(feature_engagement::kIPHGoatTeleportationFeature);
```

#### Inspecting whether IPH would have been triggered for a feature

To check the internal state of the `Tracker` without triggering the UI, you can
invoke `feature_engagement::Tracker::WouldTriggerHelpUI` which is basically the
same as invoking `feature_engagement::Tracker::ShouldTriggerHelpUI`, but being
allowed to ignore the state. It is still required to invoke
`feature_engagement::Tracker::ShouldTriggerHelpUI` if In-Product Help should be
shown.

> **WARNING: It is not guaranteed that invoking `ShouldTriggerHelpUI(...)` after
> this would yield the same result.**
> The state might change in-between the calls because time has passed, other
> events might have been triggered, and other state might have changed.

> **NOTE:** For a `tracking_only` experiment, this will return the same result as
> for a non-tracking experiment so that the comparison of groups can be properly
> handled when `ShouldTriggerHelpUI(...)` is invoked.**

## Configuring when to show In-Product Help

To ensure that your In-Product Help triggers at the right time, you need to
configure what the constraints are for showing. There are two ways of doing
this: (1) Using a [client side configuration](#client-side-configuration), or
(2) using a [field trial configuration](#field-trial-configuration). It is also
possible to use a [mix of both (1) and (2)](#mixed-configuration).

Please read both sections below to figure out what fits your use-case best.

### Client side configuration

Using client side configuration is a quick and easy approach to getting your IPH
configured in a consistent way.

The client side configuration enables you to check in the configuration, and
this configuration lives in
[`feature_engagement::GetClientSideFeatureConfig`][GetClientSideFeatureConfig].
The format of this configuration is the same as when using a field trial, but is
written in C++ instead of JSON. See
[Configuration Format](#configuration-format) below for details.

A client side feature configuration is merely used as a default configuration.
It is possible to override any client side feature configuration using field
trial configuration. See [Field trial configuration](#field-trial-configuration)
below for details.

#### Enabled or disabled by default

When using client side configuration, you should define your `base::Feature` as
`base::FEATURE_ENABLED_BY_DEFAULT`, since otherwise you will not be able to see
the IPH. If you check in a client side configuration and enable the feature by
default, you are done.

If you leave it disabled by default, you can still use these options to enable
it:

*   Use [demo mode](#demo-mode) described below.
*   Use a command line flag to manually enable the feature, e.g.:

    ```sh
    chrome --enable-features=IPH_GoatTeleportation
    ```

*   Use a field trial configuration to enable the feature, either using a
    configuration on the server side or a
    [command line field trial configuration](#Manual-testing-using-field-trial-configurations)
    (advanced).

As an example for when leaving an IPH disabled by default could be helpful,
imagine that your feature uses one main feature flag in addition to multiple IPH
feature flags. You can still check in all the configurations locally, but leave
the main feature flag and the IPHs off by default. This enables you to use a
field trial to turn the IPHs on at the same time as your main feature flag. This
could potentially help some features in two ways:

1.  They do not need to guard invocations of `ShouldTriggerHelpUI(...)` for each
    IPH with their main feature flag, possibly leading to simpler code if the
    IPH related code is spread around in the code base.
2.  They can control when data collection starts for the IPHs.

### Field trial configuration

Using field trial configuration enables you to A/B test the IPH itself, e.g.
whether it is worth it to have an IPH for a particular feature or not.

The field trial configuration support is built into Chrome and supports both
[local testing][field-trial-testing-configuration], and server side
configuration. The configuration is written using JSON and the format is
[described here](#configuration-format).

There are two things required to display an In-Product Help feature using this
approach:

1.  Enable the feature by any means, typically by adding your IPH feature to the
    `enable_features` list, and doing the same thing when using a server side
    configuration.
2.  Specify a configuration for when to display In-Product Help.

To ensure you test your feature with what you are planning to ship, it is
required to also configure the expected launch configuration as the main testing
configuration. Basically this requires you to add a new section to
`//testing/variations/fieldtrial_testing_config.json` for your feature. The
format is described in the documentation linked above, but it will probably look
something like this:

```javascript
{
  "GoatTeleportationFeatureStudy": [
    {
      "platforms": ["android"],
      "experiments": [
        {
          "name": "GoatTeleportationFeatureLaunchConfig",
          "params": {
            "availability": ">=30",
            "session_rate": "<1",
            "event_trigger": "name:goat_teleportation_iph_triggered;comparator:any;window:0;storage:360",
            "event_used": "name:goat_teleportation_used;comparator:any;window:0;storage:360",
            "event_1": "name:related_fun_thing_happened;comparator:>=1;window:360;storage:360"
          },
          "enable_features": ["IPH_GoatTeleportation"],
          "disable_features": []
        }
      ]
    }
  ],
  ...
}
```

When using a server side configuration, it is suggested to define the
`base::Feature` as `base::FEATURE_DISABLED_BY_DEFAULT`, since there is no
default configuration available.

### Mixed configuration

An active field trial configuration in fieldtrial_testing_config.json will
override any configuration declared on the client side (default configuration).
However, it is still possible to test out the default client configuration by
enabling the flag `IPH Use Client Config` from `chrome://flags`.

> **WARNING:** When overriding any client-side (default) configuration, whether that is
> from a field trial configuration or a server-side configuration, if a required
> parameter is missing from the configuration (see below), the override will silently
> fail / not apply, and the client-side (default) configuration will be used.

## Demo mode

The feature_engagement::Tracker supports a special demo mode, which enables a
developer or testers to see how the UI looks like without using other more
complicated configurations or even going through a particular complicated
scenario.

The demo mode behaves differently than the code used in production where a
client side or server side configuration is used. Instead, it has only a few
rules:

*   Event model must be ready (happens early).
*   No other features must be showing at the moment.
*   The given feature must not have been shown before in the current session.

This basically leads to each selected IPH feature to be displayed once. The
triggering condition code path must of course be triggered to display the IPH.

How to select a feature or features is described below.

### Enabling all In-Product Help features in demo-mode

1.  Go to chrome://flags
2.  Find "In-Product Help Demo Mode" (#in-product-help-demo-mode-choice)
3.  Select "Enabled"
4.  Restart Chrome

### Enabling a single In-Product Help feature in demo-mode

1.  Go to chrome://flags
2.  Find “In-Product Help Demo Mode” (#in-product-help-demo-mode-choice)
3.  Select the feature you want with the "Enabled " prefix, for example for
    `kIPHGoatTeleportationFeature` you would select:
    *   Enabled IPH_GoatTeleportation
4.  Restart Chrome


## Feature Grouping

Sometimes, it's desirable to have one list of rules apply to many different
features. For example, you may have a set of 3 similar features and want to
show one to the user each week. Each feature can declare itself part of one
or more groups. Groups have their own extra configuration, and then when a
feature is checked, all the group configuration properties are checked as
well. Thus, for a feature to show, its own configuration and all of its
groups' configurations must be met. Effectively, the strictest set of rules
will apply.

## Enterprise Policy (PromotionsEnabled)

The `PromotionsEnabled` enterprise policy maps to the local-state boolean pref
`prefs::kPromotionsEnabled` (`Pref.PROMOTIONS_ENABLED` in Java, defaulting to
`true`). When the policy is disabled, `TrackerImpl` refuses to trigger
In-Product Help promotions (`shouldTriggerHelpUi`,
`shouldTriggerHelpUiWithSnooze`, and `wouldTriggerHelpUi` return `false`) and
records `TriggerHelpUIResult.FAILURE_BLOCKED_BY_ENTERPRISE_POLICY` to
`InProductHelp.ShouldTriggerHelpUI` and
`InProductHelp.ShouldTriggerHelpUI.<IPH_Feature>`. On Desktop,
`BrowserFeaturePromoController` similarly checks `prefs::kPromotionsEnabled`
via `DoesEnterprisePolicyBlockPromotions()` for low-priority non-toast
promotions while exempting medium- and high-priority legal notices, keyed
notices, and actionable alerts. On Android, exemptions are defined centrally
in `EnterprisePolicyBypassAllowlist.java` (`ALLOWLISTED_FEATURES`).

### New Policy Exemptions

*   **Eligibility**: Features are typically only exempt from the policy if
    they fit into high-priority categories, such as legal, regulatory,
    privacy, or security. Exceptions are made case-by-case and must be
    approved by leadership.
*   **Approval**: New exemptions must be documented and justification needs
    to be added to the CL description (we do this to ensure that surfaces
    do not accidentally bypass the policy). When adding a new exemption,
    the CL must be approved by owners, and the CL description must contain
    the following tag:

```
[UserEducation.BypassPolicyCheck]=<justification and link to approval>
```

## Android Cooldown Groups

On Android, `TrackerImpl` also rate limits promotions per *cooldown group*,
on top of the per-feature configuration above. Every `UiFormat` maps to a
cooldown group (or null) in `TrackerImpl` (the interruptive group or the blue
bubble group), and a new `UiFormat` must be mapped before it can land.
When a promotion shows, it contributes to its format's group cooldown, and
other promotions in that group are held back until the cooldown ends.

Each group is gated by the `UserEducationFramework` flag together with the
group's own flag: `TrackerFactory` hands `TrackerImpl` a supplier per group
that only returns true when both flags are on, and `TrackerImpl` skips both
the cooldown checks and the cooldown contribution for a format whose group
is disabled.

### Cooldown Exemptions

Promotions cannot opt out of a cooldown group at the call site;
`FeatureProperties` only carries the `UiFormat`. Exemptions are defined
centrally in `CooldownBypassAllowlist.java`, which holds two lists that
`TrackerImpl` consults:

*   `ALLOWLISTED_FEATURES`: features exempt from being *blocked* by their
    format's cooldown group. They still contribute to the group when shown.
*   `DO_NOT_BLOCK_COOLDOWN_GROUP_FEATURES`: features exempt from
    *contributing* to their format's cooldown group when shown.

*   **Eligibility**: As with the
    [enterprise policy](#enterprise-policy-promotionsenabled), exemptions are
    the exception and are decided case-by-case with User Education leadership.
*   **Approval**: The presubmit in `components/feature_engagement` enforces that
    adding a feature to either list, or removing either check
    (`isAllowedToBypassCooldownGroup`, `isAllowedToSkipBlockingCooldownGroup`)
    from `TrackerImpl`, must be approved by a User Education (Java) policy
    owner and the CL description must contain the following tag:

```
[UserEducation.BypassCooldownCheck]=<justification and link to approval>
```

## Configuration Format

Each In-Product Help feature must have its own feature configuration
[FeatureConfig](#FeatureConfig), which has 4 required configuration items that
must be set, and then there can be an arbitrary number of additional
preconditions (but typically on the order of 0-5).

The data types are listed below.

### FeatureConfig

Preferred format:

```
{
  // These 4 are mandatory for all configs
  "IPH_GoatTeleportation_availability": "{Comparator}",
  "IPH_GoatTeleportation_session_rate": "{Comparator}",
  "IPH_GoatTeleportation_event_trigger": "{EventConfig}",
  "IPH_GoatTeleportation_event_used": "{EventConfig}",

  // These are optional and will be feature-specific.
  "IPH_GoatTeleportation_session_rate_impact": "{SessionRateImpact}",
  "IPH_GoatTeleportation_blocked_by": "{BlockedBy}",
  "IPH_GoatTeleportation_blocking": "{Blocking}",
  "IPH_GoatTeleportation_event_###": "{EventConfig}",
  "IPH_GoatTeleportation_snooze_params": "{SnoozeParams}",
  "IPH_GoatTeleportation_tracking_only": "{Boolean}",
  "IPH_GoatTeleportation_groups": {GroupList},
  "IPH_GoatTeleportation_storage_type": "{StorageType}",
  "IPH_GoatTeleportation_x_???": "..."
 }
```

Special-case format (use with caution, see below):

```
{
  // These 4 are mandatory for all configs
  "availability": "{Comparator}",
  "session_rate": "{Comparator}",
  "event_trigger": "{EventConfig}",
  "event_used": "{EventConfig}",

  // These are optional and will be feature-specific.
  "session_rate_impact": "{SessionRateImpact}",
  "blocked_by": "{BlockedBy}",
  "blocking": "{Blocking}",
  "event_###": "{EventConfig}",
  "snooze_params": "{SnoozeParams}",
  "tracking_only": "{Boolean}",
  "groups": {GroupList},
  "storage_type": "{StorageType}",
  "x_???": "..."
 }
```

The `FeatureConfig` fields `availability`, `session_rate`, `event_used`, and
`event_trigger` are **required**, and there can be an arbitrary amount of other
`event_###` entries (`###` being numerals {1, 2, 3, etc}). If only one feature
is being tracked in an experiment at a time, then the parameters can be added as
they are in the "special-case" above (same as how they are written below).
However, if more than one feature is being measured in an experiment, it is
**necessary** to add the feature name prefix (e.g. `IPH_GoatTeleportation_`)
before each parameter name for the system to be able to disambiguate between the
similarly named parameters for each feature.

> **NOTE:**
> We **_strongly suggest_** adding the feature name for every parameter, regardless
> of the number of features being experimented on. This keeps the code consistent
> and will proactively protect against incorrect configs.

#### Required Parameters

*   `availability` __REQUIRED__
    *   For how long must an In-Product Help experiment have been available to
        the end user.
    *   The value of the `Comparator` is in a number of days.
    *   For a feature that is always available (e.g. from day 1 onward), use kAlwaysAvailable.
    *   See [Comparator](#Comparator) below for details.
*   `session_rate` __REQUIRED__
    *   How many other In-Product Help have been displayed within the current
        end user session.
    *   The value of the `Comparator` is a count of total In-Product Help
        displayed in the current end user session.
    *   For a feature that has no session restrictions, use kNoRestrictions.
    *   See [Comparator](#Comparator) below for details.
*   `event_trigger` __REQUIRED__
    *   Relates to the times In-Product Help is triggered and shown.
    *   Automatically increments when the In-Product Help is triggered (no manual `NotifyEvent` call required).
    *   Directly drives the `InProductHelp.ShouldTriggerHelpUIResult.Triggered.<feature>` / `NotTriggered` user actions, `InProductHelp.ShownTime.<feature>` duration timer, and the `FAILURE_TRIGGER_PRECONDITION_UNMET` histogram failure bucket.
    *   See [EventConfig](#EventConfig) below for details.
*   `event_used` __REQUIRED__
    *   Relates to what the In-Product Help wants to highlight, i.e. teach the
        user about and increase usage of.
    *   This is typically recorded during the action that the In-Product Help
        should stimulate usage of.
    *   Emits the dedicated user action `InProductHelp.NotifyUsedEvent.<feature>` when notified, and logs the `FAILURE_USED_PRECONDITION_UNMET` histogram failure bucket if this precondition is not met.
    *   See [EventConfig](#EventConfig) below for details.

#### Optional Parameters

*   `session_rate_impact`
    *   Which other In-Product Help features showing the current IPH impacts.
    *   By default, a feature impacts every other feature.
    *   Defaults to `all`.
    *   See [SessionRateImpact](#SessionRateImpact) below for details.
*   `blocked_by`
    *   Which other currently showing In-Product Help features block this IPH from showing.
    *   By default, a feature is blocked by any other currently showing feature (unless that feature configured `blocking: none`).
    *   Defaults to `all`.
    *   See [BlockedBy](#BlockedBy) below for details.
*   `blocking`
    *   Whether showing this In-Product Help blocks other features configured with `blocked_by: all`.
    *   By default, showing a feature blocks every other feature.
    *   Defaults to `all`.
    *   See [Blocking](#Blocking) below for details.
*   `event_???`
    *   Similar to the other `event_` items, but for all other preconditions
        that must have been met.
    *   Name must match `/^event_[a-zA-Z0-9-_]+$/` and not be `event_used` or
        `event_trigger`.
    *   See [EventConfig](#EventConfig) below for details.
*   `snooze_params`
    *   Enabled snooze capability for In-Product Help bubbles.
    *   By default, an In-Product Help is not snoozable and is dismissed until triggered again.
    *   See [SnoozeParams](#SnoozeParams) below for details.
*   `groups`
    *   List of groups this feature is part of.
    *   The feature will be subject to all items from its groups' configurations.
    *   See [GroupList](#GroupList) below for details.
*   `tracking_only`
    *   Set to true if In-Product Help should never trigger.
    *   Tracker::ShouldTriggerHelpUI(...) will always return false, but if all
        other conditions are met, it will still be recorded as having been shown
        in the internal database and through UMA.
    *   Tracker::WouldTriggerHelpUI(...) is not affected by `tracking_only` and
        will return the same result as for a non-tracking experiment.
    *   This is meant to be used by either local tests or for comparisons
        between different experiment groups.
    *   If you want to later transition users with this flag set to `true` to in
        fact display In-Product Help, you might want to use a different
        `EventConfig::name` for the `event_trigger` configuration than the
        non-tracking configuration.
    *   Defaults to `false`.
    *   See [Boolean](#Boolean) below for details.
*   `storage_type`
    *   Whether events for this feature are read from profile storage or
        on-device storage.
    *   Defaults to `profile`.
    *   `device` storage only takes effect when on-device storage is enabled
        (currently iOS-only); otherwise profile storage is used.
    *   Can be overridden per event via `EventConfig`'s optional `storage_type`
        field.
    *   See [StorageType](#StorageType) below for details.
*   `x_???`
    *   Any parameter starting with `x_` is ignored by the feature engagement
        tracker.
    *   A typical use case for this would be if there are multiple experiments
        for the same In-Product Help, and you want to specify different strings
        to use in each of them, such as:

        ```
        "x_promo_string": "IDS_GOATTELEPORTATION_PROMO_2"
        ```
    *   Failing to use an `x_`-prefix for parameters unrelated to the
        `FeatureConfig` will end up being recorded as `FAILURE_UNKNOWN_KEY` in
        the `InProductHelp.Config.ParsingEvent` histogram.

**Examples**

Trigger the IPH once every 4 months if the `download_completed` event has
triggered at least one time and the `download_home_iph_trigger` (download home
IPH) hasn't triggered in the last 90 days. The feature needs to have been
available for more than a month and no other IPH has been shown for the current
session.

The event we are trying to increase the usage of is `download_home_opened` and
is allowed to have previously happened for the IPH to trigger.
```
{
  "availability": ">=30",
  "session_rate": "<1",
  "event_trigger": "name:download_home_iph_trigger;comparator:==0;window:90;storage:360",
  "event_used": "name:download_home_opened;comparator:any;window:0;storage:360",
  "event_1": "name:download_completed;comparator:>=1;window:120;storage:180"
}
```

Trigger the IPH once per week, up to 3 times per year as long as the user
hasn't triggered `shopping_list_track_price_from_menu`. The IPH should be ready
to trigger as long as no other IPH has been shown.
```
{
  "availability": ">=0",
  "session_rate": "<1",
  "event_trigger": "name:shopping_list_menu_item_iph_triggered;comparator:==0;window:7;storage:7",
  "event_used": "name:shopping_list_track_price_from_menu;comparator:==0;window:360;storage:360",
  "event_1": "name:shopping_list_menu_item_iph_triggered;comparator:<3;window:360;storage:360"
}
```

### EventConfig

Format:
`name:{std::string};comparator:{COMPARATOR};window:{uint32_t};storage:{uint32_t}`

With optional `storage_type` override:
`name:{std::string};comparator:{COMPARATOR};window:{uint32_t};storage:{uint32_t};storage_type:{StorageType}`

The EventConfig is a semi-colon separated data structure with 4 required
key-value pairs and 1 optional key-value pair, all described below:

#### Required Fields

*   `name`
    *   The name (unique identifier) of the event.
    *   Must match what is used in client side code.
    *   Must only contain alphanumeric, dash and underscore.
        *   Specifically must match this regex: `/^[a-zA-Z0-9-_]+$/`
    *   Value client side data type: std::string
*   `comparator`
    *   The comparator for the event. See [Comparator](#Comparator) below.
*   `window`
    *   Search for occurrences of the event within this window.
    *   The value must be given as a number of days.
    *   For value N, the following holds:
        *   `0` Nothing should be counted. Always returns 0 as a result.
        *   `1` |current_day| should be counted.
        *   `2+` |current_day| plus |N-1| more days should be counted.
    *   Value client side data type: uint32_t
*   `storage`
    *   Store client side data related to events for this event for at least this
        long.
    *   The value must be given as a number of days.
    *   For value N, the following holds:
        *   `0` Nothing should be stored.
        *   `1` |current_day| should be stored.
        *   `2+` |current_day| plus |N-1| more days should be stored.
    *   The value should not exceed 10 years (3650 days, see `kMaxStoragePeriod`).
    *   Value client side data type: uint32_t
    *   Whenever a particular event is used by multiple features, the maximum
        value of all `storage` is used as the storage window.

#### Optional Fields

*   `storage_type`
    *   Overrides whether this event rule is read from profile storage or
        on-device storage.
    *   When omitted, falls back to the evaluating feature's
        `FeatureConfig::storage_type` (including for `GroupConfig` event rules).
    *   `device` storage only takes effect when on-device storage is enabled
        (currently iOS-only); otherwise profile storage is used.
    *   See [StorageType](#StorageType) below for details.

**Examples**

The user_opened_app_menu event hasn't triggered in the last two weeks. Keep
existing events for 90 days.
```
name:user_opened_app_menu;comparator:==0;window:14;storage:90
```

The user_has_seen_dino event has occurred at least 5 times in the last 30 days.
Keep existing events for about a year.
```
name:user_has_seen_dino;comparator:>=5;window:30;storage:360
```

The user_has_seen_wifi event has occurred at least once in the last 30 days.
Keep existing events for 6 months.
```
name:user_has_seen_wifi;comparator:>=1;window:30;storage:180
```

The promo_shown event hasn't triggered in the last 30 days across all profiles
on the device (on platforms with on-device storage enabled). Keep existing events
for 90 days.
```
name:promo_shown;comparator:==0;window:30;storage:90;storage_type:device
```

### Comparator

Format: `{Comparator}[value]`

The following comparators are allowed:

*   `<` less than
*   `>` greater than
*   `<=` less than or equal
*   `>=` greater than or equal
*   `==` equal
*   `!=` not equal
*   `any` always true (no value allowed)

Other than `any`, all comparators require a value.

**Examples**

```
>=10
==0
ANY
<15
```

> **NOTE:**
> When creating an EventConfig where the desired outcome is always true (e.g. when
> adding an event purely for data collection), the above values should be used, with
> a window of 0. Conversely, a window of 0 should only be used when one of the above
> constant values is used. In the exceptional case where the comparator is the same
> as `any` and the window is not 0 (if needed to know the number of events that
> occurred in the window), `kAlwaysTrueRelaxed` (`ANY_RELAXED`) must be used instead.

### Boolean

Format: `[true|false]`

The following values are allowed:

*   `true`
*   `false`

The value must be quoted (like all the other values).

**Examples**

```
true
false
TRUE
FALSE
True
False
```

### StorageType

Format: `[profile|device]`

The following values are allowed (case-insensitive):

*   `profile` reads events from per-profile storage. This is the default for
    `FeatureConfig`.
*   `device` reads events from on-device storage shared across profiles on the
    same device. Only takes effect when on-device storage is enabled (currently
    iOS-only); otherwise profile storage is used.

**Examples**

```
profile
device
```

### SessionRateImpact

Format: `[all|none|comma-separated list]`

*   `all` means this feature impacts every other feature regarding their
    `session_rate` calculations. This is the default.
*   `none` means that this feature does not impact any other features regarding
    the `session_rate`. This feature may therefore be shown an unlimited amount
    of times, without making other features go over their `session_rate` config.
*   `[comma-separated list]` means that this feature only impacts the particular
    features listed. Use the `base::Feature` name of the feature in the list.
    For features in the list, this feature will affect their `session_rate`
    conditions, and for features not in the list, this feature will not affect
    their `session_rate` calculations.
    *   It is *NOT* valid to use the feature names `all` or `none`. They must
        only be used alone with no comma, at which point they work as described
        above.

**Examples**

```
all
none
IPH_DownloadHome
IPH_DownloadPage,IPH_DownloadHome
```

### BlockedBy

Format: `[all|none|comma-separated list]`

`BlockedBy` (inbound) controls whether **this** feature is blocked from triggering
when other features are currently showing.

> **NOTE: What does "Currently Showing" mean?**
> An IPH is considered "currently showing" in the Feature Engagement Tracker from
> the moment `ShouldTriggerHelpUI(...)` returns `true` until `Tracker::Dismissed(...)`
> is explicitly called for that feature.
>
> **No Queueing:**
> If a feature is blocked by another currently showing feature, `ShouldTriggerHelpUI(...)`
> returns `false` synchronously (and logs `TriggerHelpUIResult::FAILURE_CURRENTLY_SHOWING`
> to UMA). The Feature Engagement Tracker **does not queue** blocked requests; the caller
> must invoke `ShouldTriggerHelpUI(...)` again at a later time if it wishes to re-evaluate conditions.

*   `all` means this feature is blocked from showing if any other feature is currently showing whose configuration has `blocking: all` (the default). If a currently showing feature explicitly specifies `blocking: none`, it will not block this feature. This is the default.
*   `none` means this feature is not blocked by any other currently showing feature. It may trigger concurrently with other features (provided it is not already showing itself).
*   `[comma-separated list]` means this feature is only blocked if one of the specific features in the list is currently showing. Use the `base::Feature` name of each feature.
    *   It is *NOT* valid to mix `all` or `none` with other feature names in a comma-separated list.

**Examples**

```
all
none
IPH_DownloadHome
IPH_DownloadPage,IPH_DownloadHome
```

### Blocking

Format: `[all|none]`

`Blocking` (outbound) controls whether displaying **this** feature blocks other features configured with `blocked_by: all` from showing at the same time.

*   `all` means when this feature is currently showing, it blocks any other feature that has `blocked_by: all`. This is the default.
*   `none` means when this feature is currently showing, it does not block other features configured with `blocked_by: all`. Those features will be allowed to trigger concurrently.

**Examples**

```
all
none
```

### BlockedBy & Blocking Interactions (Precedence)

When two features interact with different `BlockedBy` and `Blocking` configurations, the outcome is determined by the **incoming feature's** `BlockedBy` configuration when `ShouldTriggerHelpUI(...)` is called:

| `Feature A` (Currently Showing) | `Feature B` (Incoming Feature) | Result for `Feature B` | Explanation |
| :--- | :--- | :--- | :--- |
| `blocking: all` | `blocked_by: none` | **NOT Blocked (Shows)** | `blocked_by: none` on the incoming feature acts as an absolute opt-out and wins. |
| `blocking: all` | `blocked_by: all` | **BLOCKED** | Standard mutual exclusion between default IPHs. |
| `blocking: all` | `blocked_by: [Feature A]` | **BLOCKED** | `Feature B` explicitly targets `Feature A`, which is active. |
| `blocking: all` | `blocked_by: [Feature C]` | **NOT Blocked (Shows)** | `Feature B` is only blocked by `Feature C` (which is not showing). |
| `blocking: none` | `blocked_by: none` | **NOT Blocked (Shows)** | Neither feature blocks or is blocked by the other. |
| `blocking: none` | `blocked_by: all` | **NOT Blocked (Shows)** | `Feature A` opted out of blocking other features. |
| `blocking: none` | `blocked_by: [Feature A]` | **BLOCKED** | Explicit lists bypass `Feature A`'s `blocking: none` because `Feature B` declared a hard incompatibility with `Feature A`. |
| `blocking: none` | `blocked_by: [Feature C]` | **NOT Blocked (Shows)** | `Feature B` is only blocked by `Feature C` (which is not showing). |

> **Self-Blocking Rule:**
> A feature is **always blocked from triggering if an instance of itself is already currently showing**, regardless of any `BlockedBy` or `Blocking` configuration.

### SnoozeParams

Format: `max_limit:{uint32_t},snooze_interval:{uint32_t}`

The SnoozeParams is a comma separated data structure with the following two key-value pairs described below:

*   `max_limit`

    * The maximum amount of times an IPH bubble is shown to the client before being force dismissed.
    * The value must be given as a number of recurrences.
        * If `N = 0`, the IPH bubble will be dismissed after the first occurrence.
        * If `N = 1`, the IPH bubble will be dismissed after the 2nd occurrence.
    * Value client side data type: uint32_t

*   `snooze_interval`

    * The interval between when the client snoozes the IPH bubble and when the IPH is eligible to be shown to the client again.
    * The value must be given as a number of days.
        * If `N=1`, the IPH bubble will not be shown again to the client in the next 1 day (24 hours).
    * Value client side data type: uint32_t


**Examples**

The IPH bubble will be force dismissed after 2 snoozes, which means it will be shown to the client exactly 3 times. The IPH bubble will be shown no less than 4 days apart.

```
max_limit:2,snooze_interval:4
```

### GroupList

Format: `[comma-separated list]`

This is a comma-separated list of group names that this feature is part of.

### GroupConfig

The `GroupConfig` fields `session_rate` and `event_trigger` are required, and
there can be an arbitrary amount of other `event_###` entries. Like features,
the group fields can also have an optional name prefix.


```
{
  "session_rate": "{Comparator}",
  "event_trigger": "{EventConfig}",
  "event_###": "{EventConfig}",
  "x_???": "..."
 }
```

* `session_rate` __REQUIRED__
    * Similar to the [FeatureConfig](#FeatureConfig) field of the same name.
    * The count of total In-Product Help displayed in the current end user session must
      meet all session rates: the base feature's and those of any of its groups.

* `event_trigger` __REQUIRED__
    * Similar to the [FeatureConfig](#FeatureConfig) field of the same name.
    * Automatically increments whenever any feature in this group is triggered.

* `event_###`
    * Similar to the [FeatureConfig](#FeatureConfig) field of the same name.

**Examples**

There are 2 features that trigger once per month each. The overarching group causes
only one of the 2 to trigger every week.

```
DownloadHomeIPH: {
  "availability": ">=30",
  "session_rate": "<1",
  "event_trigger": "name:download_home_iph_trigger;comparator:==0;window:30;storage:30",
  "event_used": "name:download_home_opened;comparator:any;window:0;storage:360",
  "groups": "DownloadGroup",
}
DownloadCustomIPH: {
  "availability": ">=30",
  "session_rate": "<1",
  "event_trigger": "name:download_custom_iph_trigger;comparator:==0;window:30;storage:30",
  "event_used": "name:download_custom_opened;comparator:any;window:0;storage:360",
  "groups": "DownloadGroup",
}
DownloadGroup: {
  "session_rate": "<1",
  "event_trigger": "name:download_group_trigger;comparator:==0;window:7;storage:30",
}
```

### Manual testing using field trial configurations

Usually, the options for testing IPHs provided in
[Configuring when to show In-Product Help](#Configuring-when-to-show-in-product-help)
are enough for most features. However, if you need to manually test your feature
and want to test the whole flow from parsing field trial parameters to enabling
your feature, the steps for this are described below.

It is possible to test the whole backend from parsing the configuration, to
ensuring that help triggers at the correct time. To do that you need to provide
a JSON configuration file, that is then parsed to become command line arguments
for Chrome, and after that you can start Chrome and verify that it behaves
correctly.

1.  Create a file which describes the configuration you are planning on testing
    with, and store it. In the following example, store the file
    `DownloadStudy.json`:

    ```javascript
    {
      "DownloadStudy": [
        {
          "platforms": ["android"],
          "experiments": [
            {
              "name": "DownloadExperiment",
              "params": {
                "availability": ">=30",
                "session_rate": "<1",
                "event_trigger": "name:download_home_iph_trigger;comparator:any;window:0;storage:360",
                "event_used": "name:download_home_opened;comparator:any;window:0;storage:360",
                "event_1": "name:download_completed;comparator:>=1;window:120;storage:180"
              },
              "enable_features": ["IPH_DownloadHome"],
              "disable_features": []
            }
          ]
        }
      ]
    }
    ```

2.  Use the field trial utility to convert the JSON configuration to command
    line arguments:

    ```bash
    python ./tools/variations/fieldtrial_util.py DownloadStudy.json android shell_cmd
    ```

3.  Pass the command line along to the binary you are planning on running.

    Note: For Android you need to ensure that all arguments are within one
    set of double quotes. In particular, for the Android target
    `chrome_public_apk` it would be:

    ```bash
    ./out/Debug/bin/chrome_public_apk run --args "--force-fieldtrials=DownloadStudy/DownloadExperiment --force-fieldtrial-params=DownloadStudy.DownloadExperiment:availability/>=30/event_1/name%3Adownload_completed;comparator%3A>=1;window%3A120;storage%3A180/event_trigger/name%3Adownload_home_iph_trigger;comparator%3Aany;window%3A90;storage%3A360/event_used/name%3Adownload_home_opened;comparator%3Aany;window%3A90;storage%3A360/session_rate/<1 --enable-features=IPH_DownloadHome<DownloadStudy"
    ```

### Printf debugging

Several parts of the feature engagement tracker have some debug logging
available. To see if the current checked in code covers your needs, try starting
a debug build of chrome with the following command line arguments:

```bash
--vmodule=tracker_impl*=2,event_model_impl*=2,persistent_availability_store*=2,chrome_variations_configuration*=3
```

## Automated External Testing (Tast)

If you want to restrict the IPH that can show when launching Chrome as an
external process as part of a test, use the `--propagate-iph-for-testing`
switch:

 * `chrome --propagate-iph-for-testing`
   - disables all IPH
 * `chrome --propagate-iph-for-testing=IPH_GoatTeleportation,IPH_FlyingCow`
   - disables all IPH except for "IPH_GoatTeleportation" and
   "IPH_FlyingCow".

## Development of `//components/feature_engagement`

### Testing

To compile and run tests, assuming the product out directory is `out/Debug`,
use:

```bash
ninja -C out/Debug components_unittests ;
./out/Debug/components_unittests \
  --test-launcher-filter-file=components/feature_engagement/components_unittests.filter
```

When adding new test suites, also remember to add the suite to the filter file:
`//components/feature_engagement/components_unittests.filter`.

## Metrics and Telemetry

The Feature Engagement Tracker automatically logs several UMA histograms and User Actions across the lifecycle of an In-Product Help.

### User Actions

*   **`InProductHelp.ShouldTriggerHelpUI.<feature_name>`**: Recorded every time `Tracker::ShouldTriggerHelpUI` is queried.
*   **`InProductHelp.ShouldTriggerHelpUIResult.Triggered.<feature_name>`**: Recorded when all conditions are satisfied and the IPH is triggered to show.
*   **`InProductHelp.ShouldTriggerHelpUIResult.WouldHaveTriggered.<feature_name>`**: Recorded when all conditions were satisfied, but the feature configuration had `tracking_only: true`.
*   **`InProductHelp.ShouldTriggerHelpUIResult.NotTriggered.<feature_name>`**: Recorded when one or more preconditions were not met.
*   **`InProductHelp.NotifyUsedEvent.<feature_name>`**: Specifically emitted when `Tracker::NotifyEvent` is called with the event configured as `event_used`. Used to measure user conversion / adoption of the target feature.
*   **`InProductHelp.NotifyEvent.<feature_name>`**: Emitted when `Tracker::NotifyEvent` is called for any event registered in the feature configuration.
*   **`InProductHelp.Dismissed`**: Emitted when `Tracker::Dismissed` is called after showing an IPH.

### Histograms

*   **`InProductHelp.ShouldTriggerHelpUI.<feature_name>`** (`TriggerHelpUIResult` enum):
    *   Logs `SUCCESS` (`0`) or `SUCCESS_TRACKING_ONLY` (`12`) when shown.
    *   When an IPH fails to trigger, logs `FAILURE` (`1`) **and** the specific unmet precondition reason(s):
        *   `FAILURE_USED_PRECONDITION_UNMET` (`6`): The `event_used` condition was not met (e.g. user already uses the feature).
        *   `FAILURE_TRIGGER_PRECONDITION_UNMET` (`7`): The `event_trigger` condition was not met (e.g. IPH was already shown recently).
        *   `FAILURE_OTHER_PRECONDITION_UNMET` (`8`): One of the `event_###` custom preconditions failed.
        *   `FAILURE_SESSION_RATE` (`9`): Session rate limit exceeded.
        *   `FAILURE_AVAILABILITY_PRECONDITION_UNMET` (`11`): Feature has not been available for long enough.
        *   `FAILURE_CURRENTLY_SHOWING` (`3`): Blocked because another feature (or this feature itself) is currently showing.
        *   `FAILURE_FEATURE_DISABLED` (`4`), `FAILURE_DISPLAY_LOCK` (`13`), `FAILURE_GROUPS_PRECONDITION_UNMET` (`14`), etc.
*   **`InProductHelp.ShownTime.<feature_name>`** and **`InProductHelp.ShownTime2.<feature_name>`**:
    *   Records the time duration during which the IPH was visible (elapsed time between `ShouldTriggerHelpUI` returning `true` and `Tracker::Dismissed` being called).
*   **`InProductHelp.NotifyEventReadyState.<feature_name>`**:
    *   Records whether the event model was initialized and ready when an event was notified.
*   **`InProductHelp.Config.ParsingEvent`** (`ConfigParsingEvent` enum):
    *   Tracks configuration parsing errors (e.g. `FAILURE_USED_EVENT_MISSING`, `FAILURE_TRIGGER_EVENT_PARSE`).

## Example

Let's imagine you want to add an In-Product Help to increase the use of the Goat
Teleportation feature. The In-Product Help should only be shown at most once per
week, and at most 3 times per year, as long as the user hasn't used the feature
at all in the last 2 years. We want it to be available from day 1, but we do not
want it to show if any other IPHs have shown this session.

### Writing a Feature Configuration

The field trial configuration will look like this:

```
{
  "availability": "any",
  "session_rate": "<1",
  "event_trigger": "name:goat_teleportation_iph_trigger;comparator:==0;window:7;storage:360",
  "event_used": "name:goat_teleportation_used;comparator:==0;window:720;storage:720",
  "event_1": "name:goat_teleportation_iph_trigger;comparator:<3;window:360;storage:360"
}
```

The equivalent of this must be defined in the C++ code as well, which is most
often placed in `//components/feature_engagement/public/feature_configurations.cc`:

```c++
  if (kIPHGoatTeleportationFeature.name == feature->name) {
    FeatureConfig config;
    config.valid = true;
    config.availability = kAlwaysAvailable;
    config.session_rate = Comparator(LESS_THAN, 1);

    // IPH is shown at most once per week (7 days).
    config.trigger = EventConfig("goat_teleportation_iph_trigger",
                                 Comparator(EQUAL, 0), 7, 360);

    // IPH is shown only if the user has not used the feature in the last 2 years (720 days).
    config.used = EventConfig("goat_teleportation_used",
                              Comparator(EQUAL, 0), 720, 720);

    // IPH is shown at most 3 times in the last year (360 days).
    // This appears as "event_1" in the JSON fieldtrial config above.
    config.event_configs.insert(EventConfig("goat_teleportation_iph_trigger",
                                            Comparator(LESS_THAN, 3), 360, 360));

    return config;
  }
```

In `//components/feature_engagement/public/feature_constants.h`:

```c++
FEATURE_CONSTANTS_DECLARE_FEATURE(kIPHGoatTeleportationFeature);
```

In `//components/feature_engagement/public/event_constants.h`:

```c++
extern const char kGoatTeleportationUsed[];  // "goat_teleportation_used"
```

In the Goat Teleporter client code (example code):

```c++
void GoatTeleporter::TeleportGoat() {
  // Teleport the goat...

  // Notify FET that the feature was used, which prevents showing the IPH.
  tracker->NotifyEvent(kGoatTeleportationUsed);
}

void GoatTeleporter::OnTeleporterSurfaceOpened() {
  if (tracker->ShouldTriggerHelpUI(kIPHGoatTeleportationFeature)) {
    // [... Code to display the Goat Teleportation IPH here...]

    // Remember to explicitly call Dismissed when the IPH is closed.
    tracker->Dismissed(kIPHGoatTeleportationFeature);
  }
}
```


[field-trial-testing-configuration]: https://chromium.googlesource.com/chromium/src/+/main/testing/variations/README.md
[GetClientSideFeatureConfig]: https://source.chromium.org/chromium/chromium/src/+/main:components/feature_engagement/public/feature_configurations.cc?q=GetClientSideFeatureConfig
