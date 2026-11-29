# Runtime Enabled Features
## Overview
Runtime flags enable Blink to control access to new features. Features that are hidden behind a runtime flag are known as Runtime Enabled Features. It is a requirement of the Blink Launch Process to implement new web exposed features behind a runtime flag until an Intent To Ship has been approved. Additionally, all changes with non-trivial compatibility risk [should be guarded](/docs/flag_guarding_guidelines.md) by a Runtime Enabled Feature (or other base::Feature) so that they can be disabled quickly.

## Adding A Runtime Enabled Feature
Runtime Enabled Features are defined in runtime_enabled_features.json5 in alphabetical order. Add your feature's flag to [runtime_enabled_features.json5] and the rest will be generated for you automatically.

Please add a descriptive comment, including a link to the spec or the chromestatus.com entry if either one is available. This allows readers to easily find more context about the feature.

Example:
```js
{
  // Amazing new feature! https://chromestatus.com/feature/123
  name: "AmazingNewFeature",
  status: "experimental",
}
```
The status of the feature controls when it will be enabled in the Blink engine.

| Status Value | Web feature enabled during [web tests] with content_shell [1] | Web feature enabled as part of web experimental features [2] | Web feature enabled in stable release | Non-web exposed feature enabled through a command line flag [3]
|:---:|:---:|:---:|:---:|:---:|
| <missing\> | No | No | No | Yes |
| `test` | Yes | No | No | No |
| `experimental` | Yes | Yes | No | No |
| `stable` | Yes | Yes | Yes | No |

\[1]: content_shell will not enable experimental/test features by default. The `--run-web-tests` flag used as part of running web tests enables this behaviour. The `--enable-blink-test-features` flag also enables this behavior in Chromium and content_shell's browser mode.

\[2]: Navigate to about:flags in the URL bar and turn on "Enable experimental web platform features" (formerly, "Enable experimental WebKit features") **or** run Chromium with `--enable-experimental-web-platform-features` (formerly, --enable-experimental-webkit-features).
Works in all Chromium channels: canary, dev, beta, and stable.

\[3]: For features that are not web exposed features but require code in Blink to be triggered. Such feature can have a about:flags entry or be toggled based on other signals. Such entries should be called out in a comment to differentiate them from stalled entries.

### Platform-specific Feature Status
For features that do not have the same status on every platform, you can specify their status using a dictionary value.

For example in the declaration below:
```js
{
  name: "NewFeature",
  status: {
    "Android": "test",
    "ChromeOS": "experimental",
    "Win": "stable",
    "default": "",
  }
}
```
the feature has the status `test` on Android, `experimental` on Chrome OS and `stable` on Windows and no status on the other platforms.
The status of all the not-specified platforms is set using the `default` key. For example, the declaration:
```js
status: {
  "Android": "stable",
  "default", "experimental",
}
```
will set the feature status to  `experimental` on all platforms except on Android (which will be set to `stable`).

**Note:** Omitting `default` from the status dictionary will be treated the same as writing `"default": ""`.

**Note:** You can find the list of all supported platforms in [runtime_enabled_features.json5 status declaration][supportedPlatforms].

### Guidelines for Setting Feature Status
Any in-development feature can be added with no status, the only requirement is that code OWNERS are willing to have the code landed in the tree (as for any commit).

* For a feature to be marked `status: "test"`, it must be in a sufficient state to permit internal testing.  For example, enabling it should not be known to easily cause crashes, leak memory, or otherwise significantly effect the reliability of bots.  Consideration should also be given to the potential for loss of test coverage of shipping behavior.  For example, if a feature causes a new code path to be taken instead of an existing one, it is possible that some valuable test coverage and regression protection could be lost by setting a feature to `status: "test"`.  Especially, using `status: "test"` for features that have substantially different code paths from the shipped product is strongly discouraged.  Consider using a [virtual test suite] or setting up a [flag-specific] [trybot (example)] when it's important to keep testing both old and new code paths.  [LayoutNG] and [BlinkGenPropertyTrees] are examples of features where we ensured test coverage of both new and old code paths until they were fully launched, without using `status: "test"`.  See the linked document/bug for how we achieved that.

