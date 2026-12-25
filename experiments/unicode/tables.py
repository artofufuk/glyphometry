#!/usr/bin/env python3
"""Writes src/shaping/unicode_tables.inc from the Unicode Character Database.

    python3 experiments/unicode/tables.py UCD > src/shaping/unicode_tables.inc

UCD is a directory with the files of one Unicode version, such as
https://www.unicode.org/Public/17.0.0/ucd/, with its `extracted` and `emoji`
directories. Needs only the Python standard library. The enumerations in
src/shaping/unicode_data.hpp follow the order of the lists below.
"""
import re
import sys
from pathlib import Path

ucd = Path(sys.argv[1])
LAST = 0x10FFFF
BLOCK = 128

CATEGORIES = 'Cn Cc Cf Co Cs Ll Lm Lo Lt Lu Mc Me Mn Nd Nl No Pc Pd Pe Pf Pi Po Ps Sc Sk Sm So Zl Zp Zs'.split()
JOINING = 'U L R D alaph dalath_rish T'.split()
SYLLABIC = '''Other Avagraha Bindu Brahmi_Joining_Number Cantillation_Mark Consonant Consonant_Dead Consonant_Final
Consonant_Head_Letter Consonant_Initial_Postfixed Consonant_Killer Consonant_Medial Consonant_Placeholder
Consonant_Preceding_Repha Consonant_Prefixed Consonant_Subjoined Consonant_Succeeding_Repha Consonant_With_Stacker
Gemination_Mark Invisible_Stacker Joiner Modifying_Letter Non_Joiner Nukta Number Number_Joiner Pure_Killer
Register_Shifter Reordering_Killer Syllable_Modifier Tone_Letter Tone_Mark Virama Visarga Vowel Vowel_Dependent
Vowel_Independent'''.split()
POSITIONAL = '''NA Bottom Bottom_And_Left Bottom_And_Right Left Left_And_Right Overstruck Right Top Top_And_Bottom
Top_And_Bottom_And_Left Top_And_Bottom_And_Right Top_And_Left Top_And_Left_And_Right Top_And_Right
Visual_Order_Left'''.split()
BIDI = 'L R AL EN ES ET AN CS NSM BN B S WS ON LRE LRO RLE RLO PDF LRI RLI FSI PDI'.split()


def ranges(name, column=1):
    """Yields (first, last, value) for each data line of a file."""
    for line in (ucd / name).read_text(encoding='utf-8').splitlines():
        fields = [f.strip() for f in line.split('#')[0].split(';')]
        if len(fields) > column:
            ends = [int(x, 16) for x in fields[0].split('..')]
            yield ends[0], ends[-1], fields[column]


def prop(name, default, column=1, only=None):
    values = [default] * (LAST + 1)
    for first, last, value in ranges(name, column):
        if only is None or value == only:
            values[first:last + 1] = [value] * (last + 1 - first)
    return values


version = re.search(r'-(\d+\.\d+\.\d+)\.txt', (ucd / 'Scripts.txt').read_text(encoding='utf-8').splitlines()[0]).group(1)
category = prop('extracted/DerivedGeneralCategory.txt', 'Cn')
combining = prop('extracted/DerivedCombiningClass.txt', '0')
joining = prop('extracted/DerivedJoiningType.txt', 'U')
for first, last, group in ranges('extracted/DerivedJoiningGroup.txt'):
    if group in ('Alaph', 'Dalath_Rish'):
        joining[first:last + 1] = [group.lower()] * (last + 1 - first)
syllabic = prop('IndicSyllabicCategory.txt', 'Other')
positional = prop('IndicPositionalCategory.txt', 'NA')
ignorable = prop('DerivedCoreProperties.txt', '', only='Default_Ignorable_Code_Point')
extend = prop('PropList.txt', '', only='Other_Grapheme_Extend')
pictographic = prop('emoji/emoji-data.txt', '', only='Extended_Pictographic')

aliases = {}
for line in (ucd / 'PropertyValueAliases.txt').read_text(encoding='utf-8').splitlines():
    fields = [f.strip() for f in line.split('#')[0].split(';')]
    if fields[0] == 'sc':
        aliases[fields[2]] = fields[1]
script = [aliases[s] for s in prop('Scripts.txt', 'Unknown')]
SCRIPTS = sorted(set(script))

# Unassigned characters have the default classes that the file header gives.
bidi = ['L'] * (LAST + 1)
names = {'Left_To_Right': 'L', 'Right_To_Left': 'R', 'Arabic_Letter': 'AL', 'European_Terminator': 'ET',
         'Boundary_Neutral': 'BN'}
