# iOS Review Checklist

Knowledge Base (KB) rules only fire when their path and content patterns match
the diff, and the KB Checker verifies them separately. This checklist covers
what KB rules cannot express, plus a short safety net for high-severity topics
whose patterns may miss a change.

## Not covered by KB rules

- **Personal data:** Is personally identifiable or sensitive data (account info,
  URLs, form contents) logged, persisted unencrypted, sent off-device, or kept
  longer than needed?
- **Mechanical changes mixed with logic:** Does the change move or rename
  methods, reorder declarations, or reformat code in the same CL as a logic
  change? Ask for the mechanical part in a precursor or follow-up CL
  (`//ios/best_practices.md`, "Modifying Existing and Legacy Code").
- **CL focus:** Does the CL do one logical thing? Suggest splitting unrelated
  changes even when the size is below the presubmit limit.
- **Test hygiene for mocks:** Do tests that create Objective-C mocks or
  autoreleased objects wrap them in `@autoreleasepool` (or reset them in
  `TearDown`) so they do not outlive the objects they observe and leave dangling
  pointers?

## Safety net (also checked by KB rules when their patterns match)

- **Lifetimes and use-after-free:** raw C++ pointers captured in blocks or
  stored across asynchronous UI flows, objects outliving the services they point
  to, and teardown order in `-disconnect` / `-stop`.
- **Retain cycles:** blocks capturing `self` strongly, non-weak delegates, and
  timers retaining their targets.
- **Main sequence:** UIKit, consumer, and mediator calls made from background
  callbacks.

## Overlap with KB rules

Many common iOS issues (block captures, teardown, threading, localization,
accessibility, test helpers) are also checked by KB rules. Report anything you
see anyway: a rule only fires when its patterns match, and duplicates with the
KB Checker's findings are merged in `INSTRUCTIONS.md` Step 4.

Umbrella headers and formatting are enforced by presubmit and need no review
comment.
