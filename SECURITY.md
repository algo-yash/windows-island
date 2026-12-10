# Security

## Reporting a vulnerability

Please **do not** open a public issue. Use GitHub's *Security → Report a vulnerability* (private advisory) on this repository, with steps to reproduce and the affected version. You will get a reply within a week; fixes ship as a new release, and the advisory is published afterwards with credit unless you prefer otherwise.

## Supported versions

Only the latest stable release (and the current beta, if any) receives security fixes.

## Design notes

- **No elevation.** The app and its installer run as the current user (`asInvoker`, per-user install). Nothing listens on the network.
- **Updates** are fetched over HTTPS only (TLS 1.2+, no HTTPS→HTTP redirects), from GitHub hosts only, described by a strictly validated manifest, checked by size and SHA-256, re-hashed under a write lock right before launch, and subject to an Authenticode policy (a broken signature is always rejected; signed builds require the same signer). See [UPDATING.md](UPDATING.md).
- **Settings import** validates every line, rejects unknown archive content and path traversal, lists any shortcut widgets (which launch programs) for confirmation, and backs up the current settings first.
- **Start with Windows** uses a quoted path in `HKCU\…\Run`.
- **Crash reports and logs** stay local; see [PRIVACY.md](PRIVACY.md).
- **Code signing:** releases are signed only when a real certificate is configured in CI; unsigned releases say so in their notes. Self-signed certificates are never used to imply publisher trust.

## Known limitations

- Do Not Disturb detection uses an undocumented Windows notification-state API (read-only; it degrades to "unknown" if Windows changes it).
- Until releases are code-signed, integrity relies on HTTPS + the SHA-256 in the manifest, both served by GitHub.