for line in (ucd / 'extracted/DerivedBidiClass.txt').read_text(encoding='utf-8').splitlines():
    if missing := re.match(r'# @missing: (\w+)\.\.(\w+); (\w+)', line):
        first, last = int(missing[1], 16), int(missing[2], 16)
        bidi[first:last + 1] = [names[missing[3]]] * (last + 1 - first)
for first, last, value in ranges('extracted/DerivedBidiClass.txt'):
    bidi[first:last + 1] = [value] * (last + 1 - first)

# Text engines draw the Hangul fillers, although Unicode has them ignorable.
for c in (0x115F, 0x1160, 0x3164, 0xFFA0):
    ignorable[c] = ''

records = {}
index = []
for c in range(LAST + 1):
    flags = bool(ignorable[c]) | bool(pictographic[c]) << 1 | bool(extend[c]) << 2
    kind = 'D' if joining[c] == 'C' else joining[c]
    record = (CATEGORIES.index(category[c]), int(combining[c]), JOINING.index(kind), SCRIPTS.index(script[c]),
              SYLLABIC.index(syllabic[c]), POSITIONAL.index(positional[c]), BIDI.index(bidi[c]), flags)
    index.append(records.setdefault(record, len(records)))

blocks = {}
stages = []
for at in range(0, LAST + 1, BLOCK):
    stages.append(blocks.setdefault(tuple(index[at:at + BLOCK]), len(blocks)))

decompositions = []
for line in (ucd / 'UnicodeData.txt').read_text(encoding='utf-8').splitlines():
    fields = line.split(';')
    if fields[5] and not fields[5].startswith('<'):
        parts = [int(x, 16) for x in fields[5].split()]
        decompositions.append((int(fields[0], 16), parts[0], parts[1] if len(parts) > 1 else 0))
decompositions.sort()
excluded = {c for first, last, _ in ((a, b, v) for a, b, v in ranges('DerivedNormalizationProps.txt')
                                     if v == 'Full_Composition_Exclusion') for c in range(first, last + 1)}
compositions = sorted((i for i, d in enumerate(decompositions) if d[0] not in excluded),
                      key=lambda i: decompositions[i][1:])
mirrors = [(first, int(value, 16)) for first, _, value in ranges('BidiMirroring.txt')]
brackets = [(int(a, 16), int(b, 16), kind == 'o') for a, b, kind in (
    [f.strip() for f in line.split('#')[0].split(';')]
    for line in (ucd / 'BidiBrackets.txt').read_text(encoding='utf-8').splitlines()
    if ';' in line.split('#')[0])]


def rows(items):
    line = '   '
    for item in items:
        if len(line) + len(item) + 2 > 118:
            print(line)
            line = '   '
        line += f' {item},'
    print(line)


print(f'// Written by experiments/unicode/tables.py from the Unicode Character Database {version}.')
print('// Copyright 1991-2025 Unicode, Inc. See notices/unicode.txt.')
print(f'\nconstexpr char unicode_version[] = "{version}";')
print('\nconstexpr char script_codes[][5] = {')
rows(f'"{s}"' for s in SCRIPTS)
print('};\n\n// category, combining class, joining type, script, syllabic category, positional')
print('// category, bidi class, flags')
print('constexpr CharacterRecord records[] = {')
rows('{' + ', '.join(map(str, r)) + '}' for r in records)
print('};\n\n// The block of records for each 128 characters.')
print(f'constexpr std::{"uint8" if len(blocks) < 256 else "uint16"}_t block_index[] = {{')
rows(map(str, stages))
print(f'}};\n\nconstexpr std::uint16_t blocks[][{BLOCK}] = {{')
for block in blocks:
    print('    {')
    rows(map(str, block))
    print('    },')
print('};\n\n// Canonical decompositions, one step each; the second part may be missing.')
print('constexpr Decomposition decompositions[] = {')
rows('{' + ', '.join(f'0x{x:X}' for x in d) + '}' for d in decompositions)
print('};\n\n// Those that compose again, sorted by their parts.')
print('constexpr std::uint16_t compositions[] = {')
rows(map(str, compositions))
print('};\n\nconstexpr CharacterPair mirrors[] = {')
rows(f'{{0x{a:X}, 0x{b:X}}}' for a, b in mirrors)
print('};\n\nconstexpr Bracket brackets[] = {')
rows(f'{{0x{a:X}, 0x{b:X}, {str(o).lower()}}}' for a, b, o in brackets)
print('};')
