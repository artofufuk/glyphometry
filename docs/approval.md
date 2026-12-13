# two-key approval for font copies

The publisher signs an [ownership claim](ownership.md) on the original
font. A second key approves a specific set of issued copies. Each
recipient gets a small inclusion proof for one copy. A verifier needs
both a trusted checkpoint for the current set and a trusted copy ticket.

A stolen publisher key alone cannot add a new copy to an approved set.
A different, genuinely approved copy also fails when checked against the
intended ticket. An exact duplicate of the authorized bytes passes. A
signature can detect a missing or changed record at verification time.
It cannot control a recipient's editor, prevent copying or establish
legal ownership.

## check the public example

Build with OpenSSL 3 or later, `GLYPHOMETRY_BUILD_TYQ=ON` and the CLI
enabled. The two example signatures were created with Apple CryptoKit
using disposable keys. No password or private key is needed here.

~~~sh
tyq=build/glyphometry-tyq
sample=fixtures/ownership
font=fixtures/components/before.ttf
work=$(mktemp -d)
pub=$(cat "$sample/publisher.txt")
authority=$(cat "$sample/authority.txt")
"$tyq" start-approval "$pub" "$authority" "$sample/example.gma" "$work/trust"
ticket=$("$tyq" prove "store:$work/trust" "$sample/example.gma" \
  "$work/one.gmp" "$font" "$sample/example.gmow")
"$tyq" approved "store:$work/trust" "$ticket" "$work/one.gmp" \
  "$font" "$sample/example.gmow"
~~~

Expect `signatureVerified` and `approvalVerified` to be true. The
public example tests interoperability. Never use its addresses as trust
anchors for customer fonts.

## issue and approve

Run the following local exercise from the repository root with a test
font. In production use separate devices and custodians. Keep both
private keys, the approval store and the order register outside the
repository. Never send secrets to a model or include them in an archive.
The approval operator must independently confirm the publisher address,
owner, source digest, copy ID and order before including the copy.
Blindly approving every submission defeats the second control.

~~~sh
umask 077
work=$(mktemp -d)
tyq=build/glyphometry-tyq
mcp=build/glyphometry-mcp
"$mcp" --request examples/typeface/studio.json --out "$work/design"
pub=$("$tyq" keygen "$work/publisher.tyqkey")
authority=$("$tyq" authority-keygen "$work/authority.gmakey")
"$tyq" stamp "$work/publisher.tyqkey" "Example Studio" \
  "$work/design/font.ttf" "$work/one.ttf"
"$tyq" owner "$pub" "$work/one.ttf"
"$tyq" approve "$work/authority.gmakey" "$pub" "$work/list.gma" \
  --font "$work/one.ttf"
~~~

Repeat `--font` for more copies. For fonts that must stay byte-exact
use `attest` and `--detached FONT RECORD.gmow`. An existing DSIG can
then stay intact. One list accepts at most 65,536 distinct entries from
one publisher. Give an optional `--expires UNIX_SECONDS` to apply an
exclusive UTC expiry to the entire edition. Omitting it makes the edition
valid until replaced locally. Expiry needs a trusted system clock.

## establish trust and issue a receipt

On first enrollment the operator authenticates the `tyq1` publisher
and `gak1` approval addresses and confirms the intended initial list
through a separate trusted channel. The following exercise uses the
values from the same local session.

~~~sh
"$tyq" start-approval "$pub" "$authority" "$work/list.gma" "$work/trust"
current="store:$work/trust"
ticket=$("$tyq" prove "$current" "$work/list.gma" "$work/one.gmp" "$work/one.ttf")
"$tyq" approved "$current" "$ticket" "$work/one.gmp" "$work/one.ttf"
~~~

Keep the expected ticket with the order in a trusted register. A ticket
supplied by the party presenting the font cannot select the intended
order. Deliver only the font or its encrypted envelope and the matching
`.gmp` proof, plus a `.gmow` for detached mode. The list stays with
the operator. A verifier can receive the checkpoint through a trusted
channel and pass the literal `gma1@…` value in place of `store:DIR`.
A literal pin selects one fixed edition. It never updates on its own.

Use `approved` where both signatures are required. `owner` checks a
publisher claim alone. Require a zero exit status and an affirmative
`approvalVerified`. Never retry with a weaker command after a failure.

## encrypted transport

With [TTS](tts.md) enabled, the recipient generates a separate private
key and gives the publisher its authenticated public address. In this
local exercise the same machine plays both roles.

~~~sh
tts=build/glyphometry-tts
recipient=$("$tts" keygen "$work/recipient.ttskey")
receipt=$("$tts" seal-approved "$work/publisher.tyqkey" "$recipient" \
  "$current" "$ticket" "$work/one.gmp" "$work/one.ttf" "$work/one.tts")
"$tts" open-approved "$work/recipient.ttskey" "$current" "$ticket" \
  "$work/one.gmp" "$receipt" "$work/one.tts" "$work/received.ttf"
cmp "$work/one.ttf" "$work/received.ttf"
~~~

For a detached claim append the record path to both commands. The
approval proof selects a copy. The independent TTS receipt selects an
exact delivery. `open-approved` checks the proof and envelope before
requesting a password. It verifies the decrypted copy before publishing
the output file. There is no automatic fallback to plain `open`.
TTS v1 remains compatible with earlier readers. A recipient holding the
decryption key can still choose a different reader.

## limited review

For a review without font delivery, keep all files and the server on
the operator's machine. The [fixed preview](ownership.md#fixed-preview)
accepts a dual approval at startup.

