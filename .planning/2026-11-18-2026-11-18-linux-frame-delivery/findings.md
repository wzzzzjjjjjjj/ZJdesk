# Findings & Decisions

## Requirements
-

## Research Findings
-

## Technical Decisions
| Decision | Rationale |
|----------|-----------|

## Issues Encountered
| Issue | Resolution |
|-------|------------|

## Resources
-
Baseline: vp9dec -> videoconvert RGB -> mapped QImage without deep copy -> QPainter GL. Prior RGB 4 threads improved 23.64 to 39.68 fps; VA and RGBA did not improve further. SSH LAN baseline reachable. Legacy validation checklist lacks skill phase markers; preserved it.
Four same-host runs (42 s): RGB/1 = 26.70 fps; RGB/4 = 44.81 fps; queue + RGB/4 = 49.08 fps; queue + BGRx/4 = 57.99 fps. Best p99 31.84 ms, no adaptive rung change. Scope to little-endian Linux immediate LAN.

2026-11-27 follow-up: clean baseline at `9c1e7e9`, same LAN endpoints still present. Prior 59.56 decoded vs 53.81 presented fps; test whether short bursts overrun the one-frame queue and whether conversion parallelism improves tail gaps.

Native runs 19509/19510 held the 60 fps target without recorded RTP loss. With one queued frame, 4→8 conversion threads reduced decode-to-appsink p95 from 28.4 to 14.1 ms and the decode-to-pull count difference from 35/2083 to 8/2072. Swap fps moved 58.38→58.57 and presentation gaps p99 24.95→33.94 ms. Keep the single-frame queue. Periodic stalls aligned with VP9 keyframe production and RTP retransmission warnings; lowering the peak limit or forcing TCP did not show a repeatable benefit.
