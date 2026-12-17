# //tools/crowbar

Crowbar is a reproducible workflow system for fetching, patching, generating
code, and automatically updating third-party dependencies in Chromium.

This directory contains Crowbar package specifications (`crowbar.txtpb`) that
import cross-repository build tools from CIPD so `chromium/src` Crowbar
workflows can reference them in `stages.output.build.deps` (for example,
`deps { name: "tools/crowbar/cpython3" type: TOOL_BUILD }`).

See
[`//docs/managing-third-party/crowbar-workflow.md`](/docs/managing-third-party/crowbar-workflow.md)
for setting up a Crowbar workflow, and
[`//docs/managing-third-party/README.md`](/docs/managing-third-party/README.md)
for migrating and onboarding third-party dependencies to automated updates.
