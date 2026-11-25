# window-input Specification

## Purpose

为桌面窗口提供独立于操作系统类型的键鼠输入，使调用方在每次更新中读取有序的按住状态和相对鼠标移动，并在窗口失去交互条件后可靠地停止响应。

## Requirements

### Requirement: Window scoped input state

Win64 Game SHALL 在窗口消息处理后为当前窗口生成一份当帧输入状态，包含 W/A/S/D 的按住状态、右键视角捕获状态及该帧可用的相对鼠标位移。长按状态跨帧保留，按键自动重复 MUST NOT 产生额外的移动，鼠标位移 SHALL 只消费一次。

#### Scenario: Hold and release a movement key

- **WHEN** 窗口有焦点且可用，按住 W 跨越多帧，随后松开
- **THEN** W 从按下所在帧起保持生效，松开所在帧停止；系统重复消息不改变移动速度

#### Scenario: Read ordered input once per frame

- **WHEN** 同一次消息处理内按下又松开 W，或捕获期间收到多条鼠标移动消息后进入无新输入的一帧
- **THEN** W 以当帧最终状态为准，已接收的相对位移当帧累计一次，后续无新移动的帧位移为零；其他窗口的输入不会修改该状态

### Requirement: Right button capture and cancellation

Win64 Game SHALL 在有焦点、未最小化且客户区尺寸有效的窗口中，按下右键并获得捕获后接收相对鼠标移动。正常松开右键 SHALL 停止捕获。失焦、最小化、客户区失效、系统取消、意外失去捕获或关闭窗口 SHALL 清除按住状态和未消费位移，并在持有捕获时释放它。恢复后 SHALL 等待新的按下事件。

#### Scenario: Look while captured and release outside the client area

- **WHEN** 在客户区内按住右键并移动鼠标，光标经过客户区边缘或屏幕边缘，并在窗口外松开右键
- **THEN** 捕获期间的相对移动仍能转动视角；松开之后的移动不再转动视角，正常结束捕获不影响仍按住的 WASD

#### Scenario: Cancel while keys and the right button are held

- **WHEN** 用户在转向和移动时切走焦点、最小化或系统夺走捕获，再回到窗口
- **THEN** 键盘移动和鼠标转向均停止，未消费位移被丢弃，仍按住按键产生的重复消息不会重启移动；重新按下后按正常规则响应

#### Scenario: Capture fails or the window closes

- **WHEN** 窗口未能获得右键捕获，或在捕获期间收到关闭请求
- **THEN** 捕获失败不启动转向；关闭路径释放输入状态，窗口仍可通过系统快捷键或关闭按钮正常退出

### Requirement: Deliver desktop GUI pointer, scroll, text, and focus events

Platform 窗口事件队列 SHALL 在保留既有 `W/A/S/D`、`F5/F6/F7` 与右键捕获相对位移语义的前提下，向调用方有序投递客户端鼠标坐标、左/中/右键按下与抬起、鼠标滚轮偏移、UTF-32 文本字符输入（`WM_CHAR`）、常用编辑与修饰按键以及窗口焦点变化事件。

#### Scenario: Receive pointer, wheel, and text input without active mouse capture

- **WHEN** 用户在拥有焦点的 Win64 窗口内移动光标、点击左键、滚动滚轮或键入数字/字符文本，且未进入右键漫游捕获
- **THEN** 窗口事件队列按系统顺序输出对应的客户端坐标、按键状态、滚轮增量与 UTF-32 字符事件，原有 Game 漫游输入状态不受干扰

#### Scenario: Clear transient UI input state on focus loss

- **WHEN** 窗口在按键或鼠标按钮按住期间失去焦点或收到输入取消事件
- **THEN** 窗口发布焦点丢失与输入取消事件，调用方可安全清除按键/拖拽状态而不产生粘滞输入
