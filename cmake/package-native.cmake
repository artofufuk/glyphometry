cmake_minimum_required(VERSION 3.20)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT APPLE OR NOT DEFINED PREFIX OR NOT EXISTS "${PREFIX}/bin/glyphometry-verify" OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "Supply the tested arm64 Mac install PREFIX and an OUTPUT zip")
endif()
execute_process(COMMAND lipo -archs "${PREFIX}/bin/glyphometry" OUTPUT_VARIABLE archs
    COMMAND_ERROR_IS_FATAL ANY OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT archs STREQUAL "arm64")
    message(FATAL_ERROR "Expected arm64 install")
endif()
get_filename_component(dest "${OUTPUT}" ABSOLUTE)
get_filename_component(parent "${dest}" DIRECTORY)
file(MAKE_DIRECTORY "${parent}")
string(RANDOM LENGTH 12 nonce)
set(stage "${parent}/glyphometry-native-${nonce}")
include("${CMAKE_CURRENT_LIST_DIR}/version.cmake")
set(name "glyphometry-${GLYPHOMETRY_VERSION}-macos-arm64")
execute_process(COMMAND "${PREFIX}/bin/glyphometry" --version OUTPUT_VARIABLE binary_version
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT binary_version STREQUAL GLYPHOMETRY_VERSION OR NOT EXISTS "${PREFIX}/bin/glyphometry-ink" OR
        NOT EXISTS "${PREFIX}/bin/glyphometry-mcp" OR
        NOT EXISTS "${PREFIX}/bin/glyphometry-section" OR NOT EXISTS "${PREFIX}/bin/glyphometry-motion" OR
        NOT EXISTS "${PREFIX}/bin/glyphometry-clearance-location" OR
        NOT EXISTS "${PREFIX}/bin/glyphometry-paired-clearance" OR NOT EXISTS "${PREFIX}/bin/glyphometry-verify-paired")
    message(FATAL_ERROR "Package requires the complete native install at the declared version")
endif()
if(EXISTS "${stage}")
    message(FATAL_ERROR "Staging path already exists")
endif()
file(MAKE_DIRECTORY "${stage}/${name}")
file(COPY "${PREFIX}/" DESTINATION "${stage}/${name}" PATTERN "*.tyqkey" EXCLUDE PATTERN "*.ttskey" EXCLUDE PATTERN "*.gmakey" EXCLUDE)
set(data "${stage}/${name}/share/glyphometry")
foreach(group components measure atkinson historical bangers raleway tts ownership)
    file(COPY "${root}/fixtures/${group}" DESTINATION "${data}/fixtures" PATTERN "*.tyqkey" EXCLUDE PATTERN "*.ttskey" EXCLUDE PATTERN "*.gmakey" EXCLUDE)
endforeach()
file(COPY "${root}/evidence/deep/representation" DESTINATION "${data}/examples")
file(COPY "${root}/evidence/motion-release/three-dot-motion.pdf" DESTINATION "${data}/examples")
file(ARCHIVE_EXTRACT INPUT "${root}/evidence/natural-corpus/difference-replay.zip"
    DESTINATION "${data}/examples"
    PATTERNS "bangers/494-505.inputs.json" "bangers/494-505.proof.json")
file(COPY "${root}/examples/typeface" "${root}/examples/mcp" DESTINATION "${stage}/${name}/examples"
    FILES_MATCHING PATTERN "*.json")
if(EXISTS "${PREFIX}/include/glyphometry/studio.h")
    file(COPY "${root}/examples/studio-client/CMakeLists.txt" "${root}/examples/studio-client/main.c"
        DESTINATION "${stage}/${name}/examples/studio-client")
endif()
file(COPY "${root}/LICENSE" "${root}/NOTICE" "${root}/CITATION.cff" "${root}/SECURITY.md" "${root}/codemeta.json"
    DESTINATION "${stage}/${name}")
