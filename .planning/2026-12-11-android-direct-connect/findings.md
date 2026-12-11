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
Android 当前在 WebSocket 注册后发送 connect_remote + 9 位码。桌面可关闭二次确认，新增免码路径需避免沿用基于校验码的自动批准。
免码请求只能选择同一信令服务上通过回环注册的 Android 主机。复用远控房间与断开重连流程。服务端标记免码配对并省略校验码，桌面只对旧版校验码路径沿用已有自动批准。
