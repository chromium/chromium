# Chrome Vulnerability Reward Program (VRP) News and FAQ

[TOC]

## News and Updates

Please report all Chromium security bugs in the tracker using
[Google Bughunters](https://bughunters.google.com/report/vrp) and select
 -> Chrome VRP. (Directly reporting to the Chromium tracker is deprecated.)

Please check here for any news and updates about the Chrome VRP.

* December 2026: Updates for new rules and categories.
* October 2026: Updates for external fuzzer contribution.

## About the Program

The Chrome Vulnerability Rewards Program (VRP) is the "security bug bounty" for
Google Chrome Browser. Please visit the [Chrome VRP Rewards and
Policies](https://g.co/chrome/vrp) page for full details.

### Top Reporters

* [2025](https://crbug.com/473635778).
* [2024](https://crbug.com/386306231).
* [2023](https://crbug.com/1509898).

### Interesting Security Bug Write-Ups

Here are some interesting write-ups of past Chrome security bugs:

* [A Bug's Life: CVE-2021-21225](https://tiszka.com/blog/CVE_2021_21225.html)
* [Exploiting CVE-2021-21225 and disabling
  W^X](https://tiszka.com/blog/CVE_2021_21225_exploit.html)
* [ZIP embedding attack on Google Chrome
  extension](https://readme.synack.com/exploits-explained-zip-embedding-attack-on-google-chrome-extensions),
  by Malcolm Stagg, reporter of CVE-2024-0333

We only post links to articles with the author's consent. Please let us know if
you would like your work to be shared here.

## Best Practices for Security Bug Reporting

To help make the process of security bug triage as efficient and smooth as
possible, please consider the following best practices for Chromium security bug
reports:

* Report issues using [Google Bughunters](https://bughunters.google.com/report/vrp)
  and select -> Chrome VRP.
  * This will allow the bug report to be included in the security bug triage
    queue immediately.
* Include the version number and OS used to reproduce the bug and please
  consider including a bisection.
* The bug must also reproduce on HEAD.

### Proof of Concept (PoC)

* Upload PoC files directly to the report itself as separate attachments.
* Please name the PoC file *poc.html* or *index.html* in the case of multiple
  files.
  * This allows [Security Shepherds](shepherd.md) to run the PoC in ClusterFuzz
  immediately for triage.
* Ensure the PoC is as minimized as possible.
  * This is useful in root cause analysis and also improves the changes of
    reproduction by ClusterFuzz or the Security Shepherd triaging your report.
* Please format your PoCs so they do not require running python as root.
  * Your PoC should be constructed to reproduce locally when at all possible.
* Do *not* provide links to websites (public or unlisted) as PoCs.
  * The PoC should ALWAYS be a file directly attached to the report.
* Example servers should be written only in Python (other languages will lead to
  your report being rejected). Please name your server `server.py` so that it
  can be run without arguments (`python3 server.py`) and serves `poc.html` at
  `http://localhost:8000/poc.html` (with `/gen/` resolving to the build's
  `gen` directory if MojoJS bindings are used).
* Attach a `repro.json` (see the
  [vuln-report-check skill](/agents/skills/vuln-report-check/SKILL.md)) to help
  us reproduce the issue on our infrastructure.

### Patches to simulate a compromised renderer

* Instead of providing a patch, use MojoJS to simulate a compromised renderer.
  * Otherwise, explain why MojoJS is not sufficient.
* Upload a git generated patch with a clear base commit.
* Use process guards (e.g. test the commandline for `--type="renderer"`) if
  code can run in multiple processes.
* Use Sleep() in privileged processes to simulate a race.
* Do not add extraneous logging like `LOG(INFO) << "EXPLOIT SUCCEEDED"`.
* Do not add runloops or change task lifetimes.

### Steps to Reproduce

* Please include clear, concise, numbered steps to reproduce the bug you are
  reporting.
* Provide the full Chrome or d8 command line and any build flags to reproduce.
  * avoid `--enable-experimental-web-platform-features` and
    `--enable-unsafe-webgpu` and instead provide specific feature flags.
* Do not run Chrome in a harness or via CDP.

### Report Attachments

* Do *not* upload attachments as a single compressed file, such as .zip,
  .gzip, or .tar files.
  * Please upload all necessary attachments (PoCs, patch, fix patches, video
    demonstrations, exploits) as individual files on the bug report.
* ASAN stack traces should be symbolized, and include all `additional
  information` fields, and the sanitizer should be built using Chrome's standard
  mitigation and hardening flags.
* Patch.diff files that are not suggested fixes should explain - as part of the
  steps to repro - the reason for the patch, such as to simulate a compromised
  renderer or allow for stable reproduction, such as running the PoC in a loop
  or winning a race condition.
* Do not provide links (public or unlisted) to demonstration videos.
  * If possible, please upload your demonstration video directly to the report.
  * Please keep the video as concise as possible.
    * We do not need to see you loading Chrome or displaying the version page
      multiple times in a video.
  * DO feel free to include music, sound effects, or animal pics in your
    videos. :)

### Test Harnesses

 * Do not provide a custom test harness.
 * Do not modify browser or unittests.
 * Do not run Chrome with a harness, debugging client or shell script.
 * Chrome provides some test binaries you can use directly:
   * `chrome`
   * `d8` (but do not supply experiment features)
   * `pdfium_test`

### Bug Reporting

* Please ensure your report is concise and clearly articulates the bug,
  explaining and demonstrating (through PoC, exploit, and/or video), such as:
  * How the issue is reachable and exploitable by web content or a compromised
    renderer.
  * The security consequences / user harm resulting from exploitation of the
    bug.
* Avoid reporting theoretical bugs: reports that simply state a potential bug
  from static analysis without demonstration of the security issue.
  * These reports will be considered as unactionable and will be closed as
    WontFix (Not reproducible).
* At a minimum, please include the version number and release channel
  (Stable/Beta/Dev) on which you discovered and reproduced the issue you are
  reporting.
  * For a full reward,  please consider performing a full bisection, detailing
    the commit that introduced the issue and / or all the active release
    channels impacted by the bug.
* Bugs must also reproduce on HEAD.
* Focus your report: the robots which perform our initial triage work best when
  provided with a concise report that clearly describes a security bug.
* Empty initial comments will lead to your report being closed and may lead to
  your account being suspended. Do not create placeholder issues.

### Demonstrating controlled read or write

Mojom interfaces to demonstrate controlled reads or controlled writes in
privileged processes or cross-site victim renderers are available in
[vrp_flags.mojom](../../components/vrp_flags/vrp_flags.mojom).

To prove a controlled read or write you must attach four files to your report.
Two show that the bug is real, as in any other report:

* `poc-asan.html` or `poc-mte.html` - a minimized poc that triggers the bug.
  Name it `poc-asan.html` when it triggers an ASAN error, and `poc-mte.html`
  when it crashes a build that uses Arm memory tagging (MTE). Attach only one of
  the two. Only provide an MTE trace where an ASAN build is not feasible for the
  issue.
* `repro.json` - tells our infrastructure how to run the minimized poc: the
  build, command line flags, operating system and Chrome version. We use it to
  confirm the crash.

Two show the higher impact:

* `poc.html` - the page that proves the controlled read or write. It uses the
  bug to read a secret token from the target process, or to write a given value
  to a given location in it, and then reports the attempt through
  `vrp_flags.mojom`, which checks whether it worked.
* `vrp-flag.json` - tells us what `poc.html` proves and how to run it: whether
  it is a read or a write, which process it targets, and the Chrome version,
  operating system and command line it needs.

The exact rules for these files are in the
[vrp-flag.json format](../../agents/skills/vuln-report-check/references/vrp_flag.md).
`vrp-flag.json` looks like this:

```json
{
  "flag": "read",
  "params": {
    "process": "browser",
    "poc": "poc.html",
    "chrome_version": "123.6789.0.1",
    "os": "win",
    "arch": "x64",
    "command_line": [
      "--enable-blink-features=MojoJS",
      "--enable-features=FeatureName"
    ]
  }
}
```

`flag` is `read` or `write`. The fields under `params` are:

* `process` - the process the poc targets (`browser`, `network`, `gpu`, or
  `renderer`)
* `poc` - `poc.html`
* `chrome_version` - the full version of the released version of Chrome the poc
  targets
* `os` and `arch` - the operating system and architecture the poc targets, from
  the supported ones listed below
* `command_line` - the command line arguments needed to run `poc.html`. It must
  include `--enable-blink-features=MojoJS`, because `poc.html` reaches
  `vrp_flags.mojom` over MojoJS. Any other arguments are optional: list only the
  ones the poc needs.

`repro.json` describes the run of the minimized poc only, and must contain every
key of the
[repro.json format](../../agents/skills/vuln-report-check/references/repro_config.md).
`poc` and `build` must be `poc-asan.html` and `asan`, or `poc-mte.html` and
`mte`. `environment`, `patch` and `server` must have the values shown here,
`chrome_version` must equal the one in `vrp-flag.json`, and `operating_system`
must list the system named in `params.os`. The other keys are yours to fill in.
`flags` lists only the switches the minimized poc needs: do not copy
`params.command_line`, and leave out `--enable-blink-features=MojoJS` when the
crash reproduces without it. That tells us whether the bug can be reached
without MojoJS. For the example above, `repro.json` looks like this:

```json
{
  "version": 1,
  "environment": "chrome-desktop",
  "binary": "chrome",
  "build": "asan",
  "flags": [],
  "poc": "poc-asan.html",
  "server": null,
  "patch": null,
  "proposed_fix": null,
  "operating_system": ["Windows"],
  "arch": "x64",
  "chrome_version": "123.6789.0.1",
  "crash_log": null,
  "preconditions": null,
  "user_interaction": null
}
```

For an MTE poc, set `"build": "mte"` and `"poc": "poc-mte.html"` instead. MTE
exists only on `arm64`, so `arch` must be `arm64`.

You may also attach a symbolized ASAN stack trace or MTE crash report and name
it in `crash_log`.

`poc.html` will be loaded from a local server served on `localhost:8000`, with
mojojs files available under `/gen/`. For cross-renderer exploits, `poc.html`
will also be loaded in the victim process with the origin
`victim.test:<port_number>`, where the attacker can request an arbitrary
number of port numbers. If your poc reliably hits the VRP flag, your report
will be eligible for the controlled read or controlled write reward.

If the controlled read or write is not reproducible or not reliable, but the
minimized poc does trigger an ASAN or MTE report, your issue will receive the
standard reward.

The controlled read or controlled write poc must be included in your initial
report - we will not consider submissions added at a later time.

Your poc must target a released version of Chrome Stable, Beta or Dev. We will
not accept submissions that target Canary or local builds.

At this time we do not accept controlled read/write submissions where either
poc needs a patch to Chrome or a server of its own, or is split over several
files. You may still attach a suggested fix patch.

Supported operating systems and architectures (with default hardware mitigations
enabled):

* `win` - Windows 11 on `x64` or `arm64`
* `mac` - The latest release of MacOS on `arm64`
* `linux` - The latest release of Debian stable w/wayland on `x64` or `arm64`

Non-standard, debugging or unsafe command line flags and features are not
accepted.

### Reporting chains for combined impact

We are interested in chains of S2 or S3 bugs that cause S1 or S0 impact.
Every component issue must be previously unknown to Chrome for the chain
to be eligible for a reward.

Please report each individual bug in the chain as distinct bugs including the
information we need to reproduce each bug in isolation. Once you have done so,
create an additional vulnerability report that describes how the components
chain together and refers to each bug for its details. Attach a video or logs
showing the chain, and the command line, Chrome version, Operating System and
hardware that you've used to demonstrate the full-chain exploit. Finally, add
the
[Security-Request-Exploit-Assessment](https://issues.chromium.org/hotlists/8186895)
hotlist to the issue (you can do this after it has been filed).

### Contributing Fuzzers

We welcome contributions of blackbox fuzzers with a proven track record, and
will run them on our clusterfuzz infrastructure so that reports are created
automatically. To submit a fuzzer please first submit three valid security
vulnerabilities found with the fuzzer using our normal processes. Once three
vulnerabilities have been confirmed, and did not dupe against our internal
fuzzers or AI tools, you are welcome to submit your fuzzer. Reach out to
fuzzing@chromium.org with details of your fuzzer and links to the previously
submitted vulnerabilities.

All issues reported by hosted fuzzers are eligible for baseline rewards
and a fuzzer bonus, as outlined in our [VRP Rules page](https://bughunters.google.com/about/rules/chrome-friends/chrome-vulnerability-reward-program-rules#fuzzer-bonus).

## Frequently Asked Questions (FAQ)

### Scope / Reward Eligibility

#### What features are definitively out of scope?

This list is not exhaustive but should help reporters focus on issues in Chrome:

* *V8 features marked as Experimental*. Security bugs that are specific to V8
    Experimental features are not eligible for Chrome VRP rewards. The
    experimental status of a V8 feature will be denoted in the flag definition
    in source code, in the flag description in the help menu, or via a printed
    message at runtime.
* *Swiftshader* is deprecated and only supported for limited test and debug
    environments.
* *WebNN* is undergoing security hardening. Issues are only eligible for the VRP
    if they are reproducible when the compiler utility process and sandboxed
    LiteRT runtime are enabled (`webnn::IsWebNNUnsafe()` returns `false`).
* *Unsafe Flags*. Any flags which show a warning infobar that they present a
    risk to the user are not in scope. These flags are intended for testing and
    debugging only.
* *--single-process* mode is purely for test and debugging and can lead to
    races and ownership issues that do not manifest in multi-process mode.
* *Field Trial Parameters*: forcing field trial parameters to values Chrome does
    not intend to ship is not in scope. This includes overriding urls for
    Google-hosted trusted web contents.

#### My report was closed by a robot?

Incoming security reports are automatically checked against our threat model,
FAQs and reporting standards. Reports may be closed as invalid for several
reasons and the robot is designed to limit disclosure of its reasoning when
closing issues.

The following can lead our robots to reject reports:

* Describing both a security problem and a non-problem (e.g. reporting both a
  UAF and a safe CHECK crash):
  * Remove discussion of the safe crash and focus on the UAF, then resubmit.
* Long reports with theoretical impacts:
  * Remove unproven discussion and resubmit a brief, concise report.
* Reports of memory safety issues lacking a full symbolized ASAN stack:
  * Attach a symbolized ASAN stack showing the issue affects Chrome and
    resubmit.
  * Prove the issue using the `--vrp-flags` mode and resubmit.
* Reports that use unittests or browser_tests to demonstrate an issue:
  * Prove that the issue affects Chrome by using a poc.html or poc.js.
* Use the vulnerability report skill in the Chromium repository to provide
  local feedback that could improve your report.

We generally do not respond to closed security issues but you are encouraged
to resubmit your report after making it more concise, clearly describing the
security problem, and adding necessary pocs and traces as attachments.

#### How do I know if my bug report is possibly eligible for a VRP reward?

* All validated, [qualifying vulnerability
  reports](https://g.co/chrome/vrp/#qualifying-vulnerabilities) are
  automatically considered for a reward once they are accepted. At which point you
  will see the reward-topanel hotlist signifier added to your bug report. This
  indicates that it will be reviewed at a Chrome VRP panel meeting for a
  reward decision.
* The bug will be updated again once the panel has made a reward decision.

#### I want to report a bug through a broker / not directly to Chrome.

* We believe it is against the spirit of the program to privately disclose
  security vulnerabilities to third parties for purposes other than fixing the
  bug. Consequently, such reports will not qualify for a reward.

#### What if someone else reported the same bug?

* Only the first actionable report of a security bug that we were previously
  unaware of is eligible for a potential VRP reward. In the event of a duplicate
  submission, the earliest actionable report in the tracker is considered the
  first report.
* If the issue is discovered by one of our internal tools within seven days of
  your report, it is considered a known issue and is not eligible for a reward.

#### What does actionable report mean?

* A security bug report is only considered actionable once it contains
  appropriate information that allows for validation and triage, such as a
  minimized test case / PoC, steps to reproduce, a symbolized stack trace,
  and/or other demonstrable evidence of the security bug being reported.
* A report lacking this actionable information and does not allow us to
  reproduce the issue to validate and investigate the bug is not considered to
  be a complete, actionable submission.

#### Are bugs in unlaunched features / behind command line flags VRP-eligible?

* Yes, we are interested in bugs in any code that has shipped to even a fraction
  of our users.
* *The only exception at this time are security bugs in V8 behind
  --experimental*; this flag is for early and experimental V8 development
  efforts and this configuration should not be used in production. *Security
  bugs specific to this configuration are not eligible for Chrome VRP rewards.*
* Please ensure you include what command line flags are required to trigger the
  bug in your report and remove any unnecessary flags.
* The report will be triaged with the appropriate security
  severity and as Security_Impact-None. This categorization of
  Security_Impact-None does not impact the potential reward amount.
* Please note that these security bugs do not have the same SLO to fix as bugs
  impacting Stable, Beta, or Dev. The only expectation is that the bug is fixed
  before the feature is exposed to users, such as part of an origin trial or
  field experiment.

#### What about bugs in channels other than Stable?

* We are interested in security bugs in Stable, Beta, and Dev channels because
  it's best for everyone to find and fix security bugs before they impact Stable
  channel users.
* We do, however, discourage hunting in Canary or Trunk builds. These do not go
  through release testing and exhibit short-lived regression that are typically
  identified and fixed quickly. Reports of bugs in new code in trunk may collide
  with on-going work of the engineers as part of "trunk-churn".
* Reports for bugs in newly landed code on Trunk / Head landed within seven days
  of the report are not eligible for VRP rewards.

#### Are bugs in third-party code in scope and eligible for VRP rewards?

* Yes, we are interested in reports for bugs in our third-party components, such
  as libxml, sqlite, and image and compression libraries. The security impact
  must manifest in and result in security consequences in shipped configurations
  of Chrome.
* Reports should demonstrate that the vulnerable code is reachable in Chrome.
* We are interested in rewarding any information that enables us to better
  protect our users. In the event of bugs in an external component (such as an
  upstream dependency), we require that you file a bug directly with the
  vendor or maintainer for that component, so that the product or project owners
  can set about fixing the bug immediately.
* This also ensures that you have direct access to the status of the report, can
  directly communicate with that vendor or project owner, and receive credit or
  acknowledgement (if they have such a mechanism to do so).

#### Which operating system or third party driver code is in scope for VRP rewards?

* Chrome makes some OS and driver code reachable through web APIs so security
  issues that are reachable in these components are eligible for a reward.
* Issues in operating system code must reproduce on the latest version of the OS
  running on the latest hardware, with the default set of mitigations (such as CET)
  enabled. 32 bit operating systems are not in scope for the VRP.
* Issues in third party driver code are accepted if: they reproduce on the latest
  version of the driver; the driver receives timely security updates; affected
  devices must run the latest operating system version; devices must be released within
  the last three years and hold significant market share.

#### Can I submit my report(s) and provide a working exploit or proof of r/w later?

* The panel assesses the report you provide initially and does not take late
  additions into consideration.

#### Will you reward for types of bugs that are not specifically listed?

* Yes. We are interested in rewarding any information that enables us to better
  protect Chrome users. Reward amounts are based on the potential security harm
  of the bug being reported and the quality of the report.

### Report Status / Bug Lifecycle

#### What happens after I report a security bug to you?

* Please see [Life of a Security Issue](life-of-a-security-issue.md).

#### My bug was triaged incorrectly?

* We are human. If you disagree with the severity assessment of an issue please
  comment on the issue and add it to the
  [Security-Severity-Reassessment-Request](https://issues.chromium.org/hotlists/8059196)
  hotlist (id:8059196) which will enter the issue into a queue that is reviewed
  on a weekly basis by the security team. Access to the hotlist is restricted to
  people on our [VRP Updates List](#updates-on-the-vrp). Join the group to gain
  permission to add the hotlist.
* You must refer to our severity guidelines when making a request to reassess
  severity. Pointing to previous issues will result in your request being denied.

#### My bug was Fixed and the team hasn't marked it Fixed?

* Identify when the issue was fixed. You can use `git bisect` or Chromium's
  `bisect-builds.py` to help locate when the issue went away. Add this evidence
  to the bug, ideally identifying the CL which fixed the issue.
* Give the team a week to close the issue themselves.
* If, after a week, the issue is still open, add it to the
  [Security-Fixed-Issue-Request](https://issues.chromium.org/hotlists/8059017)
  hotlist (id:8059017) where it will be addressed by the security team on a
  weekly basis. Access to the hotlist is restricted to people on our
  [VRP Updates List](#updates-on-the-vrp). Join the group to gain permission
  to add the hotlist.

#### Will I receive a CVE for my bug?

* If the issue you report was an exploitable security bug impacting Stable or
  older version of Chrome, and it was the first actionable report of that
  issue, your bug will be issued a CVE at the time the fix ships in a Stable
  channel update of Chrome.
* The CVE number will be updated directly on the report itself and listed in
  the Chrome Browser release notes for that Stable channel update.

#### My bug got a CVE but I didn't get a reward?

* Chrome sometimes issues a CVE then later reexamines a report and determines
  that it does not have security impact. Chrome does not routinely revoke
  CVEs when this happens, but does update the bug status to reflect our new
  assessment.

### Disclosure / Report Visibility

#### What if I disclose the bug publicly before you have fixed or disclosed it?

* Please read [our stance on vulnerability
  disclosure](https://about.google/appsecurity/#:~:text=Google's%20vulnerability%20disclosure%20policy,a%2090%2Dday%20disclosure%20deadline)
* Essentially, our pledge to you is to respond promptly and fix bugs in a
  sensible timeframe, and in exchange, we ask for a reasonable notice of
  potential disclosure.
* Disclosures that go against this principle will usually not qualify for a VRP
  reward, but we will evaluate them on a case-by-case basis.

#### When will the bug I reported be publicly disclosed?

* Most security bugs are automatically opened for public access 30 days after
  the bug is closed as Fixed, meaning the fix commit is landed on Chromium main.
* Our automation removes the view restrictions, opening the report for public
  visibility at that time.

#### Can you keep my identity confidential from the public?

* Your email address is obscured by default (by elision) in the Chromium bug
  tracker and is not revealed once the bug is publicly disclosed.
* If you do not want to receive public acknowledgement for your report, please
  let us know in the report or before the issue is listed in the release notes.
  * We will credit the finding to "anonymous" researcher or we are happy to
    credit it to whatever pseudonym or tag you provide to us.
* If you receive a VRP reward for your report and accept it, Google or Bugcrowd
  (depending on who you select to process your VRP reward) will need to
  privately collect some identifying information to process your reward
  payment.

#### Can you keep my report under Security Embargo?

* Security Embargo prevents issues from being disclosed beyond the security team
  and engineers working to resolve the bug. Once the issue is fixed, the
  (Security Notify) community of embedders and developers of other
  Chromium-based products are reliant on the access to bug reports. Because
  Security Embargo restricts this access indefinitely, it is used only on a
  specific case-by-case basis, such as when the bug should never be publicly
  disclosed.

### Rewards / Reward Decisions

#### My bug was rewarded under older amounts, will you pay the difference?

* We often increase reward amounts and introduce new bonus opportunities. We
  reward bug reports based only on the rules that were in effect at the time of
  bug submission and VRP Panel assessment.

#### The exploit market pays more for bugs!

* Yes, we are aware that the exploit brokers, underground markets, three cats in
  a trenchcoat on your local street corner may pay more for bugs. We understand
  that many pockets of society may pay you more money to purchase information
  about the vulnerabilities you may find or exploits you develop. These people
  buy vulnerabilities and exploits for offensive purposes to target people
  using Chrome across the internet. We believe the reward you get under those
  circumstances comes with strings attached -- including buying your silence
  and accepting that any bug you sell may be used to target other people without
  their knowledge, such as activists, dissidents, and vulnerable populations.
* We understand our reward amounts may be less than these alternatives, but we
  also believe we provide additional benefits when reporting directly to us,
  such as public acknowledgement of your findings and skills, the opportunity to
  engage directly with the security team and engineers working to resolve your
  bug, a quick resolution and seeing a fix you contributed to go out into the
  world, the opportunity to publicly discuss/blog/present/share your amazing
  work, and *the knowledge that you are helping keep Chrome secure for billions
  of people across the world*!
* Also, many of our researchers receive gifts of swag and are invited to events.
* You'll additionally have the peace of mind to know your bug findings were
  never used by shady people for nefarious purposes.

#### I provided a new POC or new information-- will you increase the VRP reward?

* Not generally, unless there are expectional circumstances. Criteria for Chrome
  VRP reward decisions is inclusive of information included in the initial
  report to the time the bug is fully resolved. Information that is provided
  after the bug is resolved and assessed by the VRP does not benefit the
  effective and efficient investigation and fix of the bug and should not be
  expected to impact VRP reward assessment or reassessment.
* We want to incentivize the earliest reporting of security issues, however,
  security bug reports should only be submitted once they are fully inclusive
  of all necessary aspects of a security bug report to allow for validation
  triage, and resolution. If you can demonstrate an issue is not mitigated or
  can be reliably reproduced and triggered remotely, that should be
  demonstrated as part of the initial report or within the period of
  investigation and fix.

#### When will I receive my reward?

* Once the bug has been assessed by the VRP Panel, the bug report is updated
  with a reward decision and information.
* There are two options for payment of a VRP Reward -- direct through Google
  or through Bugcrowd. Bugcrowd rewards are issued faster and involve less
  busywork for you so it is our recommended approach.
  * Through Bugcrowd (*preferred*):
    * You must already have or create a new Google
      [Bughunters](https://bughunters.google.com/profile) profile.
      (Please note, you can set your Bughunters profile to be private if you
      prefer to not have a public profile).
    * Associate your Bughunters profile with the email address you use for
      reporting Chrome security issues.
    * Have a Bugcrowd account or [register](https://bugcrowd.com/user/sign_up)
      with Bugcrowd.
    * In your [Bughunters profile](https://bughunters.google.com/profile)
      change your `Payment Options` from `Legacy` to `Bugcrowd` and enter the
      email address for your Bugcrowd account (and hit `Save`)!
    * Future reward payments will be sent to Bugcrowd for processing and you
      will receive an email directly from Bugcrowd to accept those rewards.
  * Through Google:
    * If this is your first VRP reward for a Google program, a member of the
      finance p2p-vrp team will reach out to enroll you in the Google payment
      system.
    * VRP payments are handled by the p2p-vrp finance team. Once you have been
       enrolled, you will receive you payment within 1-2 weeks of a reward
      decision.
    * Please reach out to p2p-vrp@google.com with questions about the payment
      enrollment process or assistance with any payments issues.
*  If at any point you want to change the method by which you receive VRP reward
   payments, this can be done through your Google Bughunters profile > `Payments
   Options`:
    * Select `Legacy` to receive your payments through Google p2p payments
       processing.
    * Select `Bugcrowd` to select payments through Bugcrowd. Remember you must
      register with Bugcrowd first and enter your Bugcrowd account email in your
      Bughunters profile.

#### I don't agree with the reward amount. Can I get the reward reassessed?

* We try our best to be fair and consistent, but sometimes we miss something in
  our assessment. If you feel that is the case please add a comment explaining
  your position to the issue and add the
  [Security-VRP-Reassessment-Request](https://issues.chromium.org/hotlists/8186354)
  hotlist (id:8186354).

### Updates On The VRP

<a href="join-update-list">
#### I want to get updates on the Chrome VRP and add things to hotlists?

Request to join our [low volume list](https://groups.google.com/a/chromium.org/g/vrp-reporters).

### Other

I have a security-related question that is not listed here.

* This is a statement not a question, but we're happy to help. Take a look at
  the [Chrome Security FAQ](faq.md) to see if your question is answered there.
* Also, if you have not already, please check the [Chrome VRP Rewards and
  Policies page](https://g.co/chrome/vrp).
* If you still need assistance, please reach out to security-vrp@chromium.org.