file(COPY "${root}/docs/ink.md" "${root}/docs/shapes.md" "${root}/docs/sweep.md"
    "${root}/docs/contact.md" "${root}/docs/area.md" "${root}/docs/joins.md"
    "${root}/docs/variable.md" "${root}/docs/font-access.md" "${root}/docs/validation.md"
    "${root}/docs/grid-bounds.md" "${root}/docs/support.md" "${root}/docs/mcp.md" "${root}/docs/studio.md" "${root}/docs/tyq.md"
    "${root}/docs/tts.md" "${root}/docs/ownership.md" "${root}/docs/approval.md" "${root}/docs/mcp-guide.md" "${root}/docs/index.md" "${root}/docs/mcp-tools.json"
    "${root}/docs/anchors.md" "${root}/docs/variation-join.md" "${root}/docs/unsubdivide.md"
    "${root}/docs/quadratic-plan.md" "${root}/docs/truetype-plan.md" DESTINATION "${stage}/${name}/docs")
file(WRITE "${stage}/${name}/START.txt" "glyphometry ${GLYPHOMETRY_VERSION} for macos arm64\n" [=[

run from the package directory

bin/glyphometry --version
bin/glyphometry-mcp --describe
bin/glyphometry-mcp --require-preflight --describe
bin/glyphometry-mcp --request share/glyphometry/examples/typeface/studio.json --out studio
bin/glyphometry-mcp --request share/glyphometry/examples/typeface/design.json --out kesit
bin/glyphometry-mcp --font kesit=kesit/font.ttf --request share/glyphometry/examples/typeface/measure.json --out measures
vf=share/glyphometry/fixtures/raleway/source/Raleway.ttf
bin/glyphometry axes "$vf"
bin/glyphometry fit "$vf" U+0041 U+0056 U+0041 --axis wght=100:900 --target 2028:2030
bin/glyphometry instance "$vf" U+0041 --at wght=650 --json
bin/glyphometry deviation "$vf" U+0041 --axis wght=100:900 --threshold 1
bin/glyphometry deviation "$vf" U+0041 --axis wght=100:900 --sampled 26.6 --threshold 1
bin/glyphometry clip "$vf" 1043 --axis wght=100:900 --endpoints
bin/glyphometry plan "$vf" --all --axis wght=100:900 --threshold 1
old=share/glyphometry/fixtures/historical/DejaVuSans-2.35.ttf
new=share/glyphometry/fixtures/historical/DejaVuSans-2.36.ttf
bin/glyphometry find "$old" U+0041
bin/glyphometry joins U+0041 "$old" "$new" "$old" "$new" --json
bin/glyphometry match "$old" U+2200 "$old" U+2C6F --proof shape-proof
bin/glyphometry-verify shape-proof/inputs.json shape-proof/proof.json
bin/glyphometry-ink "$old" U+20BA "$new" U+20BA
bin/glyphometry-ink "$old" U+20BA "$new" U+20BA --proof > lira.json
bin/glyphometry-ink "$old" U+20BA "$new" U+20BA --replay lira.json
bin/glyphometry-section share/glyphometry/fixtures/historical/DejaVuSans-2.35.ttf 2959 share/glyphometry/fixtures/historical/DejaVuSans-2.36.ttf 2960 400 0 0 1
bin/glyphometry-motion share/glyphometry/fixtures/historical/DejaVuSans-2.35.ttf share/glyphometry/fixtures/historical/DejaVuSans-2.36.ttf 6199 6211 motion-run --weights
bin/glyphometry-verify motion-run/inputs.json motion-run/proof.json
bin/glyphometry-verify motion-run/inputs.json motion-run/weights.json
bin/glyphometry-natural-vertical share/glyphometry/fixtures vertical-run
bin/glyphometry-verify vertical-run/2.36-left_dot-inputs.json vertical-run/2.36-left_dot-depth-24.json
bin/glyphometry-clearance-location share/glyphometry/fixtures location-run
bin/glyphometry-paired-clearance share/glyphometry/fixtures placement.json 152 32
bin/glyphometry-verify-paired share/glyphometry/fixtures placement.json 152 32
bin/glyphometry-verify --clearance-change location-run/baseline-left_dot-inputs.json location-run/baseline-left_dot-proof.json location-run/left_x_plus_64-left_dot-inputs.json location-run/left_x_plus_64-left_dot-proof.json
font=share/glyphometry/fixtures/historical/DejaVuSans-2.35.ttf
bin/glyphometry-measure --glyphs "$font" 152 "$font" 3 4 --inputs > selected.json
bin/glyphometry-measure --glyphs "$font" 152 "$font" 3 4 > moments.json
bin/glyphometry-verify selected.json moments.json
bin/glyphometry scan share/glyphometry/fixtures/bangers/Bangers-2.000.ttf share/glyphometry/fixtures/bangers/Bangers-2.100.ttf -o bangers.json
bin/glyphometry-verify share/glyphometry/examples/bangers/494-505.inputs.json share/glyphometry/examples/bangers/494-505.proof.json
bin/glyphometry-verify share/glyphometry/examples/representation/inputs.json share/glyphometry/examples/representation/equal.json
bin/glyphometry-explain share/glyphometry/fixtures/components/before.ttf share/glyphometry/fixtures/components/after.ttf share/glyphometry/fixtures/components/odiaeresis.json
bin/glyphometry-profile share/glyphometry/fixtures/atkinson/AtkinsonHyperlegible-Regular.ttf share/glyphometry/profiles/tr-morphology-1.json share/glyphometry/profiles/atkinson-regular.json csv

the command line programs are native executables. for c++ development use the
headers and cmake package under this directory, plus boost development headers.
the separate source package contains all experiments, raw corpus reports and
reproduction commands.
]=])
if(EXISTS "${PREFIX}/bin/glyphometry-tyq")
    file(APPEND "${stage}/${name}/START.txt" [=[

verify the public owner claim without a private key

sample=share/glyphometry/fixtures
bin/glyphometry-tyq owner "$(cat "$sample/ownership/publisher.txt")" "$sample/components/before.ttf" "$sample/ownership/example.gmow"

verify the independent approval for this copy

work=$(mktemp -d)
pin=$(bin/glyphometry-tyq start-approval "$(cat "$sample/ownership/publisher.txt")" "$(cat "$sample/ownership/authority.txt")" "$sample/ownership/example.gma")
ticket=$(bin/glyphometry-tyq prove "$pin" "$sample/ownership/example.gma" "$work/one.gmp" "$sample/components/before.ttf" "$sample/ownership/example.gmow")
bin/glyphometry-tyq approved "$pin" "$ticket" "$work/one.gmp" "$sample/components/before.ttf" "$sample/ownership/example.gmow"
]=])
    execute_process(COMMAND otool -L "${PREFIX}/bin/glyphometry-tyq" OUTPUT_VARIABLE dylibs
        COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCH "[^ \t\n]+libcrypto[^ \t\n]*[.]dylib" crypto "${dylibs}")
    if(crypto)
        set(crypto_programs "glyphometry-tyq and glyphometry-mcp")
        if(EXISTS "${PREFIX}/bin/glyphometry-tts")
            set(crypto_programs "glyphometry-tts, glyphometry-tyq and glyphometry-mcp")
            file(APPEND "${stage}/${name}/START.txt" [=[

verify the public TTS sample without a private key

sample=share/glyphometry/fixtures/tts
bin/glyphometry-tts verify "$(cat "$sample/publisher.txt")" "$(cat "$sample/receipt.txt")" "$sample/parcel.tts"
]=])
        endif()
        file(APPEND "${stage}/${name}/START.txt"
            "\n${crypto_programs} require the following external library\n${crypto}\n")
    endif()
endif()
include("${CMAKE_CURRENT_LIST_DIR}/distribution.cmake")
glyphometry_archive("${stage}" "${name}" "${dest}")
