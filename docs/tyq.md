# tyq

A `.tyq` file carries a static TrueType font and a signed program for
optical sizing. A publisher chooses the spacing curve for each pair and
the smallest horizontal clearance the design must retain. The reader
checks the entire size interval before returning an instance.

Use [TTS](tts.md) to encrypt a signed publication for one recipient.
The outer delivery must have the same publisher as the inner TYQ.

Version 1 runs one bounded operation per pair. It has no jumps, native
code, imports, filesystem access or network operations. The public
[C++20 API](../include/glyphometry/tyq.hpp) also accepts a signing
callback so hosts can keep private keys outside the library.

## build

The optional component uses OpenSSL libcrypto 3.0 or later. Standalone
CLI builds enable it when found. Set the option explicitly to fail
configuration if the provider is missing, or set it to OFF for a build
without the component.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_TYQ=ON
cmake --build build --target glyphometry_tyq_cli glyphometry_mcp --parallel 2
~~~

For an installed SDK, request `find_package(glyphometry 0.36 CONFIG
REQUIRED COMPONENTS tyq)` and link `glyphometry::tyq`.
If the application can run without signed publications, request
`COMPONENTS core OPTIONAL_COMPONENTS tyq` and test `glyphometry_tyq_FOUND`
before linking. The Mac archive lists the required libcrypto path in
`START.txt` when the CLI links it dynamically.

## publish a design

Use a private local directory outside the checkout for the key. Back up
the encrypted key separately. The command prints a checksummed
TYQ publisher address. Keep an authenticated copy of it.

~~~sh
umask 077
mkdir -m 700 "$HOME/tyq-keys"
key="$HOME/tyq-keys/foundry.tyqkey"
cli=build/glyphometry-tyq
pub=$("$cli" keygen "$key")
printf '%s\n' "$pub"
build/glyphometry-mcp --request examples/typeface/studio.json --out trial
"$cli" publish "$key" trial/project.json examples/typeface/optical.json trial.tyq
"$cli" verify "$pub" trial.tyq
"$cli" render "$pub" trial.tyq 3456 trial-54.ttf
"$cli" check "$pub" trial.tyq 3456 trial-54.ttf
~~~

Use `public KEY.tyqkey` to recover the public key with the password.
The interactive prompt disables echo. For unattended signing, the
trailing flag `--password-stdin` reads one line from a protected pipe.
Use a long unique passphrase. The CLI accepts 12 to 1024 bytes without
NUL. A pipe can end with LF, CRLF or EOF. Keep
secrets out of arguments, transcripts, environment variables and
project files. A publish operation unlocks the key once and clears
the input buffer before evaluating the signed program.

Use a directory writable only by the current user. The CLI flushes a
temporary file there, closes it and publishes it under an unused name.
On POSIX systems output files start with mode 0600 or stricter. On
Windows restrict access with the directory ACL. Platforms without an
exclusive rename use a hard link in the same directory. An interrupted
process can leave a private temporary file named `.tyq-*.tyqkey`.

The [example program](../examples/typeface/optical.json) covers 12 to
96 pixels per em. Size arguments are integers in 1/64 pixels per em,
so 3456 selects 54 ppem. Every existing pair must have a matching
instruction whose first control equals the existing adjustment. Use
four equal controls to preserve a static pair. A new instruction may
introduce a pair. The publisher sorts by Unicode scalar pair and
rejects duplicates. Only the compiled outlines and the pair program
are distributed. Keep the editable project separately.

The input is a saved [studio project](studio.md). Only publish fonts
you have permission to distribute. The output TTF uses the same family
and PostScript name at every size. Load instances from memory or
activate one at a time. Cache by publication digest and size. Rendering
is unhinted in the design model. Use an external shaping engine with
the horizontal kern feature enabled for final layout.

## publisher addresses and release history

