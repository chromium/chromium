# Security Model for Enterprise File Obfuscation (`/components/enterprise/obfuscation`)

This component temporarily obfuscates enterprise downloads on disk while
WebProtect deep scanning completes, then restores them once scanning finishes.
It is intentionally an **access deterrent** to discourage accidental opening
before a verdict arrives, **not** confidentiality encryption against a local
attacker. See
[utils.h](/components/enterprise/obfuscation/core/utils.h) for the documented
design intent.

## Scope

This security model covers
[/components/enterprise/obfuscation/](/components/enterprise/obfuscation/) and
its subdirectories (excluding unit tests).

## Non-Vulnerabilities (Out of Scope)

- **Ephemeral in-memory key management / non-cryptographic confidentiality**:
  - **Out of scope**: Reports claiming weak key management, missing OS keyring
    or persistent key storage, or local recovery of obfuscated download bytes
    using the process-lifetime ephemeral in-memory base key. The in-memory base
    key and per-file key derivation are intentionally a lightweight access
    deterrent, not protection against a local attacker with memory or disk
    access.
  - **In scope**: Memory-safety vulnerabilities (such as out-of-bounds
    read/write or use-after-free) when parsing headers or obfuscated chunks.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).
