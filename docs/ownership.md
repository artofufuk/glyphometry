# signed font ownership claims

GMOW v1 records a public owner name, a publisher key and a random copy
identifier for one exact TTF or OTF file. A byte-for-byte copy of a
stamped font retains this record. A recipient can verify it offline.

Use [two-key approval](approval.md) to require an independent release
signature, select one copy and reject withdrawn approvals after an update.

Confirm the publisher's `tyq1` address through an independent channel.
Keep a private register of the source digest, issued copy ID, delivery
receipt and order reference. Avoid personal data in the public name.
An identifier links a file to an issuance. Anyone holding that file can
redistribute it. A signature alone cannot identify the person who did so,
decide copyright ownership or establish when a work was created.

## choose the output

- For review, keep the font on the owner's machine and send a
  [fixed raster](#fixed-preview). The reviewer receives no font program.
- For a usable copy, [stamp and encrypt](#one-copy-per-delivery) for
  each recipient. After opening, the recipient can copy or edit the font.
- For an existing signed font or an archive that must stay byte-exact,
  issue a detached `.gmow` record. Keep both inputs for future checks.

## verify a public example

Build with `GLYPHOMETRY_BUILD_TYQ=ON` and OpenSSL 3 or later. From
the repository root, check the [CryptoKit sample](../fixtures/ownership/example.gmow).
Its disposable address is for this example only.

```sh
build/glyphometry-tyq owner "$(cat fixtures/ownership/publisher.txt)" \
  fixtures/components/before.ttf fixtures/ownership/example.gmow
```

The JSON includes `signatureVerified:true`, owner `Fixture ıİ` and
copy ID `e1428d116d9d40e8a42ab8ccd1b69504`. On failure the process
reports an error on stderr and exits nonzero. Never infer success from
a name or a table found by an ordinary font inspector.

## sign and verify

Use only fonts you are authorized to sign. This local exercise creates
a disposable key and a sample font. Keep production keys and customer
files in a private directory outside the checkout. Use the interactive
passphrase prompt or a private pipe with `--password-stdin`.

```sh
umask 077
work=$(mktemp -d)
tyq=build/glyphometry-tyq
mcp=build/glyphometry-mcp
"$mcp" --request examples/typeface/studio.json --out "$work/studio"
font="$work/studio/font.ttf"
publisher=$("$tyq" keygen "$work/publisher.tyqkey")
"$tyq" stamp "$work/publisher.tyqkey" "Example Studio" "$font" "$work/copy.ttf"
"$tyq" owner "$publisher" "$work/copy.ttf"
"$tyq" attest "$work/publisher.tyqkey" "Example Studio" "$font" "$work/claim.gmow"
"$tyq" owner "$publisher" "$font" "$work/claim.gmow"
```

Each issuance uses a new random serial, even with the same key and input.
`sourceSha256` covers the original. `fontSha256` covers the font supplied
for verification. `recordSha256` covers the 240-byte record. Supply
`tyq1…@fontSha256` with a previously recorded lowercase digest to require
one exact stamped file. For detached records the font pin alone does
not select a particular issuance. Compare the expected `recordSha256`
or `copyId` separately. Neither mode checks revocation or freshness.

If a font editor removes the private table, embedded verification fails.
A recipient may still have usable outlines. Save the original, signed
copy and issuance evidence. Reissue a claim after intentional changes.

## one copy per delivery

Enable [TTS](tts.md#build) with OpenSSL 3.2+ and HPKE. In this local
example one operator plays both roles. In production the recipient
keeps their private key and shares only the authenticated public address.

```sh
tts=build/glyphometry-tts
recipient=$("$tts" keygen "$work/recipient.ttskey")
"$tts" seal-copy "$work/publisher.tyqkey" "$recipient" "Example Studio" \
  "$font" "$work/order.tts" > "$work/order.json"
```

The publisher stores `order.json` privately. Send the `receipt` field
to the intended recipient through an authenticated channel. The first
digest in the receipt selects the stamped copy. The report also contains
the original `sourceSha256` and the new `copyId`. Only the encrypted copy
is written by the command. Run `seal-copy` on the original for each order.

```sh
# Set receipt to the authenticated receipt string from the publisher.
"$tts" verify "$publisher" "$receipt" "$work/order.tts"
"$tts" open "$work/recipient.ttskey" "$publisher" "$receipt" \
  "$work/order.tts" "$work/received.ttf"
"$tyq" owner "$publisher" "$work/received.ttf"
```

Verification of a TTS envelope alone cannot check the inner claim. On
opening, the reader checks a present GMOW record against the same
publisher. A policy that requires marked deliveries must also require
a successful `owner` check. Ordinary `seal` accepts unmarked inputs
and preserves the bytes of existing marked copies.

## fixed preview

Use the signed copy from the local exercise. Choose the text yourself.
For a remote review, send only the resulting PNG and the public report
if appropriate. The report records what the local verifier observed.
Independent verification of the claim needs the font and trusted key.

```sh
printf '%s\n' '{"name":"preview_owner","arguments":{}}' > "$work/request.json"
"$mcp" --proof-only "$work/copy.ttf" "$publisher" "İZ AVA" \
  --request "$work/request.json" --out "$work/review"
```

Omit `--request` and `--out` to serve the same preview over stdio.
Use `--describe` to inspect this profile. The only tools are
`font_owner` and `preview_owner`. Both take an empty object. The server
prepares the fixed 48 ppem PNG at startup and retains only the raster
and public report. There are no studio prompts, alternative text,
vector proofs, editable sources or font exports. This profile excludes
`--font`, `--tyq` and `--project`.

Use 1 to 24 mapped characters in the supported default outlines.
This is a nominal left-to-right outline sample without shaping, hinting
or kerning. A viewer can save or trace the pixels. Run the server in a
trusted environment. A party with filesystem or process access can
obtain the font through other means.

## record layout

This project-specific format uses a private sfnt table named `GMOW`.
The same bytes can be issued separately. The name is UTF-8, with no
normalization. The length counts bytes. The implementation rejects
malformed sequences, leading or trailing ASCII space, control codes
and selected invisible and bidirectional formatting characters.
Treat all names as untrusted display text. Use the key for identity.

```text
offset  bytes  field
     0      8  47 4d 4f 57 00 01 00 00
     8     32  Ed25519 publisher public key
    40     16  random copy ID
    56      1  name length N, 1 through 119
    57    119  N name bytes followed by zeros
   176     64  Ed25519 signature
```

The [Ed25519](https://www.rfc-editor.org/rfc/rfc8032#section-5.1)
message is the first 176 bytes followed by the 64 lowercase ASCII hex
characters of SHA-256 over the whole original font, without a newline.
The header distinguishes this signature from TYQ and TTS messages.
The issuer must be trusted independently of the record.

Embedding adds 256 bytes. The encoder inserts one 16-byte directory
entry in ascending tag order, advances the old table offsets by 16 and
appends the record. It recalculates the directory search fields and
`head.checkSumAdjustment` following the
[OpenType file format](https://learn.microsoft.com/en-us/typography/opentype/spec/otff).
The verifier checks directory order, table ranges, checksums, padding
and record placement, reverses the insertion and authenticates the
reconstructed original. It rejects a pre-existing GMOW in that original.

Embedding requires a standalone, four-byte-aligned sfnt with canonical
search fields, disjoint tables and valid checksums. A nonempty digital
signature requires the detached mode. An empty eight-byte DSIG v1
placeholder with zero flags is permitted. Both files must fit the
16 MiB font limit. The [C++20 interface](../include/glyphometry/ownership.hpp)
ships with `glyphometry::tyq` and accepts an external signing callback.
