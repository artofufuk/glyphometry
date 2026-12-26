# encrypted font delivery

A `.tts` file carries one font to one recipient. A foundry signs the
encrypted delivery with its [TYQ](tyq.md) publisher key. The recipient
can check the signature before unlocking a separate decryption key.
Opening returns the original bytes, including any embedded font metadata.

For a second independent release signature use
[seal-approved and open-approved](approval.md#encrypted-transport).
Those commands require the current checkpoint, the expected copy ticket
and a Merkle proof in addition to the TTS delivery checks.

The SHA-256 of those bytes identifies the font revision. Two files
with the same outlines and different names or timestamps have different
identities. Two deliveries of identical bytes keep that identity and
use fresh encryption. A receipt pins both digests.

Use [seal-copy](ownership.md#one-copy-per-delivery) to issue a freshly
signed GMOW copy in memory before encryption. Its receipt selects the
stamped bytes. Ordinary `seal` preserves the input and its existing
serial, if present. Both commands require a GMOW record, when present,
to verify under the delivery publisher. Opening repeats this check.

## build

Use OpenSSL 3.2 or later with HPKE enabled. The build checks the
provider API. Set both switches explicitly when encryption is required.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DGLYPHOMETRY_BUILD_TYQ=ON -DGLYPHOMETRY_BUILD_TTS=ON
cmake --build build --target glyphometry_tyq_cli glyphometry_tts_cli --parallel 2
~~~

For an installed SDK, request `find_package(glyphometry 0.37 CONFIG
REQUIRED COMPONENTS tts)` and link `glyphometry::tts`. For an optional
feature use `COMPONENTS core OPTIONAL_COMPONENTS tts` and check
`glyphometry_tts_FOUND`. The [C++20 API](../include/glyphometry/tts.hpp)
takes an Ed25519 signing callback. The application owns its trust store,
the signer, the password buffers and the lifetime of the returned font.

## verify a public sample

Run from the source root. This sample was sealed with Apple CryptoKit.
It uses the public [component fixture](../fixtures/components/before.ttf)
and disposable keys. The private keys were discarded. The sample only
exercises public verification. Never trust its address for real deliveries.

~~~sh
sample=fixtures/tts
build/glyphometry-tts verify "$(cat "$sample/publisher.txt")" \
  "$(cat "$sample/receipt.txt")" "$sample/parcel.tts"
~~~

Expect `signatureVerified` to be true and `plaintextVerified` to be false.
The latter is true only after a successful `open`. Reject a nonzero exit
status. An error goes to standard error.

## send and open

This local demonstration plays both roles on one machine with a public
font. For actual delivery, each party creates and keeps its own private
key on its own machine. Authenticate both public addresses through an
independent channel before using them. Use a new recipient key for each
font if other deliveries must stay private when one key is exposed.

~~~sh
umask 077
work=$(mktemp -d)
tts=build/glyphometry-tts
tyq=build/glyphometry-tyq
font=fixtures/components/before.ttf

# Recipient. Give only the ttsr1 address to the publisher.
recipient=$("$tts" keygen "$work/recipient.ttskey")

# Publisher. Establish this tyq1 address with the recipient separately.
publisher=$("$tyq" keygen "$work/publisher.tyqkey")
receipt=$("$tts" seal "$work/publisher.tyqkey" "$recipient" "$font" "$work/font.tts")
printf '%s\n' "$receipt"

# Recipient. Use the saved publisher address and the expected receipt.
"$tts" verify "$publisher" "$receipt" "$work/font.tts"
"$tts" open "$work/recipient.ttskey" "$publisher" "$receipt" \
  "$work/font.tts" "$work/recovered.ttf"
cmp "$font" "$work/recovered.ttf"
~~~

The demonstration leaves its files in `$work`. Use a durable private
directory outside the repository for real keys. Back up encrypted key
records separately. To recover an address, run `glyphometry-tts public
KEY.ttskey` or `glyphometry-tyq public KEY.tyqkey`. Output paths must
be new. Use a private parent directory and a restrictive ACL on Windows.
On POSIX systems the initial mode is at most 0600.

Choose independent, long random passphrases. Prompts suppress echo.
For automation the trailing option `--password-stdin` reads a single
line from redirected input. Use a protected pipe. Never place credentials
in arguments, environment variables, project files or client messages.

For repeat deliveries, keep the expected receipt in an authenticated
order record. Treat a receipt from the same channel as the file as
untrusted until verification. A trusted publisher may have signed
several valid fonts. Pinning the receipt selects exactly one of them.
The recipient address checksum detects typing mistakes. Confirm the
address independently to avoid sending a font to an unintended key.

## wire format

All offsets are zero based. Integers are unsigned and big endian.
The X25519 and Ed25519 fields use their native byte encodings.

~~~text
offset   bytes   value
     0       8   54 54 53 46 4e 54 0d 0a
     8       2   version 1
    10       2   suite 1
    12       4   source length N
    16      32   Ed25519 publisher public key
    48      32   HPKE encapsulated key
    80       N   ciphertext
  80+N      16   GCM tag
  96+N      64   Ed25519 signature
~~~

The file is exactly N + 160 bytes. The source is a standalone TrueType
or OpenType outline font up to 16 MiB, or a TYQ publication up to
16 MiB + 1,432 bytes signed by the same publisher. The outline check
reads the face, basic metrics, outline table presence and coverage.
It does not validate every table, instruction or drawing. Collections
and web font containers must first be converted outside this protocol.

1. Set F to the 64 lowercase ASCII hex digits of SHA-256 over the exact
   source. Set M to bytes 0 through 47 and H to bytes 0 through 79.
2. Use [RFC 9180](https://www.rfc-editor.org/rfc/rfc9180) Base mode
   with DHKEM(X25519, HKDF-SHA256), HKDF-SHA256 and AES-256-GCM.
   The suite identifiers are 0x0020, 0x0001 and 0x0002. Use a new
   sender context per delivery with `info = M || F`. Put the
   encapsulated key in H. Seal once at sequence zero with H as
   associated data. The AEAD output includes its 16-byte tag.
3. Sign `H || ciphertext || tag || F` with pure Ed25519
   ([RFC 8032](https://www.rfc-editor.org/rfc/rfc8032)). Append the
   64-byte signature to the tagged ciphertext. F stays off the wire.
4. Set D to the lowercase ASCII hex SHA-256 of the completed file.
   Encode the 134-character receipt as `tts1@F@D`, with each letter
   F and D replaced by its 64 digits. Supply the trusted publisher
   as a separate 62-character `tyq1` address.

The recipient address uses the same canonical lowercase Bech32m
encoding as [TYQ](tyq.md#publisher-addresses-and-release-history)
with the prefix `ttsr` and 32 raw X25519 public key bytes. The
result has 63 characters. TTS requires canonical field encodings.
The local 84-byte key record uses the [TYQ key protection](tyq.md)
parameters with an eight-byte header `54 54 53 4b 45 59 00 01` and
an independent X25519 private key. A random 16-byte salt and 12-byte
nonce follow the header. Derive a 32-byte wrapping key with scrypt
(N = 131072, r = 8, p = 1). AES-256-GCM authenticates those first
36 bytes as associated data and encrypts the 32-byte private key.
The final 16 bytes are the authentication tag. A recipient record
cannot serve as a signing record.

## verification and limits

Check the framing and expected publisher before allocating the
authenticated snapshot. Match D, append the detached F in place of
the signature and verify that signature. Only then unlock the recipient
key and run HPKE open. Recompute F and check the recovered source
profile before releasing plaintext. A nested TYQ also goes through
its normal publication checks. There is no fallback to unsigned data.

The file reveals the publisher, length and suite. A receipt reveals
a stable font fingerprint and can identify a known font. Keep receipts
private when that matters. Anyone with the recipient private key and
receipt can recover corresponding retained deliveries. A new seal does
not revoke an old one. Track consumed receipts in the application for
single-use workflows. The format cannot prevent copying after opening,
prove a licence or protect an endpoint running modified software.

Private operations stay outside [MCP](mcp-guide.md). An operator may choose
to bind a recovered font after checking its provenance and sharing
rights. See [key custody](../SECURITY.md) and the
[validation record](../VALIDATION.md).
