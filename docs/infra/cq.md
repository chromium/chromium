# CQ

This document describes how the Chromium Commit Queue (CQ) is structured and
managed. This is specific for the Chromium CQ. Questions about other CQs should
be directed to infra-dev@chromium.org. If you find terms you're not familiar
with in this doc, consult the infra [glossary](glossary.md).


[TOC]

## Purpose

The Chromium CQ exists to test developer changes before they land into
[chromium/src](https://chromium.googlesource.com/chromium/src/). It runs a
curated set of test suites across a curated set of platforms for a given CL,
and ensures the CL doesn't introduce any new regressions.

## Modes

The CQ supports a few different modes of execution. Each mode differs in what
tests it runs and/or what happens when all those tests pass. These modes are
described below.

### Dry-Run

This runs all the normal set of tests for a CL. When the dry-run has completed,
it will simply report the results of the CQ attempt as a Gerrit comment on the
CL and take no further action. This mode is intended to be used as a CL is
developed. Can be triggered via either the `CQ Dry Run` button in Gerrit or by
applying the `Commit-Queue +1` label vote. Passing tryjob builds from a dry-run
can be reused at submit time (see [Build Reuse](#build-reuse)). See
[below](#what-exactly-does-the-cq-run) for the anatomy of a build on the CQ.

### Full-Run

Runs all the same tests as dry-run. If there are no new regressions introduced,
the CL will be submitted into the repo. This mode should only be used when a CL
is finalized. Can be triggered via either the `Submit to CQ` button in Gerrit or
by applying the `Commit-Queue +2` label vote.

### Mega-CQ Dry-Run

This runs a much larger set of tests compared to the previous two CQ modes.
Those run a limited & curated set of tests that optimizes for quick turn-around
time while still catching most _but not all_ regressions. The Mega CQ, on the
other hand, aims to catch nearly _all_ regressions regardless of cycle time.
Consequently, the Mega CQ takes much longer, and should only be used for
particularly risky CLs. Triggered via the `Mega CQ: Dry Run` button under the
three-dot menu in Gerrit.

For a peak under the hood, the Mega CQ determines its test coverage by including
in it the trybot mirrors of all CI builders gardened by the main Chromium
gardening rotations. It also unconditionally applies
`Include-Ci-Only-Tests: true` to its builds (see [below](#options)).

If you find that the Mega CQ isn't covering a build or test config that it
should, please file a general [trooper bug](https://g.co/bugatrooper) for the
missing coverage.

### Mega-CQ Full-Run

Runs all the same tests as the Mega-CQ dry-run. Will submit the CL if
everything passes. Triggered via the `Mega CQ: Submit` button under the
three-dot menu in Gerrit. The amount of builds and tests the Mega CQ runs makes
a passing run much more unlikely than a normal CQ run. Consequently, when
running the Mega CQ, you'll likely want to spot-check the failures listed on
Gerrit for anything that looks particularly relevant to your CL. Then you can use
the normal `SUBMIT TO CQ` button to land once all failures look unrelated.

## Build Reuse

When you trigger a CQ run (`CQ+1` dry-run or `CQ+2` full-run), the CQ checks
whether passing builds from an earlier run on the same patchset (or an
equivalent patchset across trivial rebases or commit message edits) are still
fresh enough to reuse instead of rebuilding from scratch.

Whether a passing build can be reused depends on the target branch and builder:

- **Commit-distance reuse window (`main`)**: Reusable CQ builders targeting
  `main` use a **1300-commit** reuse window rather than wall-clock time. A
  passing build remains reusable as long as `main` has not advanced by more than
  1300 commits since the build ran, even if more than 24 hours have elapsed
  (such as over a quiet weekend or holiday). Conversely, during high-volume
  weekday commit surges, builds expire once `main` advances past 1300 commits.
- **Time-based reuse window (24-hour fallback)**: Milestone release branches,
  builders explicitly opted out of commit-distance reuse, and builders that do
  not emit gitiles commit metadata reuse passing builds for up to **24 hours**
  from when they were created.

## Options

The Chromium CQ supports a variety of options that can change what it checks.

> These options are supported via git footers. They must appear in the last
> paragraph of your commit message to be used. See `git help footers` or
> [git_footers.py][1] for more information.

* `Binary-Size: <rationale>`

  This should be used when you are landing a change that will intentionally
  increase the size of the Chrome binaries on Android (since we try not to
  accidentally do so). The rationale should explain why this is okay to do.

* `Commit: false`

  You can mark a CL with this if you are working on experimental code and do not
  want to risk accidentally submitting it via the CQ. The CQ will immediately
  stop processing the change if it contains this option.

* `Cq-Exclude-Trybots: <trybots>`

    This flag allows you to specify trybots to exclude from running on this CL,
    even if they would otherwise be triggered by default or by directory-based
    rules (location filters). The format for the list of trybots is
    "bucket:trybot1,trybot2;bucket2:trybot3".

* `Cq-Include-Trybots: <trybots>`

  This flag allows you to specify some additional bots to run for this CL, in
  addition to the default bots. The format for the list of trybots is
  "bucket:trybot1,trybot2;bucket2:trybot3".

* `Cq-No-Rebase: true`

  Instructs trybots to check out the patch ref directly without rebasing it
  onto the target branch tip (passes `gerrit_no_rebase_patch_ref=True` to
  `bot_update`). This is intended for testing multi-parent merge CLs (such as
  automated downstream syncs) where auto-rebasing the merged history onto the
  branch tip would attempt to cherry-pick all merged commits individually.

  **Restrictions:**
  * **CQ Dry Runs only**: In CV, this footer is only supported during CQ Dry
    Runs (`CQ+1`). Full CQ runs (`CQ+2`) containing this footer will fail
    immediately.
  * **No build reuse**: Builds executed with this footer are marked as reusable
    only by other dry runs, and cannot be reused by subsequent Full Runs
    (`CQ+2`).
  * **Manual tryjobs**: Supported when triggering tryjobs directly outside CV
    (e.g. via `git cl try` or `bb add`).

* `Disable-Retries: true`

  The CQ will normally try to retry failed test shards (up to a point) to work
  around any intermittent infra failures. If this footer is set, it won't try
  to retry failed shards no matter what happens.

* `Ignore-Freeze: true`

  Whenever there is an active prod freeze (usually around Christmas), it can be
  bypassed by setting this footer.

* `Include-Ci-Only-Tests: true` or
  `Include-Ci-Only-Tests: <comma-separated-builder-ids>|<comma-separated-tests>`

  Some builder configurations may be configured to run some tests only after
  submission (on CI) and not before submission (in the CQ) by default. Possible
  reasons this might be are that the tests are too slow or too expensive or
  there is insufficient capacity to run the tests for every CL. In order to
  still be able to explicitly reproduce what the CI builder is doing, you can
  specify this footer to run those tests before submission anyway. Specifying
  true will run all such tests on any triggered try builders. Specifying builder
  IDs and tests will run only the named tests defined for the identified CI
  builders on the try builders that mirror those CI builders. A * can be used in
  place of a builder ID or test name to match any builder/test.

  Constructing a footer value manually should generally be unnecessary: tests
  configured to run only on CI will have the necessary footer included in their
  step text and in the build summary when they fail.

  If it is necessary to construct a footer manually, the builder IDs have the
  format of _builder-group_:_builder-name_. _builder-name_ is the name of the CI
  builder that the test is configured for. _builder-group_ is the "builder
  group" of that builder, which is a concept specific to chromium infra. The
  builder group of a builder can be found by going to a build of the builder,
  and finding the `builder_group` property in the `Input Properties` section of
  the `Infra` tab.

* `No-Presubmit: true`

  If you want to skip the presubmit check, you can add this line, and the commit
  queue won't run the presubmit for your change. This should only be used when
  there's a bug in the PRESUBMIT scripts. Please check that there's a bug filed
  against the bad script, and if there isn't, [file one](https://crbug.com/new).

* `No-Tree-Checks: true`

  Add this line if you want to skip the tree status checks. This means the CQ
  will commit a CL even if the tree is closed. Obviously this is strongly
  discouraged, since the tree is usually closed for a reason. However, in rare
  cases this is acceptable, primarily to fix build breakages (i.e., your CL will
  help in reopening the tree).

* `No-Try: true`

  This should only be used for reverts to green the tree, since it skips try
  bots and might therefore break the tree. You shouldn't use this otherwise.

* `Validate-Test-Flakiness: skip`

  This will disable the `test new tests for flakiness.*` steps in CQ builds that
  check new tests for flakiness.

* `Skip-Clang-Tidy-Checks: <check_1>,<check_2>,...`

  This will skip the specified clang-tidy checks. The checks can be specified
  as check name (e.g. `modernize-use-equals-default`) or glob to skip a set of
  checks (e.g. `modernize-*` to skip checks that advocate usage of modern
  language constructs). This option can span across multiple lines, for example:
  ```
  Skip-Clang-Tidy-Checks: google-explicit-constructor
  Skip-Clang-Tidy-Checks: modernize-*,readability-*
  ```

* `Merge-Approval-Bypass: <reason>`

  Bypasses merge-approval check on release branches. Googlers can read more at
  http://go/chrome-merge-process.

* `Max-Compile-Failures: <number>`

  Specifies the number of compilation failures each trybot should collect before
  terminating the build (0 means infinity).

* `Missing-Deps: <mode>`

  Configures how Siso handles missing dependencies (passing
  `-missing_deps=<mode>` to Siso). `<mode>` must be one of:
  * `ignore`: Skip missing dependency checks.
  * `warn`: Print warnings on missing dependencies without failing the build.
  * `error`: Print errors on missing dependencies and continue running remaining
    steps, then fail the build at completion.
  * `fatal`: Fail the build step immediately upon detecting missing
    dependencies.

## Google-internal CQ Builders

A small subset of builders on the CQ are "Google-internal". This means they
compile Google Chrome binaries using internal resources rather than public
builds of Chromium. See [here](../chromium_browser_vs_google_chrome.md) for more
info on the difference between the two types. Such CQ builders have a few
differences compared to most other public builders:
- They only run in full CQ runs (CQ+2 mode) for non-Googlers, and _not_ dry-runs
  (CQ+1 mode). This may lead to a non-Googler's CL passing a dry-run, but
  failing a subsequent full CQ run.
- Their logs are Googler-only. On Gerrit, their failures will post a nondescript
  comment like `This CL has failed the run. Reason: Tryjob has failed`, and
  opening the build directly will lead to a simple `does not have permission to
  view it` error if the user is not a Googler.

You can see the list of such builders on the CQ
[here](../../infra/config/generated/cq-builders.md#required-builders-chrome).
If you're a non-Googler and these are the only builders reporting failures on
your CL, you will likely need the assistance of a Googler to provide the
relevant compile failure from the builder. In such a case, try reaching out to
any Googlers that have reviewed your CL. Otherwise, you can reach out to the
[#halp](https://chromium.slack.com/messages/CGGPN5GDT/) or
[#ops](https://chromium.slack.com/messages/CGM8DQ3ST/) channels on slack.
Googlers can read more about the details of these internal CQ builders
[here](http://goto.google.com/chrome-cq#internal-builders-on-the-cq).

## FAQ

### What exactly does the CQ run?

CQ runs the jobs specified in [commit-queue.cfg][2]. See
[`cq-builders.md`](../../infra/config/generated/cq-builders.md)
for an auto generated file with links to information about the builders on the
CQ.

Some of these jobs are experimental. This means they are executed on a
percentage of CQ builds, and the outcome of the build doesn't affect if the CL
can land or not. See the schema linked at the top of the file for more
information on what the fields in the config do.

The CQ has the following structure:

* Compile all test suites that might be affected by the CL.
* Runs all test suites that might be affected by the CL.
    * Many test suites are divided into shards. Each shard is run as a separate
      swarming task.
    * These steps are labeled '(with patch)'
* Retry each shard that has a test failure. The retry has the exact same
  configuration as the original run. No recompile is necessary.
    * If the retry succeeds, then the failure is ignored.
    * These steps are labeled '(retry shards with patch)'
    * It's important to retry with the exact same configuration. Attempting to
      retry the failing test in isolation often produces different behavior.
* Recompile each failing test suite without the CL. Rerun each failing test
  suite in isolation.
    * If the retry fails, then the fail is ignored, as it's assumed that the test
      is broken/flaky on tip of tree.
    * These steps are labeled '(without patch)'
* Fail the build if there are tests which failed in both '(with patch)' and
  '(retry shards with patch)' but passed in '(without patch)'.

### Why did my CL fail the CQ?

Please follow these general guidelines:

1. Check to see if your patch caused the build failures, and fix if possible.
1. If compilation or individual tests are failing on one or more CQ bots and you
   suspect that your CL is not responsible, please contact your friendly
   neighborhood gardener by filing a
   [gardener bug](https://bugs.chromium.org/p/chromium/issues/entry?template=Defect%20report%20from%20developer&labels=Gardener-Chromium&summary=%5BBrief%20description%20of%20problem%5D&comment=What%27s%20wrong?).
   If the code in question has appropriate OWNERS, consider contacting or CCing
   them.
1. If other parts of CQ bot execution (e.g. `bot_update`) are failing, or you
   have reason to believe the CQ itself is broken, or you can't really
   tell what's wrong, please file a [trooper bug](https://g.co/bugatrooper).

In both cases, when filing bugs, please include links to the build and/or CL
(including relevant patchset information) in question.

### How do I stop the CQ?

There are a few ways to do this. Here are 3:

1. Change the Commit-Queue value from +1 to 0 in Gerrit UI.
2. Upload a new patchset which triggers a new dry run (Ex: git cl upload -d).
3. Code-Review -1. This prevents a CL from landing.

### How do I add a new builder to the CQ?

There are several requirements for a builder to be added to the Commit Queue.

* There must be a "mirrored" (aka matching) CI builder that is gardened, to
  ensure that someone is actively keeping the configuration green.
* All the code for this configuration must be in Chromium's public repository or
  brought in through [src/DEPS](../../DEPS).
* Setting up the build should be straightforward for a Chromium developer
  familiar with existing configurations.
* Tests should use existing test harnesses i.e.
  [gtest](../../third_party/googletest).
* It should be possible for any committer to replicate any testing run, i.e.
  tests and their data must be in the public repository.
* Median cycle time needs to be under 40 minutes for trybots. 90th percentile
  should be around an hour (preferably shorter).
* Configurations need to catch enough failures to be worth adding to the CQ.
  Running builds on every CL requires a significant amount of compute resources.
  If a configuration only fails once every couple of weeks on the waterfalls,
  then it's probably not worth adding it to the commit queue.

Please email bpastene@chromium.org, who will approve new build configurations.

### How do I ensure a trybot runs on all changes to a specific directory?

Several builders are included in the CQ only for changes that affect specific
directories. These used to be configured via Cq-Include-Trybots footers
injected at CL upload time. They are now configured via the `location_regexp`
attribute of the tryjob parameter to the try builder's definition e.g.

```
  try_.some_builder_function(
      name = "my-specific-try-builder",
      tryjob = try_.job(
          location_regexp = [
              ".+/{+]/path/to/my/specific/directory/.+"
          ],
      ),
  )
```

### Why was a test skipped on my CL even though it depends on my change?

Most tests are selected by `gn analyze` based on the build graph. Some tests
additionally declare `location_filters`: a list of path regexps (relative to
`src/`, each must fully match) set via `targets.mixin(location_filters = ...)`
in `//infra/config`. On try builders, such a test is only compiled and run if at
least one file modified by the CL matches one of the regexps; otherwise its step
shows "This test is not being run because no file affected by the CL matches its
location_filters". CI builders and Mega CQ runs always run these tests, so
regressions are still caught after submission.

## Flakiness

The CQ can sometimes be flaky. Flakiness is when a test on the CQ fails, but
should have passed (commonly known as a false negative). There are a few common
causes of flaky tests on the CQ:

* Machine issues; weird system processes running, running out of disk space,
  etc...
* Test issues; individual tests not being independent and relying on the order
  of tests being run, not mocking out network traffic or other real world
  interactions.

The CQ mitigates flakiness by retrying failed tests. The core tradeoff in retry
policy is that adding retries increases the probability that a flaky test will
land on tip of tree sublinearly, but mitigates the impact of the flaky test on
unrelated CLs exponentially.

For example, imagine a CL that adds a test that fails with 50% probability. Even
with no retries, the test will land with 50% probability. Subsequently, 50% of
all unrelated CQ attempts would flakily fail. This effect is cumulative across
different flaky tests. Since the CQ has roughly ~20,000 unique flaky tests,
without retries, pretty much no CL would ever pass the CQ.

## Traffic

The amount of traffic on the CQ has grown substantially over the course of 2026.
Throughout 2025, a typical weekday saw roughly 2,400 CQ attempts (dry-runs +
full-runs). By November 2026, that had more than doubled to roughly 5,500. And
early December 2026 saw days with over 7,000:

![CQ attempts per 24h](images/cq_attempts_per_24h.png)

## Help!

Have other questions? Run into any issues with the CQ? Email
infra-dev@chromium.org, or file a [trooper bug](https://g.co/bugatrooper).


[1]: https://chromium.googlesource.com/chromium/tools/depot_tools/+/HEAD/git_footers.py
[2]: ../../infra/config/generated/luci/commit-queue.cfg
