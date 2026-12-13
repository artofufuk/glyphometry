# reporting a security issue

If a font causes a memory error, a resource limit failure or another
potential security issue, keep the file and reproduction details private.

Use the repository's Security tab if it offers private vulnerability
reporting. If that option is unavailable, open an issue titled
`Private security contact requested` with a way for the maintainer to
contact you privately. Leave out the affected input, stack trace and
technical details until a private channel is agreed.

In private, include the revision, platform, compiler, build settings,
smallest reproducer you can share and observed impact. Remove unrelated
information and check the redistribution rights on any font you send.

## signed fonts

Keep signing keys and backups outside the checkout and installed SDK.
The archive scripts exclude the default key suffix and reject files
with a TYQ key header. These checks cannot identify transformed copies
or protect a key added directly to version control.

Confirm the publisher address independently. Pin a release digest to
require specific bytes. A valid signature alone cannot establish the
most recent release or attest to the safety of all font data. For a
lost or exposed key, remove the trust binding and distribute a new
address through a trusted channel. Never attach a key or password to
an issue. See [TYQ verification](docs/tyq.md#publisher-addresses-and-release-history).
