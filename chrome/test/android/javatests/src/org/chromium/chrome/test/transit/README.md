# Public Transit (Transit Layer)

See the documentation of Public Transit in
[/base/test/android/javatests/src/org/chromium/base/test/transit/README.md]
and the authoring and review guidance in
[/base/test/android/javatests/src/org/chromium/base/test/transit/best_practices.md].

This directory contains the **Transit Layer**, that is, the Chrome-specific
Stations, Facilities, Conditions and EntryPoints.

## Reviewing and Ownership

Feature-specific subdirectories are owned by the corresponding feature teams
(while inheriting the parent `OWNERS`). Reviews in this directory can use the
[`public-transit` skill](/agents/skills/public-transit/SKILL.md), which points
to the Public Transit best practices and is also wired via `DIR_METADATA` for
agentic reviews.
