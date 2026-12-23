# Worker 3 (`w3-privacy-prompts`) — Clean `worker-prompts/` Minor Privacy Hits & Release Audit

**Isolation:** Work ONLY in `~/gr6011-workers/w3-privacy-prompts/repo/` (clone/checkout `origin/feat/phase3-fxs-pcm` @ `c49e9ef` into new branch `chore/v38-prompt-scrub`). Do NOT edit `~/routerv1`, do NOT rewrite git history, do NOT run `git-filter-repo` or `push --force`, do NOT push to `master` or `feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**Owned files:**
- `worker-prompts/round3/w1-oam-tx/PROMPT.md`
- `worker-prompts/round4/w2-oam-tlv/PROMPT.md`
- `worker-prompts/round7/w3-audit-docs/PROMPT.md`
- `docs/PUBLIC-RELEASE-CHECKLIST.md`

**Task:**
1. Redact/replace the minor follow-up hits flagged in `~/gr6011-workers/w3-audit-opt-v33/REPORT.md`:
   - `worker-prompts/round7/w3-audit-docs/PROMPT.md:4,18` (`LOCAL_ROUTER_ALIAS`, `LOCAL_UPSTREAM_IP`, `TRUNCATED_OUI_EXAMPLE`).
   - `worker-prompts/round4/w2-oam-tlv/PROMPT.md:1,8,11,16,17,33,34` (`UNIT_MAC_OR_OUI`, `3B_OUI_ONLY`).
   - `worker-prompts/round3/w1-oam-tx/PROMPT.md:21,31` (`3B_OUI_ONLY`).
   Replace with generic placeholders (`<upstream-router>`, `<upstream-ip>`, `<vendor-oui>`), preserving readability.
2. Run a full `HEAD` privacy scan across all tracked files (`git ls-files`) checking for: binary blobs, tokens (`ghp_`, `gho_`, `AKIA`), passwords, SSH keys, `/home/<user>` paths, full non-example MACs, real public IPs, non-`192.168.3.x` local IPs, LLIDs, and proprietary firmware/coeff dumps. Note any remaining hits outside your owned files in `REPORT.md` (do NOT edit driver code).
3. Update `docs/PUBLIC-RELEASE-CHECKLIST.md` status to reflect completed prompt scrub (leaving `tools/squashfs-tools.tar.gz` merge-to-`master` and optional `git-filter-repo` marked pending coordinator/user approval).

**Output:** Commit & push `chore/v38-prompt-scrub`. Write report to `~/gr6011-workers/w3-privacy-prompts/REPORT.md`.

**Reply rule:** Respond in **MAX 3 short lines**: `STATUS`, `BRANCH` + SHA, `REPORT` path.
