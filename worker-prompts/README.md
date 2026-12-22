# Multi-Agent Worker Prompts (`DIGISOL DG-GR6011` OpenWrt)

Each worker gets its **own isolated folder**, **own branch**, **own `REPORT.md`**, and a **strict 3-line chat reply cap** so nothing collides or floods chat.

| Worker | Model | Prompt | Isolated Folder | Branch / Output |
|---|---|---|---|---|
| **w1-build** | **Neon** | [w1-build/PROMPT.md](w1-build/PROMPT.md) | `~/gr6011-workers/w1-build/` | Builds `347aecf` (`v23`), outputs `.bin` + `sha256sums` to `out/` |
| **w2-epon** | **Helium** | [w2-epon/PROMPT.md](w2-epon/PROMPT.md) | `~/gr6011-workers/w2-epon/` | Branch `feat/v24-epon-oamd-dsa` |
| **w3-fxs** | **Helium** | [w3-fxs/PROMPT.md](w3-fxs/PROMPT.md) | `~/gr6011-workers/w3-fxs/` | Branch `feat/phase3-fxs-pcm` |

## Rules for ALL Workers
- Never touch live hardware (`bpir3`, `192.168.3.1`, `192.168.0.1`, `/dev/ttyUSB*`, relay).
- Never touch `~/routerv1` or another worker's folder.
- Never push to `master`.
- Never commit calibration blobs (`rtkbosa_k.bin`), `fw_dxs-2.1.3.bin`, dumps, tokens, or `photos/`.
- Write everything to your own `REPORT.md`; keep chat replies to **max 3 lines**.
