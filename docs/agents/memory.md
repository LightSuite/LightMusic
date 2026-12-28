# Agent Memory — LightMusic

Floating memory: newest entries first. Format: `date | user intent | summary of work done | commit`.
Keep at most 30 entries; archive older entries under `docs/agents/history/`.

- 2026-12-28 | Docs/harness sweep | Removed legacy handoff/history/root-plan/executed-plan docs; trimmed pending; baseline `TEST_OK 3430`, `QA_DONE failures=0`, render failures=0 | pending
- 2026-12-28 | Fix recommended Go-to-song context + decontaminate QA harness | `ViewMode::Recommended` moved into YouTube context (tab 2 + `youtube_view_active`, youtube columns); `--qa-ux` state sync made headless-safe (no `!hwnd_` early return; no fake HWND) + stale marker expectations fixed → baseline `QA_DONE failures=0` (was 60), `TEST_OK 3430`; rendered/relaunched Program Files hash F1E3D310…F6F1; rules/skill/playbook updated for all Light repos | pending
- 2026-12-28 | Two minimal UX fixes: queue header subtitle + recommended Go-to-song/transport clicks | Header counts moved to second-line subtitle (kHeaderLogical 52); new `ViewMode::Recommended` main view (current rec + following recs, Go-to-song fallback); transport UpNext single click deferred ping, double click plays first rec without flash; BUILD_OK TEST_OK 3429, new QA checks pass, rendered header/recommended PNGs verified; installed to Program Files (hash 3124A0B5…9F96 match), relaunched PID 15340 | pending
- 2026-12-28 | New LightMusic version 1.5.0 | Bumped `app_version.h` 1.4.9→1.5.0, `release-local.ps1` BUILD_OK + TEST_OK 3429, dist zip/setup v1.5.0 generated; installed to Program Files (hash 59B6C730…2E8A match), relaunched PID 4864 | pending
- 2026-12-28 | Rebuild LightMusic locally (requested again) | `release-local.ps1`: BUILD_OK (0 recompiled, up to date), TEST_OK 3429, dist zip+setup regenerated; installed copy hash B95D8DFD…B6B0A already matched build, relaunched PID 14152 | pending
- 2026-12-28 | Rebuild LightMusic locally | BUILD_OK, TEST_OK 3429, `release-local.ps1` packaged dist zip+setup; elevated copy to Program Files (hash B95D8DFD…B6B0A match), installed copy relaunched PID 18740 running | pending
- 2026-12-27 | Create repo-specific agent rules after global rules reset | Added `AGENTS.md` and `docs/agents/memory.md`; legacy handoff docs removed later | pending