* For a feature to be marked `status: "experimental"`, it should be far enough along to permit testing by early adopter web developers.  Many chromium enthusiasts run with `--enable-experimental-web-platform-features`, and so promoting a feature to experimental status can be a good way to get early warning of any stability or compatibility problems.  If such problems are discovered (e.g. major websites being seriously broken when the feature is enabled), the feature should be demoted back to no status or `status: "test"` to avoid creating undue problems for such users.  It's notoriously difficult to diagnose a bug report from a user who neglects to mention that they have this flag enabled.  Often a feature will be set to experimental status long before it's implementation is complete, and while there is still substantial churn on the API design.  Features in this state are not expected to work completely, just do something of value which developers may want to provide feedback on.

   **Note:** features set to "experimental" should **not** be expected to cause significant breakage of existing major sites. The primary use case is new APIs or features that are not expected to cause compat issues. If your feature could be reasonably expected to cause compat issues, please keep it marked no status or `status:"test"` [4].

\[4]: In this case, "no status" is preferred to `status:"test"` unless you can ensure test coverage of the code paths with the feature disabled. See the `status:"test"` section for more details.

* For a feature to be marked `status: "stable"`, it must be complete and ready for use by all chrome users. Often this means it has gotten approval via the [blink launch process]. However, for features which are not web observable (e.g. a flag to track a large-scale code refactoring), this approval is not needed. In rare cases a feature may be tested on canary and dev channels by temporarily setting it to `status: "stable"`, with a comment pointing to a bug marked `Release-Block-Beta` tracking setting the feature back to `status: "experimental"` before the branch for beta.

When a feature has shipped and is no longer at risk of needing to be disabled, its associated RuntimeEnableFeatures entry should be removed entirely.  Permanent features should generally not have flags.

If a feature is not stable and no longer under active development, remove `status: "test"/"experimental"` on it (and consider deleting the code implementing the feature).

### Blink Features and Chromium Features

By default, a Blink feature entry in `runtime_enabled_features.json5` automatically
generates a corresponding Chromium `base::Feature` instance with the same name in
the `blink::features` namespace by default.

This is useful for controlling the feature from a Finch configuration,
and for checking feature status in Chromium code outside of Blink.
The feature can be enabled or disabled on the command line
using `--enable-features=` and `--disable-features=`.

Specify `base_feature: "AnotherFlagName"` if you'd like to generate a
`base::Feature` with a different name.

Specify `base_feature: "none"` to disable `base::Feature` generation.
This is strongly discouraged, since it prevents disabling the feature through
a Finch "kill switch".

The generated `base::Feature` is enabled by default if the status of the blink
feature is `stable`, and disabled by default otherwise. This behavior can be
overridden by `base_feature_status` field.

You can also update or check a blink feature status from outside of blink
with dedicated methods on `WebRuntimeFeatures`, by adding `public: true,` to
the feature entry in `runtime_enabled_features.json5`. This should be
rarely needed.

