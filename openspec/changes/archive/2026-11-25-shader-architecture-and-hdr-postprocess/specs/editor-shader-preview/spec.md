# Editor Shader Preview Delta

## MODIFIED Requirements

### Requirement: 手动编译 BasePass 像素 Shader

已配置 Shader 源码的 Win64 Vulkan Editor SHALL 在 F7 按下时后台编译 `Engine/Shaders/Passes/BasePassPS.lsf` 的 `MainPS` 及其在 `Engine/Shaders/` 内的递归 include（含 `Common/`、`Contracts/`、`Shading/`）。编译期间 Editor SHALL 继续处理输入并使用当前管线绘制。

#### Scenario: 修改间接 include 后预览

- **WHEN** 开发者或 AI 修改 `Engine/Shaders/Shading/` 或 `Engine/Shaders/Common/` 中被 `MainPS` 使用的间接 include 并按 F7
- **THEN** 本次请求使用更新后的 include，Editor 可在编译期间继续出图

#### Scenario: 同一请求尚未结束

- **WHEN** 编译、校验或首次出图仍在等待时再次按 F7
- **THEN** Editor 报告当前请求忙碌，并且只处理已接受的请求

#### Scenario: 请求的源码版本已过时

- **WHEN** 源码或 include 在请求采集期间变化，或在编译结束时已与请求使用的版本不同
- **THEN** Editor 拒绝该请求并报告源码已变化，下一次 F7 可使用最新文件
