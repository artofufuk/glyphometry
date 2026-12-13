#pragma once
#include <array>
namespace glyphometry::mcp {
struct Prompt {
    const char *name;
    const char *description;
    const char *instruction;
};

inline constexpr std::array prompts{
    Prompt{"review_typeface", "Inspect outlines and proof a design before publishing.",
        "Start with list_designs and identify the intended project. Pass its project handle in every call. "
        "Use audit_design on the intended text and report missing mappings explicitly. Use inspect_glyph on flagged "
        "letters, checking baseline, overshoots, terminals, joins, stem widths and counters against the design's "
        "own reference shapes. Check unhinted proof_text with and without grid at small and large sizes. "
        "Distinguish overhangs from errors and unresolved topology from a failed shape. For proposed fixes "
        "use preview_edits, inspect the proposal, and show what changed. Leave it uncommitted unless asked to apply."},
    Prompt{"space_a_word", "Fit kerning to a designer-selected reference and verify the result.",
        "Use list_designs and read_design to get the project and revision. Use the requested word and reference "
        "pair, or ask for the intended rhythm and minimum horizontal gap if missing. Call proof_text and space_text "
        "with grid enabled. Keep unresolved pairs for manual review. Preview the suggested kern edits at the same "
        "revision. Compare the same text at the same size on the project and proposal. Explain constrained pairs, "
        "show the minimum bounds, and keep the proposal available for review. Do not treat nominal LTR as shaping."},
    Prompt{"derive_accent", "Construct a precomposed letter from a base and mark.",
        "Read the base, mark and a comparable accented glyph from the selected project. Check the new Unicode "
        "mapping is free. Compare optical centers and vertical clearance to the reference. Use preview_edits to "
        "clone the base, set attachment anchors and attach the mark. Keep the base advance. Inspect the resulting "
        "proposal, proof it next to the reference and check vertical extents. Explain the chosen offsets before "
        "committing. Export editable source to retain named anchors."}
};
}
