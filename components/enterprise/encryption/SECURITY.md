# Security Model for Enterprise Cache Encryption (`/components/enterprise/encryption`)

This directory contains only Browser-process feature flags and policy checks
for enterprise HTTP cache encryption and processes no untrusted input.

The actual implementation and security-sensitive logic live in:

- [/chrome/browser/enterprise/encryption/](/chrome/browser/enterprise/encryption/):
  Browser-side key provisioning for HTTP cache encryption.
- [/services/network/enterprise/encryption/](/services/network/enterprise/encryption/):
  Network Service on-disk HTTP cache encryption implementation.

Detailed threat models and implementation-specific security concerns belong in
those directories.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).
