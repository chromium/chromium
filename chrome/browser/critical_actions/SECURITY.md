# Security Model for Critical Actions in Chrome (`//chrome/browser/critical_actions`)

This directory integrates Critical Action History into Chrome: it ties the
record to the user's profile and connects recorded actions to related browser
surfaces through linkouts. It builds on
[//components/critical_actions/SECURITY.md](/components/critical_actions/SECURITY.md),
which covers the record itself; this file adds only what is specific to the
Chrome integration.

<!-- last-reviewed: 2026-12 -->

## Scope

This policy applies to code in `//chrome/browser/critical_actions/`.

This code is responsible for:

- Recording and showing critical actions only for regular profiles, never for
  Incognito or other Off-the-Record profiles, Guest, or System, and keeping
  them confined to the profile they were recorded in.
- Making sure a linkout leads only to a browser page chosen by the action's
  type, or to the conversation the action happened in, and that what it shows
  refers to the site the action really happened on. Web content cannot change
  where a linkout goes or make it refer to a different site or conversation.

## Adversaries

- **Web content, including a compromised Renderer hosting it**, which
  influences data that linkouts are built from.

This code runs only in the Browser process and has no IPC surface of its own.

## Threats

These are the outcomes this code is meant to prevent. Whether a specific
finding is a security bug still depends on
[//docs/security/security-for-agents.md](/docs/security/security-for-agents.md);
its non-bugs apply here unchanged.

- **Recording outside regular profiles.** Critical actions being recorded or
  shown for an Incognito or other Off-the-Record profile, Guest, or System.
- **Crossing profiles.** Data or a linkout of one profile's critical action
  surfacing in another profile.
- **Linkout redirection.** Web content or a Renderer making a linkout lead
  anywhere that the linkout rule under Scope does not allow.
