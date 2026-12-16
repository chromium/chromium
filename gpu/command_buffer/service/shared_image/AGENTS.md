# Shared Image Development Guidelines for AI Agents

See `README.md` in this directory for an overview of the Shared Image
infrastructure.

## Major Architectural Changes

Contributors **MUST** run any major architectural code changes by the Shared Image team before sending them out for review.

Contributors should reach out to the Shared Image team via `graphics-dev@chromium.org` (external) or `shared-image-team@google.com` (internal). One can also reach out on the `#gpu-shared-images` Chromium Slack channel.

Examples of major architectural changes include:

- Modifying core `SharedImageManager`, `SharedImageFactory`, `SharedImageBacking`, or `SharedImageRepresentation` interfaces or lifecycles.
- Adding new backing or representation types.
- Caching or adding pools for performance reasons.
- Introducing new code-paths for specific OS/hardware/driver.
- Changing cross-API interoperability, synchronization, or threading/DrDC invariants.

When a task involves major architectural changes in this directory:

- You **MUST** explicitly inform the user that they must align with the Shared Image team before sending CLs out for review.
- You **MUST NOT** upload or send such a CL for review unless the user confirms they are on the Shared Image team or have already consulted with the team.