A publisher address is a lowercase, 62-character [Bech32m](https://bips.dev/350/)
encoding of the 32-byte public key. The prefix is `tyq`, followed by
`1`, 52 five-bit groups in most-significant-bit order with four zero
padding bits, then six checksum symbols. The decoder rejects alternate
spellings, padding and checksum errors. The address identifies a key.
It has no payment, wallet or consensus function.

To sign an update, pass a verified predecessor from the same key.
The publisher may change the drawings or the optical program. Keep
both files for an independent history check.

~~~sh
"$cli" publish "$key" trial/project.json revised.json next.tyq --previous trial.tyq
"$cli" chain "$pub" trial.tyq next.tyq
~~~

`chain` accepts 2 to 64 files in oldest-first order. It checks a root,
every signature, the publisher and each link to the complete preceding
file, including its signature. Use `ADDRESS@SHA256` to pin the final
file. A single `verify` authenticates the parent reference without
checking the named parent. On the C++ side, call `follows` on two
verified snapshots. A publisher can sign multiple children of the same
parent. This offline chain cannot establish which branch is latest.
Keep the expected tip in a separately protected catalogue.

## local trust

Verify the publisher key through a separate trusted channel before
using a received file. A key supplied in the same download can exercise
the reader. Establishing the publisher’s identity requires a separate
trusted source.
Use generated Ed25519 identities and restrict signing access.

* The signature covers the font and all instructions. The embedded key
  must match the caller's trusted key. Verification precedes semantic
  parsing of the program and font.
* Passing `ADDRESS@SHA256` in place of the public key pins one
  release. Store that pin separately. Trusting only the key also
  accepts earlier valid releases. For rotation or compromise, replace
  or remove the trusted key and restart clients. There is no online
  revocation service.
* The signed file is readable. Its signature cannot prevent copying or
  extraction. Standalone TTFs do not retain the signature. Use `check`
  to compare a TTF with a fresh render at the requested size. Two sizes
  may legitimately produce identical bytes.
* Signing does not certify licensing, aesthetic quality or the absence
  of malformed glyph data. The reader checks the supported directory,
  simple glyph profile and GPOS layout. Treat a publisher as a trust decision. A compromised
  host or stolen key and password can defeat local controls.

The representation is specific to glyphometry. It is separate from
[OpenType DSIG](https://learn.microsoft.com/en-us/typography/opentype/spec/dsig).
Generic font editors and operating systems consume the rendered TTF.

## mcp

Only the local operator can bind a signed publication. Start the
server with up to four distinct publication aliases.

~~~sh
build/glyphometry-mcp --tyq iz=trial.tyq "$pub"
~~~

The extra tools are visible only when a publication was verified at
startup. No tool can supply a key, load a path, sign or install a font.

~~~json
{"name":"list_tyq","arguments":{}}
{"name":"render_tyq","arguments":{"publication":"iz","ppem64":3456}}
~~~

Read the first and last ppem from the catalogue. Both tools report the
publication alias, publisher, release digest and signed parent digest.
`releasePinned` records whether the operator supplied an exact release
digest. An empty `parentSha256` denotes a root. Use `chain` to verify
the links themselves. Rendering adds an instance digest, Markdown
report and embedded `font/ttf` resource. The local
`--request FILE --out NEW_DIRECTORY` path supports the same calls.

## mathematical contract

For a signed interval [a,b] and size s, let t = (s-a)/(b-a). Define

~~~text
q(t) = c0 (1-t)^3 + 3 c1 t (1-t)^2 + 3 c2 t^2 (1-t) + c3 t^3
k(t) = floor(q(t) + 1/2)
~~~

The controls are absolute adjustments in design units. The decoder
evaluates the rational parameter using integer arithmetic. The
[range calculation](../src/tyq/curve.cpp) considers all real t in
[0,1], including values between addressable sizes. Monotonicity of
rounding makes endpoints and stationary ordinates sufficient.
The extrema `least` and `greatest` can occur between adjacent grid
points. A sweep of every representable size can still miss them.

For q = A t³ + B t² + C t + D and nonzero A, put E = B² - 3AC.
If E is positive the candidate roots are (-B ± √E)/(3A). At each
interior root the ordinate is

~~~text
(2B³ - 9ABC + 27A²D ∓ 2E√E) / (27A²).
~~~

The sign of x + y√E is immediate when the terms agree. When they
disagree, compare x² and y²E and use the sign of x. This permits
exact comparisons with every rounding boundary, including ties.
The quadratic case uses its rational vertex. Linear, constant and
monotone cubics need only endpoints.

Let H be a rational lower bound on the minimum of right x minus left
x over common contour heights of the decoded outlines. The reader
requires the following for every listed pair.

~~~text
advance + min k > 0
H + advance + min k >= minimumGap
~~~

An unresolved common height or an insufficient lower bound rejects
the publication. A conservative enclosure can reject a valid design.
This statement concerns the horizontal order of a single pair in
design units. It excludes unlisted pairs, substitutions, other
positioning, rasterization, and nonadjacent glyphs. For the sample AV
the endpoint adjustments are -70 and -160. The interior reaches -164,
giving a lower bound of 112. Checking only the endpoints would
overstate that bound by four units.

The report preserves both bounds as rational strings in design units.
`horizontalLower` is the all-size bound. `instanceHorizontalLower`
adds the difference between the current adjustment and `least`.
For AV at 96 ppem these values are 112 and 116 respectively.

## wire format 1

All integers are big endian. A file is one fixed header, N records,
one TTF payload and one signature. No padding or trailing data occurs
between these sections.

~~~text
offset   bytes   field
     0       8   54 59 51 46 4e 54 0d 0a
     8       2   version 1
    10       2   flags 0
    12       4   TTF length, 1 to 16777216
    16       2   first ppem, at least 1
    18       2   last ppem, greater than first and at most 4096
    20       2   instruction count N, 1 to 64
    22       2   reserved 0
    24      32   raw Ed25519 public key
    56      32   SHA-256 of parent file, all zeros for a root
    88    20*N   instructions in strictly increasing pair order
 88+20*N     L   baseline TTF for the first ppem
 88+20*N+L  64   pure Ed25519 signature of every preceding byte

record   bytes   field
     0       2   opcode 1, cubic horizontal pair
     2       2   minimum gap, unsigned
     4       4   left Unicode scalar
     8       4   right Unicode scalar
    12       8   four signed 16-bit controls
~~~

Scalars below U+0020 and surrogate values are rejected. The embedded
TTF has 11 tables in the [writer's layout](../src/font/sfnt_writer.cpp)
and at most 4096 mapped letters. The [profile check](../src/tyq/profile.cpp)
requires long aligned glyph offsets, one horizontal metric per glyph
and unhinted simple outlines. It decodes even the glyphs absent from
the program, checking the stored point bounds, left side bearings and
maximum point and contour counts. It accepts empty noninitial glyphs
with a zero bearing. The runtime permits 256 segments per
referenced outline and 4096 across distinct referenced glyphs.
The generated GPOS for the first size must match the original table.
A render changes only the GPOS data, its directory checksum and the
global checksum adjustment. The static font remains the same length.
The writer records the XAdvance offsets in rule order. With a verified
baseline, a change of D in the GPOS checksum adds D to the data and D
to the directory. Subtracting 2D from the stored adjustment restores
the global sum modulo 2^32 without rescanning the other tables.

The separate local `.tyqkey` v1 file is 84 bytes. It begins with
`54 59 51 4b 45 59 00 01`, a random 16-byte salt and a random 12-byte
nonce. This 36-byte header is authenticated as additional data.
[scrypt](https://www.rfc-editor.org/rfc/rfc7914) derives a 32-byte key
with N = 131072, r = 8, p = 1. AES-256-GCM protects a random 32-byte
Ed25519 seed followed by a 16-byte tag. The key envelope and Ed25519 operations use
OpenSSL. The reader authenticates before deriving an Ed25519 key from
the seed. The local envelope is independent of the public wire format.
Hosts may instead use a dedicated key through the signing callback.
See [RFC 8032](https://www.rfc-editor.org/rfc/rfc8032#section-7.1)
for the Ed25519 test vector.