**Note:** gradual Finch rollouts of developer-visible platform changes are discouraged.
[Prefer waterfall rollout for platform changes.](/docs/flag_guarding_guidelines.md#Prefer-waterfall-rollout-for-platform-changes)

### Controlling a Runtime Enabled Feature with an Enterprise Policy

To connect a boolean Enterprise Policy to a Runtime Enabled Feature, add
`enterprise_policy: true` (when the policy is named `<FeatureName>Enabled`) or
`enterprise_policy: "<FullPolicyName>"` (including any suffix such as
`Enabled`, when the policy name differs from `<FeatureName>Enabled`) to the
feature entry in `runtime_enabled_features.json5`:

```json5
{
  name: "MyFeature",
  enterprise_policy: true,
  status: "stable",
}
```

This generates the C++ plumbing connecting the policy to the Blink feature:
1. A `SimplePolicyHandler` mapping `"MyFeatureEnabled"` to the boolean profile
   preference `"policy.my_feature_enabled"`.
2. Registration of `"policy.my_feature_enabled"` on the user profile with a
   default value of `false`.
3. Forwarding of the preference to renderer processes via the command-line
   switch `--my-feature-enabled-policy=true|false` whenever the preference is
   managed (`PrefService::Preference::IsManaged()`). When the policy is unset
   (unmanaged), no switch is passed and the feature uses its default or Finch
   state.
4. Application of the switch during renderer startup in
   `WebRuntimeFeaturesBase::ApplyEnterprisePolicySwitchesFromCommandLine()`,
   after `base::Feature` and `--enable-blink-features` /
   `--disable-blink-features` overrides.

`public: true` is not required because
`WebRuntimeFeaturesBase::ApplyEnterprisePolicySwitchesFromCommandLine()` is
generated inside Blink and calls `RuntimeEnabledFeatures::Set<Name>Enabled`
directly.

You still need to author the policy definition files manually (see
[/docs/enterprise/add_new_policy.md](/docs/enterprise/add_new_policy.md)): the
schema YAML in `components/policy/resources/templates/policy_definitions/`, the
ID entry in `components/policy/resources/templates/policies.yaml`, the
histogram entry in `tools/metrics/histograms/metadata/enterprise/enums.xml`,
and the pref mapping test in
`components/policy/test/data/pref_mapping/<PolicyName>.json` (with
`"pref_name": "policy.<snake_case_policy_name>"` and `"default_value": false`).

**Important constraints for `enterprise_policy`:**
1. Only mandatory (`can_be_recommended: false` in YAML), profile-scoped
   (`per_profile: true`) boolean policies are supported, because forwarding
   checks `PrefService::Preference::IsManaged()` on user profile prefs.
2. Browser-process code must not call
   `prefs->GetBoolean("policy.<snake_case_policy_name>")` without checking
   `IsManaged()` first. The registered pref default is always `false`, so an
   unmanaged read returns `false` whenever an admin has not set the policy,
   misreporting features that are enabled by default (via `status: "stable"`
   such as `StandardizedBrowserZoom`, or via Finch) as disabled.
3. `enterprise_policy` cannot be combined with `implied_by` or `depends_on`
   (enforced at build time), and only sets the base runtime feature flag rather
   than overriding active Origin Trial tokens. Features that must block an
   Origin Trial when disabled by policy (such as `XSLT`) must also check the
   generated policy switch directly.
4. `<snake_case_policy_name>` is produced by Blink's
   `NameStyleConverter.to_snake_case()`, which keeps `SPECIAL_TOKENS`
   (`WebSocket`, `WebGPU`, `WebCodecs`, `IFrame`, etc.) as single tokens (e.g.
   `WebSocketEnabled` produces `policy.websocket_enabled`).

### Origin Trial Features and base::Feature

If your feature is controlled by an origin trial and you need to access its state from outside of Blink (e.g., in the browser process), you will need a corresponding `base::Feature`.

By default, the `base::Feature` state is synced to the Blink feature. For origin trials, this is problematic: since the origin trial token only controls the Blink feature, the Chromium-side `base::Feature` must be enabled by default so that the browser process does not block the feature's execution. However, if the `base::Feature` is enabled by default, the Blink feature will also become enabled by default, completely bypassing the origin trial token check!

To resolve this, use `base_feature_status: "enabled"` in combination with `copied_from_base_feature_if: "overridden"`.

Example:
```js
{
  name: "MyAmazingTrialFeature",
  origin_trial_feature_name: "MyAmazingTrialFeature",
  status: "experimental",
  base_feature_status: "enabled",
  copied_from_base_feature_if: "overridden",
}
```

This configuration achieves the following:
1. **Chromium (Browser Process):** The `base::Feature` is enabled by default, allowing browser-side logic to run (or depending on IPC from Blink).
2. **Blink (Renderer Process):** Because `copied_from_base_feature_if` is set to `"overridden"`, the `"enabled"` default state of the `base::Feature` is **not** copied to the Blink feature. The Blink feature remains disabled by default, ensuring the origin trial token is strictly required to enable it on a page.
3. **Kill Switch:** If a critical bug is found, the feature can still be completely disabled via Finch or the command line (`--disable-features=MyAmazingTrialFeature`). Since the `base::Feature` is explicitly overridden to the disabled state, the `"overridden"` condition is met, and the Blink feature will also be force-disabled, overriding the origin trial.

#### Checking the Feature State

Because the `base::Feature` is enabled by default, checking its state directly will almost always return true. You must be careful about how you check the feature's status:

* **In Blink (Renderer):** Always use `RuntimeEnabledFeatures::MyAmazingTrialFeatureEnabled(execution_context)`. This correctly evaluates the kill switch, the global Blink flag, and the presence of a valid origin trial token for the given context. Do **not** use `base::FeatureList::IsEnabled()`.
* **In Chromium (Browser Process):** `base::FeatureList::IsEnabled(blink::features::kMyAmazingTrialFeature)` will return `true` by default. It only tells you if the feature is *allowed* to run (i.e., not kill-switched). It does **not** tell you if the origin trial is active for a specific page. To check the per-page origin trial state in the browser process, you must use `browser_process_read_access: true` (which exposes the state via `RuntimeFeatureStateReadContext`) or rely on an explicit IPC from the renderer.
* **Using `public: true`:** Adding `public: true` to your feature generates `WebRuntimeFeatures::IsMyAmazingTrialFeatureEnabledByRuntimeFlag()`. Note the `ByRuntimeFlag` suffix: this only checks the *global* Blink state (e.g., if it was forced on via command line). It does **not** evaluate per-page origin trial tokens. It is primarily used during process startup (e.g., in `content/child/runtime_features.cc`) to globally force a Blink feature off if a browser-side dependency is missing.

### Introducing dependencies among Runtime Enabled Features

The parameters of `implied_by` and `depends_on` can be used to specify the relationship to other features.

* "implied_by": With this field specified, this feature is enabled automatically if any of the implied_by features is enabled.

* "depends_on": With this field specified, this feature is enabled only if all of the depends_on features are enabled.

**Note:** Only one of `implied_by` and `depends_on` can be specified.

### Guarding a Feature With a Custom Enable Check

Some features expose powerful capabilities and enabling them by corrupting the
renderer's memory is a step towards a sandbox escape. Such a feature can name an
author-provided check that must also pass for it to be considered enabled:

```json5
{
  name: "MyPrivilegedFeature",
  status: "test",
  custom_enable_check: "CanEnableMyPrivilegedFeature",
},
```

This declares `bool RuntimeEnabledFeaturesBase::CanEnableMyPrivilegedFeature()`,
which must be defined by hand in
[runtime_enabled_feature_checks.cc][runtimeEnabledFeatureChecks]. Several
features may name the same check. The feature's generated accessor becomes:

```cpp
static bool MyPrivilegedFeatureEnabled() {
  if (!feature_states_[kMyPrivilegedFeatureFlagIndex]) {
    return false;
  }
  return CanEnableMyPrivilegedFeature();
}
```

If desired, the implementation of this check may choose to make failure fatal,
though that is not required.

Whatever state the check consults lives outside the standard feature flags that
`RuntimeEnabledFeatures::Backup` saves and restores, so consider providing a
scoper for tests that need to manipulate it rather than leaving them to restore
it by hand.

`custom_enable_check` is mutually exclusive with several other options:
- `browser_process_read_access`
- `browser_process_read_write_access`
- `origin_trial_feature_name`
- `public`
- `settable_from_internals`
as these provide a way of reading or writing the feature state that would
likely bypass the coordination required with a custom enable check. It is also
mutually exclusive with `implied_by` and `depends_on`, as these make the
feature depend on the state of other features, whose flags may not be guarded.

### Runtime Enabled CSS Properties

If your feature is adding new CSS Properties you will need to use the runtime_flag argument in [renderer/core/css/css_properties.json5][cssProperties].

## Using A Runtime Enabled Feature

### C++ Source Code

#### In the Renderer

Add this include:
```cpp
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
```
This will provide following static methods to check/set whether your feature is enabled:
```cpp
bool RuntimeEnabledFeatures::AmazingNewFeatureEnabled();
void RuntimeEnabledFeatures::SetAmazingNewFeatureEnabled(bool enabled);
```
**Note:** MethodNames and  FeatureNames are in UpperCamelCase. This is handled automatically in code generators, and works even if the feature's flag name begins with an acronym such as "CSS", "IME", or "HTML".
For example "CSSMagicFeature" becomes `RuntimeEnabledFeatures::CSSMagicFeatureEnabled()` and `RuntimeEnabledFeatures::SetCSSMagicFeatureEnabled(bool)`.

#### In the Browser Process

If you need to know whether this feature is turned on from the browser process, be sure that your feature sets `browser_process_read_access` or `browser_process_read_write_access` to true.
Without at least one of these the required code will not be generated.

To read features you want to include:
```cpp
#include "content/public/browser/runtime_feature_state/runtime_feature_state_document_data.h"
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_read_context.h"
```
This will let you read features via the render frame host:
```cpp
RuntimeFeatureStateDocumentData::GetForCurrentDocument(render_frame_host)
  ->runtime_feature_state_read_context()
  IsAmazingNewFeatureEnabled();
```

To write features you want to include:
```cpp
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_context.h"
```
This will let you read/write features via the navigation handle (before it commits):
```cpp
navigation_handle->GetMutableRuntimeFeatureStateContext().IsAmazingNewFeatureEnabled();
navigation_handle->GetMutableRuntimeFeatureStateContext().SetAmazingNewFeatureEnabled(true);
```

**Note:** The browser process will not see origin trial tokens sent via HTTP headers, they must be included in the page HTML.
Please inform developers who would use this token of that limitation, and see [this bug](crbug.com/1377000) for more.

### IDL Files
Use the [Blink extended attribute] `[RuntimeEnabled]` as in `[RuntimeEnabled=AmazingNewFeature]` in your IDL definition.

**Note:** FeatureNames are in UpperCamelCase; please use this case in IDL files.

You can guard the entire interface, as in this example:
```
[
    RuntimeEnabled=AmazingNewFeature  // Guard the entire interface.
] interface AmazingNewObject {
    attribute DOMString amazingNewAttribute;
    void amazingNewMethod();
};
```
Alternatively, you can guard individual definition members:
```
interface ExistingObject {
    attribute DOMString existingAttribute;
    // Guarded attribute.
    [RuntimeEnabled=AmazingNewFeature] attribute DOMString amazingNewAttribute;
    // Guarded method.
    [RuntimeEnabled=AmazingNewFeature] void amazingNewMethod();
};
```
**Note:** You *cannot* guard individual arguments, as this is very confusing and error-prone. Instead, use overloading and guard the overloads.

For example, instead of:
```
interface ExistingObject {
    foo(long x, [RuntimeEnabled=FeatureName] optional long y); // Don't do this!
};
```
do:
```
interface ExistingObject {
    // Overload can be replaced with optional if [RuntimeEnabled] is removed
    foo(long x);
    [RuntimeEnabled=FeatureName] foo(long x, long y);
};
```

**Warning:** You will not be able to change the enabled state of these at runtime as the V8 object templates definitions are created during start up and will not be updated during runtime.

## Web Tests (JavaScript)

In [web tests], you can test whether a feature is enabled using:
```javascript
internals.runtimeFlags.amazingNewFeatureEnabled
```
This attribute is read only and cannot be changed, unless `settable_from_internals: true` is specified for the feature.

**Note:** The `internals` JavaScript API is only available in content_shell for use by web tests and does not appear in Chromium. In content_shell's browser mode, `--expose-internals-for-testing` is needed to have the `internals` JavaScript API.

**Note:** If your runtime feature is called `AmazingNewFeature`, the Javascript variable name is `internals.runtimeFlags.amazingNewFeatureEnabled`.

### Running Web Tests
When content_shell is run for web tests with `--stable-release-mode` flag, test-only and experimental features (ones listed in [runtime_enabled_features.json5] with `status: "test"` or `status: "experimental"`) are turned off. The [virtual/stable] suite runs with the flag, which is one of the ways to ensure test coverage of production code path for these features.

## Generated Files
[renderer/build/scripts/make_runtime_features.py][make_runtime_features.py] uses [runtime_enabled_features.json5] to generate:
```
<compilation directory>/gen/third_party/blink/renderer/platform/runtime_enabled_features.h
<compilation directory>/gen/third_party/blink/renderer/platform/runtime_enabled_features.cc
```
[renderer/build/scripts/make_internal_runtime_flags.py][make_internal_runtime_flags.py] uses [runtime_enabled_features.json5] to generate:
```
<compilation directory>/gen/third_party/blink/renderer/core/testing/internal_runtime_flags.idl
<compilation directory>/gen/thrid_party/blink/renderer/core/testing/internal_runtime_flags.h
```
[renderer/bindings/scripts/code_generator_v8.py][code_generator_v8.py] uses the generated `internal_runtime_flags.idl` to generate:
```
<compilation directory>/gen/third_party/blink/renderer/bindings/core/v8/v8_internal_runtime_flags.h
<compilation directory>/gen/third_party/blink/renderer/bindings/core/v8/v8_internal_runtime_flags.cc
```
## Command-line Switches
`content` provides two switches which can be used to turn runtime enabled features on or off, intended for use during development. They are exposed by both `content_shell` and `chrome`.
```
--enable-blink-features=SomeNewFeature,SomeOtherNewFeature
--disable-blink-features=SomeOldFeature
```
After applying most other feature settings, the features requested feature settings (comma-separated) are changed. "disable" is applied later (and takes precedence), regardless of the order the switches appear on the command line. These switches only affect Blink's state. Some features may need to be switched on in Chromium as well; in this case, a specific flag is required.

## For Embedders
Downstream forks can customize `runtime_enabled_features.json5` without dealing with merge conflicts by adding entries into `runtime_enabled_features.override.json5`. Some examples of how to override can be found in `runtime_enabled_features.override.json5`.

**Announcement**
[PSA: Runtime Features system is now auto-generated from a .in file.](https://groups.google.com/a/chromium.org/d/msg/blink-dev/JBakhu5J6Qs/re2LkfEslTAJ)

**Links**
* [web tests](https://chromium.googlesource.com/chromium/src/+/main/docs/testing/web_tests.md)
* [supportedPlatforms](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/platform/runtime_enabled_features.json5#36)
* [cssProperties](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/core/css/css_properties.json5)
* [virtual test suite](https://chromium.googlesource.com/chromium/src/+/main/docs/testing/web_tests.md#testing-runtime-flags)
* [flag-specific](https://chromium.googlesource.com/chromium/src/+/main/docs/testing/web_tests.md#testing-runtime-flags)
* [trybot (example)](https://chromium-review.googlesource.com/c/chromium/src/+/1850255)
* [LayoutNG](https://docs.google.com/document/d/17t6HjA5X8T5xq1LlKoLEGTn_MioGCdEPpijpJeLalK0/edit#heading=h.guvbepjyp0oj)
* [BlinkGenPropertyTrees](https://crbug.com/836884)
* [blink launch process](https://www.chromium.org/blink/launching-features)
* [Blink extended attribute](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/bindings/IDLExtendedAttributes.md)
* [make_runtime_features.py](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/build/scripts/make_runtime_features.py)
* [runtime_enabled_features.json5](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/platform/runtime_enabled_features.json5)
* [runtimeEnabledFeatureChecks](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/platform/runtime_enabled_feature_checks.cc)
* [make_internal_runtime_flags.py](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/build/scripts/make_internal_runtime_flags.py)
* [code_generator_v8.py](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/bindings/scripts/code_generator_v8.py)
* [virtual/stable](https://source.chromium.org/chromium/chromium/src/+/main:third_party/blink/web_tests/VirtualTestSuites;drc=9878f26d52d32871ed1c085444196e5453909eec;l=112)
* [content/child/runtime_features.cc](https://source.chromium.org/chromium/chromium/src/+/main:content/child/runtime_features.cc)
* [initialize blink features](https://chromium.googlesource.com/chromium/src/+/main/docs/initialize_blink_features.md)
* [controlled by chromium feature](https://source.chromium.org/chromium/chromium/src/+/main:third_party/blink/renderer/platform/runtime_enabled_features.json5;drc=70bddadf50a14254072cf7ca0bcf83e4331a7d4f;l=833)
