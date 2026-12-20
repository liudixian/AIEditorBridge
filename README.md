# AIEditorBridge

本项目的 Win64 编辑器目标插件，配套工具位于 Scripts/ue.py 和 Scripts/ue_agent。入口及环境要求见 [快速开始](QUICKSTART.md)。

## 连接方式

- 已运行的 UE 5.9 MCP 服务可用 `mcp` 访问。客户端仅访问本机 /mcp，显式发现工具、核实两项无参读取的只读标记，再按顺序读取当前关卡和 PIE 状态。每次命令建立独立会话。此功能可独立于 AIEditorBridge 使用。
- 编辑器或游戏进程显式开启 `-ABLive` 后，`live` 通过本地文件交换快照。进程号、一次性请求标识和协议版本必须匹配。请求只接受 32 位十六进制标识。不会执行输入文本，也不接受外部提供的写入路径。
- `inspect` 使用 AgentSnapshot commandlet 和 Null RHI 加载已保存的包。它能看到 Actor、组件、静态网格、材质槽和 Niagara 脚本状态。它不能确认全局 Shader 编译、可见性或运行中实例。
- `editor` 使用独立 UserDir，启动完整编辑器，等资产扫描结束和连续帧就绪后开放连接。此检查仅对该临时进程关闭 UnrealCanvas 等辅助插件以避免拉起额外服务。全局设置保持不变。
- `play` 使用编辑器的 -game 离屏渲染和鼠标调试参数。该模式不验证独立打包的 EXE 或摄像头映射。插件没有打包到游戏目标。

## 取证边界

SimCache 同步回读会引起 GPU 等待。每个采样点最多读取四个匹配且激活的组件，超出时用 --filter 缩小范围。记录每个发射器的实例数、可用的位置范围及速度统计。缺失属性保持缺失。使用 --require-active 时检查每个匹配组件在每个采样点的运行状态。--stable 要求至少两次有效回读且数量不变化。--spawn 仅在临时进程中创建测试 Actor，目标组件与关卡原有组件分开判定。

静态脚本状态 NCS_Unknown 不证明编译成功或失败。--require-mesh 和 --require-gpu 同时使用时必须由同一个启用的发射器满足。--require-materials 检查已枚举 Mesh 材质的 Shader Map，范围不包括全部后处理和全局 Shader。截图校验覆盖 PNG 结构、分辨率和序号。视频有单独的 FFmpeg 回解帧数检查。艺术品质仍需看图。

Insights 自动寻找 AIBridge_Measure 标记，取窗口内部完整的 GameThread Frame 事件，统计 P50/P95/P99 与超预算帧数。多线程与 GPU 队列的计时含重叠事件，不应相加。外部追踪缺少标记时可用 --from 和 --to 指定追踪内的秒数。命令行接收 .utrace、计时 CSV 前缀或一组 CSV 中的单个文件名。

## 构建和验收

`build` 会检查正式 DLL、模块清单、BuildId 和较新的源码。模块构建成功而清单缺失时，只给新建的单模块 AIEditorBridge 补齐缺失的 UnrealEditor.modules。它不会改写现有绑定。load_tested 为 false 代表仍需单独运行验证。其他插件的专属检查仍按项目要求执行。

命令默认把 GenerativeArt 和 DisplayClusterMultiUser 六项明确匹配的初始化错误保留在 engine_log 中，若仅有这组错误且检查通过，整体为 warn。--strict 会把这组错误也判为失败。其他引擎错误照常失败。一次检查可能同时出现 checks=pass 和 status=error。

原始输出、进程锁和临时目录都留在 AIfactory/AgentBridge。编译、引擎采集和追踪导出共用独占锁。只读快照按 PID 互斥，MCP 探测按端口互斥。日志、CSV、快照和媒体的离线分析可以并行执行。支持按需复核的项目技能在 .agents/Skills/ue-agent-workflow。

```powershell
$env:PYTHONPATH='Scripts'
python -B -m unittest discover -s AIfactory/AgentBridge/Tests
python Scripts/ue_interface_audit.py Plugins/AIEditorBridge --no-info
```

测试覆盖失效的清单和运行状态、计时边界、回读异常、MCP 权限、日志脱敏和媒体处理。只把选定证据和源文件纳入 Perforce，原始日志可能含本地路径和私有配置。
