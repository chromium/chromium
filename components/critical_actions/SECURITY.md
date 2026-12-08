# Security Model for Critical Action History (`//components/critical_actions`)

This component keeps a local, per-profile record of sensitive actions that an
AI agent performed in the browser, so that browser UI, such as History, can
show them next to the visit they happened on. The record exists so that the
user can audit what the agent did.

<!-- last-reviewed: 2026-12 -->

## Scope

This policy applies to code in `//components/critical_actions/` and
subdirectories. Profile selection and linkouts are covered by
[//chrome/browser/critical_actions/SECURITY.md](/chrome/browser/critical_actions/SECURITY.md).

The component is responsible for:

- Recording the critical actions that producers report, on a best-effort
  basis, and returning them to browser UI.
- Keeping the record free of sensitive data and private to its profile. The
  record itself is sensitive: it reveals, for example, where the user's
  credentials or payment details were used.
- Deleting critical actions when the History they refer to is deleted, and
  only those.

## Adversaries

- **Web content the agent visits.** It can shape what the agent does on the
  page, and it supplies some strings that end up in the record (for example
  WebMCP tool names and titles).
- **A compromised Renderer hosting that content.** It can send the Browser
  false data about its own page, which is not a finding by itself. The
  threats below still apply to anything it can cause beyond its own page.

The component runs only in the Browser process and has no IPC surface.

## Threats

These are the outcomes this component is meant to prevent. Whether a specific
finding is a security bug still depends on
//docs/security/security-for-agents.md; its non-bugs apply here unchanged.

- **Storing sensitive data.** An entry holding the data that an action
  involved (for example credentials, one-time codes, card or address values)
  or page-identifying data (URLs, origins, hostnames, page titles). Entries
  record the action only; any data related to it is reached through a
  linkout.
- **Leaking the record.** Entries becoming readable by web content or by
  another profile, or leaving the device unintentionally (for example through
  metrics or logs).
- **Hiding a critical action.** Web content removing or altering an existing
  entry. An action that is not recorded because of resource limits or a
  failure is a functional bug, not a security bug.
- **Forging or misattributing an action.** Web content creating an entry for
  an action that did not happen, attaching an entry to another page's visit,
  or using strings it supplies to mislead the user or inject markup or URLs
  where entries are displayed.
- **Outliving History deletion.** An entry surviving the deletion of the
  History it refers to.
- **Deleting too much.** A deletion removing entries that the user's request
  did not cover, or web content triggering a deletion.