~~~sh
"$mcp" --approved-preview "$work/one.ttf" "$current" "$ticket" "$work/one.gmp" "İZ AVA"
~~~

Only `font_owner` and `preview_owner` are available. Each call checks
expiry and rechecks the local store when one was selected. A changed
checkpoint stops the session from returning further samples. Restart
with the new proof. Previously delivered pixels remain available to
their recipients.

## withdraw or renew

Each successor is a complete replacement list. Include every retained
copy and omit withdrawn ones. Use `--empty` explicitly to withdraw all.

~~~sh
"$tyq" approve "$work/authority.gmakey" "$pub" "$work/next.gma" \
  --previous "$current" --empty
"$tyq" update-approval "$work/trust" "$work/next.gma"
"$tyq" approval-head "$work/trust"
# This call must now fail.
"$tyq" approved "$current" "$ticket" "$work/one.gmp" "$work/one.ttf"
~~~

Each update checks the signature, keys, complete set, next edition and
previous header digest. It creates a new numbered header exclusively.
Concurrent attempts at the same number cannot overwrite each other.
On each load the stored chain is replayed from the original checkpoint.
A missing intermediate entry, wrong parent or altered signature fails.
The store supports 65,536 editions. Protect the directory with operating
system access controls. Distribute updates to every verifier.

Renew proofs for retained copies with `prove` against the new list.
The ticket stays the same. If you manage state in another application,
`advance-approval CHECKPOINT NEXT.gma` prints the validated next pin
without updating the store. For lost keys, stop trusting the old pair
and bootstrap new independent keys through an authenticated channel.

## guard against a restored backup

Record each confirmed checkpoint in a separate, protected register.
For sensitive deployments use `guard:MINIMUM:DIRECTORY` anywhere a
checkpoint is expected. Supply the latest independently retained value
as `MINIMUM`. Read it from the register, never from the directory
being checked or from the party presenting the copy.

Guarded verification also requires a finite signed expiry for each
active edition. In the issuance example add `--expires "$until"` to
`approve`, with `until=$(($(date +%s) + 3600))` for a one-hour window.
Choose a window that limits the time a disconnected verifier can miss
withdrawals. Renew the list, proofs and protected register before it
ends. A missing store, missing minimum, expired edition or open-ended
approval stops proof issuance, approved delivery and preview. The
archive example above intentionally has no expiry and cannot be used
in guarded mode. The clock must be trustworthy.

~~~sh
minimum=$(cat /trusted/register/latest.gmac)
current="guard:$minimum:$work/trust"
"$tyq" approved "$current" "$ticket" "$work/one.gmp" "$work/one.ttf"
~~~

This example assumes a currently approved copy. The entire local chain
must contain that exact signed header at the expected edition. A shorter
history or a different header at the same position fails even if all
local signatures are valid. Later editions must extend that checkpoint.
The verifier still checks the copy against the newest local edition.
The C++ API offers the same test in `approval::replay` with a third
argument. Pass `Validity::require_expiry` to `Permit::open` as well.
A plain `store:` can accept a truncated history. A guard
cannot detect a missing update after its minimum, or replacement of
all trusted state. An offline verifier cannot infer a new withdrawal
or revoke a file at another site.

## wire format

All integers below are unsigned big-endian. `H` is SHA-256 with raw
32-byte output. Each commitment binds the exact font bytes and either
the embedded 240-byte GMOW record or the exact detached record.
The mode byte is 01 for embedded and 02 for detached.

~~~text
leaf = H(00 || 47 4d 4f 57 00 01 || mode || H(font) || H(record))
node = H(01 || left || right)
~~~

Sort the leaf digests lexicographically and reject duplicates. Split
each subtree at the largest power of two strictly below its size.
A singleton root is the leaf itself. The empty root is H of the empty
byte string. This follows the binary tree construction in
[RFC 9162 section 2.1](https://www.rfc-editor.org/rfc/rfc9162#section-2.1).
Each edition signs a new set. This is a local policy with chained
checkpoints. It provides no external log or independent timestamp.

~~~text
offset  bytes  field
     0      8  47 4d 41 4c 00 01 00 00
     8     32  GMOW publisher public key
    40     32  distinct approval public key
    72      8  edition starting at one
    80      8  exclusive expiry in Unix seconds or zero
    88      4  number of leaves
    92     32  H(previous signed header) or zeros for edition one
   124     32  Merkle root
   156     64  approval key Ed25519 signature of bytes [0,156)
~~~

A `.gma` file appends the sorted 32-byte leaves to the 220-byte signed
header. A `.gmp` file appends the zero-based four-byte leaf index and
the sibling digests from the leaf to the root. The verifier derives
directions and path length from count and index. It rejects extra or
missing bytes. Proof size is 224 to 736 bytes. A `.gmah` file contains
one complete signed header.

~~~text
checkpoint = gma1@PUBLISHER@AUTHORITY@EDITION@hex(H(signed header))
ticket     = gmc1@hex(leaf)
~~~

Hex is lowercase and the decimal edition has no leading zeros.
The local approval key format uses the [TYQ key protection](tyq.md)
with the distinct authenticated header `GMAKEY 00 01` and an independent
Ed25519 seed. This implementation restricts it to approval headers.
The [C++20 API](../include/glyphometry/approval.hpp) is installed with
`glyphometry::tyq`. For a hardware signer supply a callback to
`Batch::publish`. Keep the verified input buffer immutable through use.
Read it once and consume the same bytes after `Permit::verify`.
