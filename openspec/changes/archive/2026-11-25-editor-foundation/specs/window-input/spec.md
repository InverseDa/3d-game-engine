# Window Input Delta

## ADDED Requirements

### Requirement: Deliver desktop GUI pointer, scroll, text, and focus events

Platform 窗口事件队列 SHALL 在保留既有 `W/A/S/D`、`F5/F6/F7` 与右键捕获相对位移语义的前提下，向调用方有序投递客户端鼠标坐标、左/中/右键按下与抬起、鼠标滚轮偏移、UTF-32 文本字符输入（`WM_CHAR`）、常用编辑与修饰按键以及窗口焦点变化事件。

#### Scenario: Receive pointer, wheel, and text input without active mouse capture

- **WHEN** 用户在拥有焦点的 Win64 窗口内移动光标、点击左键、滚动滚轮或键入数字/字符文本，且未进入右键漫游捕获
- **THEN** 窗口事件队列按系统顺序输出对应的客户端坐标、按键状态、滚轮增量与 UTF-32 字符事件，原有 Game 漫游输入状态不受干扰

#### Scenario: Clear transient UI input state on focus loss

- **WHEN** 窗口在按键或鼠标按钮按住期间失去焦点或收到输入取消事件
- **THEN** 窗口发布焦点丢失与输入取消事件，调用方可安全清除按键/拖拽状态而不产生粘滞输入
