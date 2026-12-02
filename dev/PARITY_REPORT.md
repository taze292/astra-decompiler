# Parity report — 2026-12-02

Status of the plan in [PARITY_PLAN.md](PARITY_PLAN.md). The numbers come from `artifacts/` runs on this machine (Windows 11, clang-cl). Those runs are not committed.

## Coverage

Every Luau release tag plus `master`, 244 in total, as recorded in [luau-versions.json](luau-versions.json):

- **Releases:** 0.501, 0.503–0.507, 0.509–0.584, 0.588–0.748. The Luau repository has no tags for 0.502, 0.508, or 0.585–0.587.
- **0.749:** not released as of this report. When its tag appears, re-run `ListLuauVersions.ps1` and then `BuildMatrix.ps1 -Tags 0.749`.
- **Bytecode:** versions 1–14 and 100, type versions 1–3, 24 distinct opcode layouts.

## Milestones

| Milestone | State | Evidence |
| --- | --- | --- |
| M0 Baseline | Done | `build.ps1 -BuildDirectory` fixes the stale cache. The baseline suite passes on 0.746. |
| M1 Acquisition | Partial | The lock file is generated. The conformance corpus is pinned per tag by commit. `dev/corpus/manifest.json` and the third-party and obfuscated corpora (Prometheus, IronBrew 2, published Luraph samples) have not been collected yet. |
| M2 Agnostic library | Done | `src/bytecode/Spec.hpp`. The library and CLI build with no Luau checkout (verified with ClangCL). `astra-spec-tests` checks 24 layouts and 2,030 opcode slots with 0 failures. |
| M3 Matrix green | Done locally | `BuildMatrix.ps1 -Tags all` builds 244/244 compilers. The 19 link failures in 0.729–0.747 (`LuauCostModel` and `LuauCallFeedback` are defined only in the VM) were fixed with per-tag flag definitions copied from the same release. The full test suite passes 9/9 on `master` and 0.746. `.github/workflows/build.yml` runs tier 1 on PRs and all tags nightly. It has not run on GitHub yet. |
| M4 Byte gate tooling | Done | `dev/tools/Canon.hpp`, `astra-parity`, and `RunParity.ps1`. `astra-canon-tests` covers determinism, line-info exclusion, detection of code, constant, name, and capture changes, and parity round-trip fixtures. |
| M5 Parity (plain) | In progress | See the results below. |
| M6 Parity (obfuscated) | Not started | Blocked on M1 samples. |
| M7 Report | This file | Docs updated: `BUILDING.md`, `SETUPS.md#compatibility`, `OPTIONS.md`. |

## Metadata exclusion

Parity output is produced with `parity=true` (`--parity`), which includes `metadata=false`. That disables:

- the header;
- function line comments;
- upvalue comments and upvalue indexes;
- function, GC, and require locators.

`astra-parity` lexes every output and counts any comment as a metadata violation.

- Conformance baseline, all 244 tags × 9 levels: **0 violations**.
- Parity fixtures in `astra-canon-tests`: assert that no output contains a comment.

## Gate results: conformance suite

The gate is `canon(compile_T(astra(B))) == canon(B)`. It ignores line information and string-table order. Each tag uses its own `tests/conformance`.

**Baseline across all 244 tags (metadata off, no parity reconstruction):** 3,030 of 95,877 gated files pass (3.2%).

| Level | Pass / gated | Decompile errors | Not compilable by that tag |
| --- | --- | --- | --- |
| O0D0 | 565 / 10,664 | 560 | 213 |
| O0D1 | 238 / 10,664 | 560 | 213 |
| O0D2 | 238 / 10,664 | 560 | 213 |
| O1D0 | 759 / 10,664 | 645 | 213 |
| O1D1 | 0 / 10,664 | 645 | 213 |
| O1D2 | 0 / 10,664 | 645 | 213 |
| O2D0 | 914 / 10,631 | 792 | 246 |
| O2D1 | 158 / 10,631 | 792 | 246 |
| O2D2 | 158 / 10,631 | 792 | 246 |

**First divergence, all tags (count of file × level):**

| Divergence | Count |
| --- | --- |
| Debug function name | 33,934 |
| `maxstack` (register allocation) | 27,653 |
| Code word | 15,794 |
| Debug locals | 5,450 |
| Function count | 3,141 |
| Upvalue count | 430 |
| Type info | 392 |

**Decompile errors:**

| Cause | Count |
| --- | --- |
| Unstructured `FORGLOOP` | 3,165 |
| Numeric loop leaving its region | 2,355 |
| Four-component vector constants | 471 |

**After the parity reconstruction (0.746, conformance, 52 files):**

| Level | Baseline | Now |
| --- | --- | --- |
| O0 D0 / D1 / D2 | 2 / 1 / 1 | 2 / 2 / 2 |
| O1 D0 / D1 / D2 | 3 / 0 / 0 | 3 / 3 / 2 |
| O2 D0 / D1 / D2 | 4 / 1 / 1 | 4 / 4 / 2 |

Gains appear at D1/D2, with no regression at D0. The full 244-tag rerun with `--parity` has not been done yet.

**Why whole files rarely pass:** conformance files are long. One register-allocation drift anywhere in a file fails the whole file, so the file-level rate lags the construct-level fixes.

## Fixes in parity mode (`preserve-registers`)

| Construct | Before | After | Fixture |
| --- | --- | --- | --- |
| `local x, y = 1, 2` (D2) | two `local` statements | one statement, rebuilt from equal debug start pcs | `swap` |
| `x, y = y, x` (D2) | temporary renamed away | multiple assignment, rebuilt from Luau's conflict-temporary order | `swap` |
| Writes inside a debug local's range | new SSA values | assignments to that local | `swap` |
| `{[1] = "x", [2] = "y"}` | `{ "x", "y" }` (becomes `SETLIST`) | explicit keys (`compact-arrays=false`) | `explicit keys` |
| `function add()` (global) | `local function add2 … add = add2` | `function add()` | `global function` |
| D0/D1 locals | inlined into expressions | kept when read twice, copied upward, or read by an instruction that writes a higher register | probes |

## Known gaps, largest first

1. **Debug function names.** Method tables such as `{ __eq = function … }` are rebuilt as `function T:__eq`, and anonymous functions get names.
2. **Register allocation at D0/D1.**
   - The conflict-temporary multiple assignment is not yet rebuilt without debug ranges.
   - `a == 1 and b == 2` becomes a boolean local.
   - Generic `for` gets extra `nil` iterator values.
   - Table constructors are folded from post-assignments: the D2 local start differs.
3. **Structuring.** `FORGLOOP` and numeric loops that leave their region cause decompile errors.
4. **Vector constants** with four components.
5. **Third-party and obfuscated corpora.** These need M1 acquisition:
   - Prometheus and IronBrew 2 run locally.
   - Luraph samples are limited to scripts already published on GitHub, because Luraph is closed-source.

## Reproduce

```powershell
./build.ps1 -LuauDirectory "$PWD/luau" -BuildDirectory build-main
./dev/tools/BuildMatrix.ps1 -Tags all
./dev/tools/RunParity.ps1 -Tags all -OutDir artifacts/parity/baseline
```
