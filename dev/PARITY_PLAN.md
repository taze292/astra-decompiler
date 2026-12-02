# Plan: version-agnostic build and byte-for-byte round-trip parity

This plan covers three things: building Astra against every Luau version, fixing the build bugs that come up, and proving byte-for-byte parity with original sources, including obfuscated ones. It is based on the repository as of 2026-12-02 (v0.6.2, `main` @ `af5fab3`, plus uncommitted edits to `Optimize.cpp`, `Structure.cpp`, `Symbols.cpp`, and `OptimizerCases.hpp`).

## 0. What "byte-for-byte parity" means here

Luau compilation throws away comments, whitespace, and (below debug level 2) local and upvalue names. [docs/SETUPS.md](../docs/SETUPS.md#compatibility) already says this. So no decompiler can rebuild the original source **text** byte-for-byte, and a gate on that would fail for reasons unrelated to bugs. The plan keeps the byte-for-byte requirement, as the conflict-resolution rule asks, and applies it where it can be proven:

> **Parity gate (byte-for-byte):** for every original source `S`, Luau version `T`, optimization level `O ∈ {0,1,2}`, and debug level `D ∈ {0,1,2}`:
> `B  = compile_T(S, O, D)`
> `B' = compile_T(astra(B), O, D)`
> then `canon(B') == canon(B)` byte for byte.

`canon` is a fixed, documented set of exclusions. There are only two, and each one is something compilation genuinely cannot preserve:

| Excluded from `canon` | Why | Still checked separately |
| --- | --- | --- |
| Line-info section (`lineinfo`, `abslineinfo`, `linedefined`) | Line numbers depend on how the source is laid out. Obfuscated sources are often a single line. | Instruction-to-statement order is kept, because instructions are compared byte for byte. |
| Debug string-table *order* when `D ≥ 1` | String-table order follows the order names first appear in source. | The name *set* per function, and every name reference after remapping through the table. |

Everything else must match exactly, at every level: instructions, constants and their order, the proto tree, `numparams`, `isvararg`, `maxstacksize`, upvalue count, capture kinds (`LCT_VAL`/`LCT_REF`/`LCT_UPVAL`), flags, and type info. At `D2`, local and upvalue names must match too.

**Text parity** is tracked as a metric, not a gate. It is the byte equality of `normalize(astra(B))` and `normalize(S)`, where `normalize` strips comments and collapses whitespace to Astra's formatter style. When the gate and the metric disagree, the gate decides. Each case that passes the gate but fails text parity is listed with its reason (a name was lost at `D0`, formatting differs, or the compiler folded a constant).

## 1. Current state (findings)

| # | Finding | Evidence | Impact |
| --- | --- | --- | --- |
| F1 | The decompiler library takes opcode and constant definitions from the Luau checkout it builds against. | `src/bytecode/Bytecode.cpp` includes `Luau/Bytecode.h` and `Luau/BytecodeUtils.h` and uses ~95 `LOP_*`/`LBC_*` symbols plus `Luau::getOpLength`, `isJumpD`, and `isFastCall`. | Older Luau tags have no `LOP_NEWCLASS`, `LOP_CONSTRUCT`, `LOP_SETPRIVATEFIELD`, `LOP_NATIVECALL`, `LOP_CALLFB`, `LOP_FASTPCALL`, `LOP_NAMECALLUDATA`, `LBC_CONSTANT_CLASS_SHAPE`, `LBC_CONSTANT_VECTORD`, or `LBC_CONSTANT_INTEGER`, so they fail to compile. |
| F2 | `static_assert(std::size(Names) == LOP__COUNT)` | `Bytecode.cpp:905` | Fails on any tag whose opcode count differs, both older and newer. |
| F3 | Opcode numbers come from the build's headers, not from the bytecode version. | same | A binary built against tag X can misread bytecode from tag Y if numbering ever changed. This has to be checked, not assumed. |
| F4 | Astra accepts bytecode versions 3–14 and 100. | `Bytecode.cpp:504`, `docs/SETUPS.md` | Any accepted version that no available Luau tag emits cannot be round-trip tested. It needs hand-built `BytecodeBuilder` fixtures, and only from a tag that defines it. |
| F5 | The configured Luau checkout does not exist. | `build/CMakeCache.txt`: `ASTRA_LUAU_DIR=C:/Users/Masi/Downloads/Repos/Astra/luau`, which is missing. Neither `./luau` nor `./luau-master` exists either. | Local reconfigure fails today with `Set ASTRA_LUAU_DIR…`. |
| F6 | No C++ CI. | `.github/workflows/` has only `pages.yml`. | Build regressions across versions go unnoticed. |
| F7 | `astra-corpus` compares chunk *structure* (shape and constants), not bytes. | `dev/tools/Corpus.cpp` header comment, `Compare()` | It is the right starting point, but too weak for the parity gate. |
| F8 | `ValidateCorpus.ps1` checks that output recompiles and hashes it against a baseline Astra, not against the original. | `dev/tools/ValidateCorpus.ps1` | It catches output changes, not parity failures. |

## 2. Source acquisition (GitHub only)

### 2.1 Luau versions to target
1. Clone `github.com/luau-lang/luau` once into an ignored folder (`/luau/` is already in `.gitignore`).
2. Add `dev/tools/ListLuauVersions.ps1`. For every release tag it records the tag, the commit SHA, `LBC_VERSION_MIN`/`LBC_VERSION_MAX`/`LBC_VERSION_TARGET`, `LBC_TYPE_VERSION_*`, `LOP__COUNT`, the ordered opcode list, and the constant tags. It writes them to `dev/luau-versions.json`, which is committed as the lock file.
3. Mark the **tier-1** tags: the first and last tag for each `(LBC_VERSION_MAX, LBC_TYPE_VERSION, LOP__COUNT)` combination, plus the latest tag and `master`. Every other tag is **tier-2**.
4. "All Luau versions" means every tag in the lock file from the first one that emits bytecode v3. Tier-1 tags run on every PR. All tags run nightly.

### 2.2 Original sources (non-obfuscated)
- Use only GitHub repositories with a license that allows local use. Record each one in `dev/corpus/manifest.json` with the repo URL, commit SHA, license, path, and SHA-256 of every file.
- The first corpus is the Luau repo's own `tests/conformance/*.luau` and `bench/**/*.luau`. They are pinned with the same lock file, so no extra source is needed. Then add open-source Luau and Lua 5.1 projects from GitHub, chosen to cover constructs the conformance suite misses: OOP/metatables, deep closures, generic `for`, `continue`, compound assignment, string interpolation, type annotations, and `export type`.
- Downloaded files go under the ignored `artifacts/corpus/<repo>@<sha>/`, one new directory per repo. Never commit them.

### 2.3 Obfuscated samples
- Find the GitHub repositories for each named obfuscator: Prometheus, IronBrew (and its public forks), and **Luraph**. Luraph is a closed-source commercial service with no runnable source on GitHub, so it cannot be run locally. Only Luraph-obfuscated scripts already published in GitHub repositories are collected (see the third bullet), and the report states this limit.
- For each obfuscator that ships runnable source on GitHub, pin its commit and generate samples **ourselves** by running it on files from §2.2, once per preset or config it offers. Locally generated samples come with a known pre-obfuscation input, so they are preferred.
- Obfuscated scripts that are already published on GitHub are also collected and pinned. They count as originals in their own right, because the obfuscated text itself is the decompiler's ground truth (see §6).
- Run obfuscators only from their own folder under `artifacts/obfuscators/<name>@<sha>/`, with paths passed as arguments, never from the repo root.

## 3. Build across all Luau versions

### 3.1 Make the library independent of the Luau headers (fixes F1–F3)
1. Add `src/bytecode/Spec.hpp`, owned by Astra, holding the opcode enum, constant tags, capture types, op lengths, the jump-D set, and the fast-call set. Build it from the union of every tag in `luau-versions.json`, keyed by bytecode version wherever numbering or semantics differ (F3). If the lock file shows the numbering was always stable, keep a single table and record that fact in the file.
2. Switch `Bytecode.cpp` and the reconstruction code to `Spec.hpp`, and delete the `Luau/Bytecode.h` include from `AstraDecompiler`. After this, the library and `astra` build with **no** Luau checkout at all.
3. Replace the `static_assert` with a unit test. For each tier-1 tag, the test compares `Spec.hpp` with that tag's `Bytecode.h` (by name, value, and op length) and fails with a readable diff.
4. Only the test and tool targets still link `Luau.Compiler` and `Luau.VM`, against whichever tag is configured.

### 3.2 Build matrix
- Add `dev/tools/BuildMatrix.ps1 -Tags <list|tier1|all>`. For each tag it runs a worktree checkout of `luau` at that tag, then `cmake -DASTRA_LUAU_DIR=…` into `build/matrix/<tag>`, then a build, then `ctest`. It writes one row per tag to `artifacts/matrix/<date>.csv`: configure, build, test, and failure class.
- Toolchains: the existing ClangCL/VS 2022 toolchain (from `build.ps1`), plus MSVC (cl) and Clang on Linux in CI. That way, warnings that only show up on one compiler are caught.
- Add `.github/workflows/build.yml` (F6): tier-1 tags × {windows-clangcl, windows-msvc, ubuntu-clang} on PRs, and all tags nightly. Cache Luau worktrees by SHA.
- Local fix for F5: point `build.ps1 -LuauDirectory` at the new clone, or reset `build/CMakeCache.txt`. Document the one-line fix in `docs/BUILDING.md`.

### 3.3 Debugging build failures
Each failed matrix cell gets exactly one failure class, so fixes can be batched:

| Class | Typical symptom | Fix (always in Astra, never patch Luau) |
| --- | --- | --- |
| `spec-missing` | Undeclared `LOP_*`/`LBC_*` | Should go away after §3.1. If not, a reference to the Luau header is still left. |
| `api-drift` | `BytecodeBuilder`/`Compiler` signature changed (tests and tools only) | A thin `dev/tests/LuauCompat.hpp` shim, selected from the tag's version macros or a CMake `check_cxx_source_compiles` probe |
| `cmake-drift` | Target renamed (e.g. `Luau.Compiler`), `LUAU_BUILD_*` option changed | Detect the target with `if(TARGET …)` in `cmake/Tests.cmake` |
| `toolchain` | A warning or error on one compiler only | Fix the code. Do not loosen `/W4` or `-Wall -Wextra -Wpedantic` |
| `test-fail` | Builds, but a round-trip test fails on this tag | Goes to the §5 triage loop |

Steps: reproduce the failure in a single cell, then `git bisect` the Luau tags between the last green cell and the first red one to find the change. Write a minimal repro, fix it, and add a matrix regression note to the lock file entry.

## 4. Decompile-and-compare workflow

Extend `astra-corpus` (F7) instead of writing a new tool:

1. Add `--mode bytes`, which implements the §0 gate with `canon` as a separate, unit-tested function in `dev/tools/Canon.hpp`.
2. Add `--levels O0-2,D0-2`. The tool compiles `S` itself with the linked Luau, so `B` and `B'` always come from the same compiler build.
3. Run it per matrix cell: `BuildMatrix.ps1 -Corpus artifacts/corpus` runs the corpus with each tag's `astra-corpus`.
4. For each failing `(file, T, O, D)`, the report gives the first diverging function (by proto index and debug name), the first diverging byte offset, side-by-side disassembly from Astra's existing disassembler (`Bytecode.cpp:914`), and the Astra output.
5. Output goes to `artifacts/parity/<tag>/<O><D>/…`, plus a machine-readable `summary.json`: totals, gate pass rate, text-parity rate, fallbacks, crashes, and timing.
6. Keep the current structural `Compare()` as `--mode structure` to help with triage. Structural mismatches are reported before byte mismatches.

## 5. Triage and fix loop

1. **Bucket** failures by first-divergence signature (opcode pair + function shape). Fix the largest bucket first.
2. **Minimize** the failing source with a line- and statement-level delta reducer (`dev/tools/Reduce.ps1`), keeping only what still reproduces the same signature.
3. **Add a fixture** to the matching `dev/tests/*Cases.hpp` (`UpvalueBlockCases`, `ScopeCases`, `ObfuscatedFlowCases`, and so on) before fixing.
4. **Fix**, then rerun the tier-1 matrix and the whole corpus. A fix may not reduce the pass count in any other cell.
5. Lower `O2` is where register allocation, constant folding, and inlining make the gate strictest. If `O2` parity is impossible for a construct (the compiler emits the same bytes for two different sources, and Astra picks a different but equivalent one), that is **not** a gate failure, because the bytes still match. If the bytes differ and no source text could reproduce them, record the case as a documented exception with a minimal repro. Never mark it as a silent skip.
6. Upvalue-specific checks, which are part of the gate: the upvalue count, the capture kind for each upvalue, `CLOSEUPVALS` placement (scope boundaries), and `DUPCLOSURE` vs `NEWCLOSURE` selection. These are the most likely sources of byte drift, so each one gets its own fixture family.

## 6. Obfuscated samples

The decompiler's job is to rebuild the source that was compiled. For an obfuscated script, that is the **obfuscated text**, not the program before obfuscation. So the gate is applied unchanged, with `S = obfuscated script`.

| Aspect | Handling |
| --- | --- |
| Formatting | Obfuscated output is often one line, with no indentation and minified names. The line-info exclusion in `canon` covers this. Text parity is reported against a formatted copy and is expected to differ. |
| Names | Obfuscators rename locals and upvalues to junk, and at `D0` they are not in the bytecode anyway. Names are only gated at `D2`, where Astra must reproduce the junk names exactly. |
| Upvalues | VM-style obfuscators (IronBrew-family, Prometheus's VM step) pack state into a few large closures with many upvalues. Capture kinds and counts are still gated byte for byte. These samples are the main stress test for §5.6. |
| Control flow | Flattened dispatch loops and opaque predicates go to `ObfuscatedFlowCases`/`ThreadedLoopCases`. `--fallback` stays **off**. A fallback counts as a failure, not a pass (per `dev/README.md`). |
| Lua 5.1 targets | Some obfuscator output is Lua 5.1 that Luau won't compile. Those samples are logged as `not-luau` with the compiler error and kept out of the pass rate. They are not edited. |
| Pre-obfuscation source | Recovering it is deobfuscation, not decompilation, and is **not** part of the parity goal. For locally generated samples, the pre-obfuscation input is kept beside them for reference only. |

Track results per obfuscator, version or commit, and preset, so a regression can be traced to a specific transform.

## 7. Milestones

| Milestone | Scope | Exit criteria (verification) |
| --- | --- | --- |
| **M0 Baseline** | Fix F5. Land or shelve the uncommitted reconstruction edits. Run the current `ctest` and `astra-corpus`. | `./build.ps1 -Test` is green on the latest Luau tag. Baseline numbers are recorded in `artifacts/parity/baseline.json`. |
| **M1 Acquisition** | §2: lock file, corpus manifest, obfuscator samples. | `luau-versions.json` and `manifest.json` are committed. Every corpus file's hash checks out. Luraph samples are limited to scripts published on GitHub, and the report says why. |
| **M2 Agnostic library** | §3.1 | `AstraDecompiler` + `astra` build with no `ASTRA_LUAU_DIR`. The spec-vs-header test passes on all tier-1 tags. |
| **M3 Matrix green** | §3.2–3.3, CI | Every tag configures, builds, and passes existing tests, or has a documented exclusion naming its failure class. CI runs on PRs and nightly. |
| **M4 Byte gate tooling** | §4 | `astra-corpus --mode bytes` is unit-tested: `canon` of identical inputs is identical, and a one-byte change in a non-excluded section is detected. |
| **M5 Parity (plain)** | §5 on the §2.2 corpus | The gate pass rate is 100% on tier-1 tags × O0–2 × D0–2. Any remaining case is a documented exception with a repro. Zero crashes, zero fallbacks. |
| **M6 Parity (obfuscated)** | §6 | The same criteria hold on all Luau-compilable obfuscated samples. `not-luau` samples are listed. |
| **M7 Report** | §8 | The report is published, and `docs/SETUPS.md#compatibility` is updated with the tested range. |

## 8. Deliverables checklist

- [ ] `dev/luau-versions.json` (lock file) + `dev/tools/ListLuauVersions.ps1`
- [ ] `dev/corpus/manifest.json` (URLs, SHAs, licenses, hashes); samples stay in ignored `artifacts/`
- [ ] `src/bytecode/Spec.hpp`; `Luau/` includes removed from the library
- [ ] Spec-vs-header test, `dev/tests/LuauCompat.hpp`, CMake target detection
- [ ] `dev/tools/BuildMatrix.ps1` and `.github/workflows/build.yml`
- [ ] `astra-corpus --mode bytes`, `dev/tools/Canon.hpp` + tests, `dev/tools/Reduce.ps1`
- [ ] New fixtures for every fixed bug, in the matching `*Cases.hpp`
- [ ] `docs/BUILDING.md` (Luau dir, matrix), `docs/SETUPS.md` (tested versions, parity definition, limits)
- [ ] Final report: matrix table, gate and text-parity rates per tag/level/obfuscator, exceptions with repros, and the parity limits (formatting, names below `D2`, line info, Lua 5.1-only samples, pre-obfuscation source)

## 9. Success criteria

1. Every Luau tag in the lock file builds and passes `ctest`, or carries a documented, classified exclusion.
2. The library builds with no Luau checkout.
3. The byte-for-byte gate (§0) passes for 100% of compilable plain and obfuscated corpus files on every tier-1 tag at O0–2 × D0–2. Any exception has a minimal repro and a stated reason.
4. Zero crashes, zero fallbacks, and zero silent skips across the corpus.
5. Text parity is measured and reported, with each difference attributed to formatting, missing names, or compiler folding.

## 10. Resolved questions

- **Luraph**: the obfuscator in scope is Luraph. It is closed-source, so only Luraph output already published on GitHub is collected (§2.3).
- **Range**: every release tag from 0.501 to 0.748 (243 tags) plus `master`. 0.749 is not released as of 2026-12-02; it joins the matrix when `ListLuauVersions.ps1` is re-run after its tag appears.
- **Bytecode versions**: public tags emit or accept every version Astra reads. Max bytecode v1 (0.501), v2 (0.521), v3 (0.539), v4 (0.581), v5 (0.604), v6 (0.631), v7 (0.713), v8 (0.715), v9 (0.716), v11 (0.721), v12 (0.729), v13 (0.732), v14 (0.735; compiler target from 0.747), and v100 class bytecode (0.732+). No version is fixture-only.
- **Matrix shape**: the decompiler no longer depends on Luau, so the matrix builds one small compiler driver (`dev/tools/LuauCompile.cpp`) per tag instead of a full CMake tree; the full test suite still runs on the configured tag (0.746 and `master` checked locally).
- **Parity output**: parity runs pass `metadata=false` (`--no-metadata`), which turns off the header, line comments, upvalue comments and indexes, and function/GC/require locators. `astra-parity` counts any surviving comment as a metadata violation.
