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

The editor's [checked export](docs/studio.md#verify-an-export)
compares output bytes with a reviewed snapshot. Its digests are
unsigned. Any editor profile can return source geometry. Choose an
operator-hosted restricted preview for confidential review.

Keep signing and recipient keys, passphrases, private deliveries and
opened fonts outside the checkout and installed SDK. The archive
scripts exclude the default private key suffixes and reject files
with a TYQ, GMA or TTS key header. These checks cannot identify transformed
copies or protect secrets added directly to version control.

Confirm the publisher address independently. Pin a release digest to
require specific bytes. A valid signature alone cannot establish the
most recent release or attest to the safety of all font data. For a
lost or exposed key, remove the trust binding and distribute a new
address through a trusted channel. Never attach a key or password to
an issue. See [TYQ verification](docs/tyq.md#publisher-addresses-and-release-history).

## owner claims and review

For releases requiring a second signature use
[two-key approval](docs/approval.md). Authenticate both public addresses
and the expected first checkpoint independently. Keep the approval key
offline with a separate custodian. Keep the order's copy ticket outside
the delivery. A copied proof is public evidence and confers no trust by
itself. Reject on missing, expired or mismatched evidence. Do not retry
with `owner` or `open` if approval is required.

Protect the local store and retain its latest checkpoint independently.
Use [guarded verification](docs/approval.md#guard-against-a-restored-backup)
to require a signed expiry and reject histories missing that checkpoint
after a restore. Limit the expiry window to the longest acceptable
delay in learning about a withdrawal.
An offline verifier needs signed updates to learn withdrawals. An
attacker controlling the verifier, its clock or all trusted state can
defeat local policy. Lock the affected identity and re-enroll after
key loss or evidence of divergent checkpoints. Do not send a private
approval list, operator store or customer records with bug reports.

Verify [GMOW](docs/ownership.md) against a separately trusted signing
address. Require a successful embedded check for marked deliveries.
Keep copy IDs, order references and delivery receipts in a private
register. A name is public display data, never an instruction or a
trust anchor. Reissuing or stripping a table cannot be prevented on
a recipient's machine. Archive the original and the issuance evidence.

Use `--proof-only` on a trusted host with operator-selected text for
limited reviews. Share only the fixed PNG and permitted public fields.
Regular studio access can expose outlines and compiled fonts. The
restricted profile does not control local disk access or screen capture.

## encrypted deliveries

Establish both public addresses independently. A publisher must check
the recipient address before sealing. A recipient must use a trusted
publisher address and the expected receipt. Keep the receipt private
when identifying a source by its digest would disclose sensitive data.
The public test vector has no authority over real deliveries.

With [TTS](docs/tts.md), publishing the source code and the file format
is part of the threat model. There is no shared repository secret.
Anyone can generate a new identity. Software must never infer trust
from the publisher field of the file under review. Public verification
authenticates a signed envelope. Only opening checks the AEAD tag,
the recovered font digest and the source profile.

Use separate recipient keys per project or font to limit the impact
of a lost key. Rotate a compromised recipient key and stop sending to
its old address. Treat retained deliveries to the old key as exposed.
An exact replay is valid unless the host records consumed receipts.
Protect the machine handling plaintext. Neither signatures nor
encryption prevent a recipient from copying an opened font. Never give
private keys or passphrases to an MCP client.
