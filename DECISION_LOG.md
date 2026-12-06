# Decision Log

Public record of decisions on upstream Bitcoin Core merges.

Every Bitcoin Core merge to `master` is automatically opened as a PR here for review. Each PR receives a decision—**Merge** (accept as-is), **Edit** (modify/fix/improve), **Defer** (postpone), or **Reject**—with an optional rationale and notes (recommended for `Edit`, `Defer`, `Reject`, and non-trivial `Merge` decisions). Native changes are tracked through regular PRs rather than this log.

- **Ordering**: Newest decisions at the top.
- **Immutability**: Do not overwrite or delete prior decisions (updating `Rationale` or `Notes` in place is fine); when a `Defer` is later resolved or a previous decision is reversed (e.g., reverted), add a new row referencing the earlier entry in `Notes`.

**Decision values**: `Merge` · `Edit` · `Defer` · `Reject`

The table below records the decision trail. Upstream merge SHAs can be found in the linked PR descriptions.

| Date | PR | Upstream | Decision | Reviewers | Rationale | Notes |
| --- | --- | --- | --- | --- | --- | --- |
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
| 2026-12-06 | [#99](https://github.com/bitcoin-v/bitcoin/pull/99) | 99999: mempool: Example fix with default change | Edit | handle1, handle2 | Kept bugfix; reverted default policy change | Follow-up in #104 |
| 2026-12-06 | [#100](https://github.com/bitcoin-v/bitcoin/pull/100) | 99997: p2p: Example protocol behavior change | Defer | handle1 | Wait for wider testing and review | Revisit after v30 |
-->
