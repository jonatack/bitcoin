# Decision Log

Public record of decisions on upstream Bitcoin Core merges.

Every Bitcoin Core merge to `master` is automatically opened as a PR here for review. Each PR receives a decision—**Merge** (accept as-is), **Edit** (modify/fix/improve), **Defer** (postpone), or **Reject**—with an optional rationale and notes (recommended for `Edit`, `Defer`, `Reject`, and non-trivial `Merge` decisions). Native changes are tracked through regular PRs rather than this log.

- **Ordering**: Newest decisions at the top.
- **Immutability**: Do not overwrite or delete prior decisions (updating `Rationale` or `Notes` in place is fine); when a `Defer` is later resolved or a previous decision is reversed (e.g., reverted), add a new row referencing the earlier entry in `Notes`.

**Decision values**: `Merge` · `Edit` · `Defer` · `Reject`

The table below records the decision trail. Upstream merge SHAs can be found in the linked PR descriptions.

| Date | PR | Upstream | Decision | Reviewers | Rationale | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| 2026-12-18 | [#20](https://github.com/bitcoin-v/bitcoin/pull/20) | 36758: rpc: handle malformed jsonrpc 2.0 requests correctly | Merge | jonatack | Fixes JSON-RPC 2.0 malformed request handling (HTTP 200 error responses; unparseable requests not treated as notifications) | Follow-ups in [#106](https://github.com/bitcoin-v/bitcoin/pull/106) |
| 2026-12-18 | [#19](https://github.com/bitcoin-v/bitcoin/pull/19) | 36996: fuzz: fix timelock range in miniscript_smart | Merge | jonatack | | |
| 2026-12-18 | [#18](https://github.com/bitcoin-v/bitcoin/pull/18) | 37008: cmake: Always disable `install_name_tool` search in macOS cross-builds | Merge | jonatack | Fixes macOS cross-build configuration on hosts with only versioned LLVM binaries regardless of CMake version | |
| 2026-12-18 | [#15](https://github.com/bitcoin-v/bitcoin/pull/15) | 37040: test: fix private key check in wallet_listdescriptors.py | Merge | jonatack | | |
| 2026-12-18 | [#92](https://github.com/bitcoin-v/bitcoin/pull/92) | 36923: test: construct `miniminer_tests` inputs/outputs declaratively | Edit | jonatack | Added `tx.vin.reserve(inputs.size())` and moved comment above input and output construction | Supersedes [#9](https://github.com/bitcoin-v/bitcoin/pull/9) |
| 2026-12-18 | [#14](https://github.com/bitcoin-v/bitcoin/pull/14) | 36981: depends: disable unused IPC accept filters in zeromq | Merge | jonatack | Removes unused ZeroMQ IPC accept filter code and static-link glibc warnings on Linux | |
| 2026-12-18 | [#13](https://github.com/bitcoin-v/bitcoin/pull/13) | 36855: rpc: Deprecate watchonly wallet no-op named options | Merge | jonatack | Starts deprecation cycle for legacy watchonly wallet no-op RPC options | |
| 2026-12-18 | [#80](https://github.com/bitcoin-v/bitcoin/pull/80) | 37036: ipc: Stop logging IPC request and response values | Merge | jonatack | Security fix preventing wallet passphrases and private keys over IPC from leaking into `debug.log` under trace logging | |
| 2026-12-17 | [#4](https://github.com/bitcoin-v/bitcoin/pull/4) | 37010: test: fix no-immediate-response check in p2p_orphan_handling.py | Merge | jonatack | | Follow-up in [#101](https://github.com/bitcoin-v/bitcoin/pull/101) |
| 2026-12-17 | [#98](https://github.com/bitcoin-v/bitcoin/pull/98) | 37178: ci: macOS and Windows cross-test follow-ups | Edit | jonatack, BTC4Peace | Updated WarpBuild cache provider checks to `bitcoin-v/bitcoin` and passed `--previous-releases` explicitly in macOS and Windows cross-test jobs | Supersedes [#94](https://github.com/bitcoin-v/bitcoin/pull/94) and [#97](https://github.com/bitcoin-v/bitcoin/pull/97) |
| 2026-12-17 | [#12](https://github.com/bitcoin-v/bitcoin/pull/12) | 36940: mining: handle negative and NaN wait timeouts | Merge | jonatack | Rejects negative and NaN IPC wait timeouts cleanly instead of hitting `Assume()` | |
| 2026-12-17 | [#61](https://github.com/bitcoin-v/bitcoin/pull/61) | 37131: test: Add more FindAndDelete script tests | Merge | jonatack | | |
| 2026-12-17 | [#72](https://github.com/bitcoin-v/bitcoin/pull/72) | 37188: ci: runs-on: macos-26 | Merge | jonatack | | |
| 2026-12-17 | [#91](https://github.com/bitcoin-v/bitcoin/pull/91) | 36876: GUARDED_BY annotations for nTx, m_chain_tx_count | Merge | jonatack | Adds `GUARDED_BY(::cs_main)` annotations and fixes unlocked RPC reads of `CBlockIndex::nTx` and `m_chain_tx_count` | Supersedes [#7](https://github.com/bitcoin-v/bitcoin/pull/7); follow-ups in [#96](https://github.com/bitcoin-v/bitcoin/pull/96) |
| 2026-12-17 | [#64](https://github.com/bitcoin-v/bitcoin/pull/64) | 35774: ci: test cross-built macos arm64 binaries | Edit | jonatack, BTC4Peace | Pointed `macos-cross-arm64` and `macos-cross-arm64-native` CI checks to `bitcoin-v/bitcoin` to use WarpBuild runners and cache | |
| 2026-12-13 | [#17](https://github.com/bitcoin-v/bitcoin/pull/17) | 36952: doc: AssertUnreachable and NONFATAL_UNREACHABLE | Merge | jonatack | Trivial doc change in `developer-notes.md` | |
| 2026-12-06 | [#39](https://github.com/bitcoin-v/bitcoin/pull/39) | 37103: depends, qt: Add missing `<stdlib.h>` for `getenv` | Merge | jonatack | | |
| 2026-12-06 | [#42](https://github.com/bitcoin-v/bitcoin/pull/42) | 37074: doc: Clarify that scripted-diffs should be reviewed | Merge | jonatack | | |
| 2026-12-06 | [#38](https://github.com/bitcoin-v/bitcoin/pull/38) | 36972: doc: clarify that `backupwallet` requires a filename | Merge | jonatack | | |
| 2026-12-06 | [#32](https://github.com/bitcoin-v/bitcoin/pull/32) | 36740: test: SRD tie-break test | Merge | jonatack | | |
| 2026-12-06 | [#41](https://github.com/bitcoin-v/bitcoin/pull/41) | 37122: doc: remove reference to deleted callback.h | Merge | jonatack | | |
| 2026-12-01 | [#10](https://github.com/bitcoin-v/bitcoin/pull/10) | 36838: guix: backport oscrypto PBKDF2 timing fix | Merge | jonatack | | |
| 2026-12-01 | [#8](https://github.com/bitcoin-v/bitcoin/pull/8) | 36988: guix: replace search-our-patches with local-file | Merge | jonatack | | |
| 2026-12-01 | [#6](https://github.com/bitcoin-v/bitcoin/pull/6) | 37020: rpc: fix `getmempoolfeeratediagram` result description | Merge | jonatack | | |
| 2026-12-01 | [#5](https://github.com/bitcoin-v/bitcoin/pull/5) | 36961: ci: enable `readability-redundant-access-specifiers` | Merge | jonatack | | |
| 2026-12-01 | [#3](https://github.com/bitcoin-v/bitcoin/pull/3) | 37007: refactor: Add missing explicit instantiations of function templates | Merge | jonatack | | |
| 2026-12-01 | [#2](https://github.com/bitcoin-v/bitcoin/pull/2) | 37011: test: fix input check of bumped tx in wallet_spend_unconfirmed.py | Merge | jonatack | | |
| 2026-12-01 | [#1](https://github.com/bitcoin-v/bitcoin/pull/1) | 37000: docs: update asmap-data URL with new github org | Merge | jonatack | | |

<!--
How to add a row (newest first; commit post-decision rather than inside upstream review PRs to avoid merge conflicts):
- Date: YYYY-MM-DD of the decision (UTC)
- PR: Markdown link [#N](https://github.com/bitcoin-v/bitcoin/pull/N)
- Upstream: <core PR number>: <short upstream PR title> (keep subsystem prefix, e.g. `p2p:`, `doc:`)
- Decision: Merge / Edit / Defer / Reject
- Reviewers: comma-separated bitcoin-v reviewer handles
- Rationale: optional (recommended for Edit, Defer, Reject, and non-trivial Merge; summarize changes if Edit)
- Notes: optional (follow-up PR link, deferral condition, or superseded row date)

Examples:
| 2026-12-06 | [#42](https://github.com/bitcoin-v/bitcoin/pull/42) | 37074: doc: Clarify that scripted-diffs should be reviewed | Merge | handle1, handle2 | | |
| 2026-12-06 | [#98](https://github.com/bitcoin-v/bitcoin/pull/98) | 99998: policy: Example incompatible default change | Reject | handle1 | Conflicts with project policy guidelines | |
| 2026-12-06 | [#99](https://github.com/bitcoin-v/bitcoin/pull/99) | 99999: mempool: Example fix with default change | Edit | handle1, handle2 | Kept bugfix; reverted default policy change | Follow-up in [#104](https://github.com/bitcoin-v/bitcoin/pull/104) |
| 2026-12-06 | [#100](https://github.com/bitcoin-v/bitcoin/pull/100) | 99997: p2p: Example protocol behavior change | Defer | handle1 | Wait for wider testing and review | Revisit after v30 |
-->
