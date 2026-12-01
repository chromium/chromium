# Inspector Protocol (`crdtp`) Security

`//third_party/inspector_protocol/` provides the `crdtp` C++ runtime library (linked into both the unsandboxed Browser process and sandboxed Renderer processes) and build-time `.pdl` code-generation scripts; Browser callers use `crdtp` to defend against compromised renderers. It inherits the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md) and [Security for Agents](/docs/security/security-for-agents.md).

## Security Boundaries

*   **Bounded, differential-free wire parsing and dispatch:** Runtime CBOR/JSON parsing, transcoding, and command dispatch must enforce bounded token lengths and nesting depth, strict command-envelope validation, and differential-free top-level map inspection so malformed inputs or duplicate/ill-formed keys cannot corrupt memory or smuggle `sessionId` or `id` fields across Browser, Renderer, and client boundaries (callers must copy shared-memory buffers before validation and check parse status before dispatch).

## Local Non-Bugs

*   **Build-time `.pdl` scripts, schema-only definitions, and structured parse errors:** Offline `.pdl` generator scripts and templates (which do not ship in production binaries), schema-only `.pdl` definitions, structured parse/dispatch error statuses without memory corruption, and synthetic harnesses violating documented C++ caller preconditions.
