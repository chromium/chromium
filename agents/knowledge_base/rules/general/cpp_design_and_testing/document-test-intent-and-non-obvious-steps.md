---
name: general/document-test-intent-and-non-obvious-steps
description: >-
  Flags tests with bare bug-ID-only comments or opaque multi-step flows that
  omit a top-of-test summary of what behavior is verified and inline signposts
  for non-obvious steps and critical checks.
rubric: readability
severity: should_fix
---

**Rule.** For regression tests and non-obvious tests (such as multi-step,
asynchronous, or re-entrant flows), briefly explain the verified behavior,
invariant, or failure mode at the top of the test. When a test comment
references an issue, pair the bug reference with that explanation rather than
leaving a bare link such as `// Regression test for crbug.com/123456.`. In
non-obvious multi-step or async tests, add concise inline signposts for key
phase transitions and the decisive check unless the code is already
self-evident.

**Exempt:** Clear unit or browser tests (regardless of length) whose name and
body already make the verified behavior and assertions unmistakable, and
self-evident statements that need no narration. Do not request bug links on
tests that do not reference an issue.

**Why.** A bare bug-ID comment forces reviewers and future maintainers to open
the issue tracker just to learn what the test covers. Summarizing the goal at
the top and signposting non-obvious steps and decisive checks inline lets a
human skim the test and understand its intent and mechanics immediately, without
weakening coverage during refactors. This complements
`general/document-pass-condition-in-assertion-free-tests`,
`general/document-invalid-condition-in-malformed-data-tests`, and
`general/use-canonical-bug-reference-format`.

## Examples

Bad:

```cpp
// Regression test for crbug.com/40012345.
TEST_F(ClientManagerTest, IgnoresStaleConnectReplyAfterReset) {
  manager().Connect(first_observer());
  manager().ResetForTesting();
  manager().Connect(second_observer());
  fake_service().ReplyToConnect(/*request_index=*/0, Status::kFailed);
  EXPECT_EQ(second_observer().status(), Status::kPending);
  fake_service().ReplyToConnect(/*request_index=*/1, Status::kOk);
  EXPECT_EQ(second_observer().status(), Status::kOk);
}
```

Good:

```cpp
// Verifies that a stale Connect reply from before a client reset is ignored
// and does not reject or overwrite the replacement observer's registration
// (https://crbug.com/40012345).
TEST_F(ClientManagerTest, IgnoresStaleConnectReplyAfterReset) {
  // Leave two Connect requests pending across the reset.
  manager().Connect(first_observer());
  manager().ResetForTesting();
  manager().Connect(second_observer());

  // Critical check: delivering the stale error for the pre-reset request must
  // leave the replacement observer pending rather than failing it early.
  fake_service().ReplyToConnect(/*request_index=*/0, Status::kFailed);
  EXPECT_EQ(second_observer().status(), Status::kPending);

  fake_service().ReplyToConnect(/*request_index=*/1, Status::kOk);
  EXPECT_EQ(second_observer().status(), Status::kOk);
}
```
