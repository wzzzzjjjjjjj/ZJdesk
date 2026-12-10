# Task Plan: 跨网 1080p60 与 Android 远控

## Goal
优化 Windows 与 Linux 跨网远控并交付 Android APK，验证实际接收帧率、清晰度和授权输入。所有测试在后台执行。

## Next Step
交付三端安装包和实测记录。稳定 60 fps、真机及独立公网属于后续验收。

## Current Phase
Phase 5

## Phases

### Phase 1: 现场与代码核对
- [x] SSH、无线与 Tailscale 实测
- [x] 核对现有 WAN 档位、桌面构建和 Android 工具链
- **Status:** complete

### Phase 2: 基线与协议方案
- [x] 记录现有产品在当前线路的基线
- [x] 确认手机配对与桌面端批准流程
- **Status:** complete

### Phase 3: 实现
- [x] 调整 WAN 自动档位并覆盖降档恢复
- [x] 构建 Android 接收/WebRTC 和键鼠输入
- **Status:** complete

### Phase 4: 后台验证
- [x] 双向收流实绘及 Release 回归
- [x] APK 签名、后台模拟器和两端配对审批，Linux 验证原生输入
- **Status:** complete

独立公网、实体手机、Windows 原生输入和长时间高动态画面待验收，见 [实测记录](../../docs/validation-wan-1080p60-android-20261209.md)。

### Phase 5: 交付
- [x] 提供 APK、Windows ZIP、Linux AppImage 和验证记录
- **Status:** complete

## Decisions Made
| Decision | Rationale |
|----------|-----------|
| 采用后台隔离显示或无窗口模拟器 | 用户要求测试不显示到当前桌面 |
| Linux 使用独立目录 | 现有检出有历史改动 |
| Android 使用现有授权协议和桌面批准 | 复用桌面信令、VP9 和输入校验 |
| APK 调试签名 | 可直接侧载和做设备验证 |

## Errors Encountered
| Error | Resolution |
|-------|------------|
| 规划技能目录有额外一层 | 已定位实际安装路径并初始化 |
