# Task Plan: Linux screen receiver conversion and copies

## Goal
Reduce receiver conversion and copy overhead while preserving color, latency, and playback behavior.

## Next Step
Within 18 minutes, isolate receive frame loss, compare bounded queue and conversion variants, and keep only a measured improvement.

## Current Phase
Phase 6

## Phases

### Phase 1: Requirements & Discovery
- [x] Understand user intent
- [x] Identify constraints
- [x] Document in findings.md
- **Status:** complete

### Phase 2: Planning & Structure
- [x] Define approach
- [x] Prepare same-host native fixtures
- **Status:** complete

### Phase 3: Implementation
- [x] Compare conversion and handoff variants
- [x] Implement selected receiver path and media test
- **Status:** complete

### Phase 4: Testing & Verification
- [x] Verify requirements met
- [x] Document test results
- **Status:** complete

### Phase 5: Delivery
- [x] Review outputs
- [x] Deliver to user
- **Status:** complete

### Phase 6: Native LAN follow-up
- [x] Measure stage counts and compare bounded receive variants on the same desktop
- **Status:** complete

### Phase 7: Verify and deliver
- [x] Keep the measured conversion improvement, run related tests, and document limits
- **Status:** complete (Windows Release 7/7, Ubuntu Release 6/6)

## Decisions Made
| Decision | Rationale |
|----------|-----------|
| Single leaky queue after VP9 decode | Separate conversion scheduling without dropping encoded dependencies. |
| BGRx and Qt RGB32 on little-endian Linux | Reduce painting cost and preserve the existing read-only mapped buffer handoff. |
| Restrict to immediate LAN, normal bandwidth | Preserve scheduled playback and bandwidth fallback paths. |
| Select 8 conversion threads when Qt reports at least 12 logical CPUs | Reduce decode-to-appsink delay and frame loss with the existing single-frame queue. Larger queues increased delay; keyframe and transport trials did not establish a repeatable gain. |

## Errors Encountered
| Error | Resolution |
|-------|------------|

