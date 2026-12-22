<img src="assets/burndot.png" alt="BurnDot 图标" width="96" align="right">

# BurnDot

[English](README.md) | **简体中文**

> 本文件是 [README.md](README.md) 的中文翻译，可能滞后；如有出入，以英文版为准。项目的其他文档、代码注释以及面向 AI 编程助手的 [AGENTS.md](AGENTS.md) 只提供英文。

BurnDot 读取各类编程 Agent 已经写在你本机上的使用日志，显示 token 用量和**估算**费用。它离线运行，没有遥测，也不会上传你的用量。

- **Windows：** 屏幕边缘的悬浮小球（`burndot.exe`），点击展开卡片，按来源显示今天、本周、本月。`burndot-cli.exe` 以文本或 JSON 输出同样的数字。
- **Linux：** 有一个命令行版本（`burndot`），主要用于开发和跑测试。

<p>
  <img src="assets/screenshot-panel.png" alt="深色主题的 BurnDot 卡片：本周估算费用、Token 占比条、按来源的 token 和费用，以及 14 天柱状图" width="300">
  <img src="assets/screenshot-panel-light.png" alt="浅色主题的同一张卡片" width="300">
  <img src="assets/screenshot-ball-cost.png" alt="悬浮小球显示今天的估算费用，向上箭头表示高于平时" width="72">
  <img src="assets/screenshot-ball-tokens.png" alt="悬浮小球显示今天的 token，向上箭头表示高于平时" width="72">
</p>

支持的来源与默认读取位置：

| 来源 | 默认位置 |
| --- | --- |
| Claude Code | `CLAUDE_CONFIG_DIR`，否则 `~/.config/claude/projects` 和 `~/.claude/projects` |
| Codex | `CODEX_HOME`，否则 `~/.codex`（`sessions/` 与 `archived_sessions/`，`.jsonl` 和 `.jsonl.zst`） |
| Grok Build | `GROK_HOME`，否则 `~/.grok`（`sessions/**/updates.jsonl`） |
| Pi | `PI_CODING_AGENT_SESSION_DIR`、`PI_CODING_AGENT_DIR/sessions`、`PI_AGENT_DIR/sessions`，否则 `~/.pi/agent/sessions` |
| DeepSeek Harness | `DSH_HOME`，否则 `~/.dsh`（`sessions/`） |
| Google Antigravity（App、IDE、`agy` 命令行） | `ANTIGRAVITY_DATA_DIR`（可用逗号分隔多个），否则 `~/.gemini` 下的 `antigravity`、`antigravity-cli`、`antigravity-ide`、`antigravity-insiders`、`antigravity-backup`，以及 Orca 运行 `agy` 时用的目录（漫游 AppData、`~/.config` 或 `~/Library/Application Support` 下的 `orca/agy-sessions/*`，和 `~/.gemini/sessions/*`）（只读 `brain/*/.system_generated/logs/transcript_full.jsonl`） |
| Gemini CLI（默认关闭） | `GEMINI_DATA_DIR`（可用逗号分隔多个），否则 `~/.gemini/tmp`（只读 `*/chats/**/*.json` 和 `*.jsonl`） |
| GitHub Copilot CLI（默认关闭） | `COPILOT_HOME`（可用逗号分隔多个），否则 `~/.copilot`（只读 `session-state/*/events.jsonl`） |
| Hermes Agent（默认关闭） | `HERMES_HOME`（可用逗号分隔多个），否则 `~/.hermes`（只读 `state.db`，以只读方式打开） |
| Qwen Code（默认关闭） | `QWEN_RUNTIME_DIR`，其次 `QWEN_HOME`（可用逗号分隔多个），否则 `~/.qwen`（只读 `projects/*/chats/<会话>.jsonl` 和 `chats/archive/`） |
| Kimi CLI 和 Kimi Code（默认关闭） | `KIMI_SHARE_DIR`（可用逗号分隔多个），否则 `~/.kimi` 和 `~/.kimi-code`（只读 `sessions/*/*/wire.jsonl` 及子代理的 `agents/*/wire.jsonl`） |
| Amp（默认关闭） | `AMP_DATA_DIR`（可用逗号分隔多个），否则 `~/.local/share/amp`（只读 `threads/T-*.json`） |
| Factory Droid（默认关闭） | `DROID_SESSIONS_DIR`（可用逗号分隔多个），否则 `~/.factory/sessions`（只读 `*.settings.json`） |
| Codebuff（默认关闭） | `CODEBUFF_DATA_DIR`（可用逗号分隔多个），否则 `~/.config/manicode`、`manicode-dev` 和 `manicode-staging`（只读 `projects/*/chats/*/chat-messages.json`） |
| Cline 和 Roo Code（默认关闭） | `CLINE_DATA_DIR`（可用逗号分隔多个），否则 `~/.cline` 以及 `~/.config`（Windows 上为 `%APPDATA%`）下 VS Code、VS Code Insiders、Cursor、Windsurf、VSCodium 中 Cline 与 Roo Code 扩展的存储目录（只读 `tasks/*/ui_messages.json` 和 Cline CLI 的 `sessions/*/<id>.messages.json`） |
| Goose（默认关闭） | `GOOSE_PATH_ROOT`（可用逗号分隔多个；读 `<root>/data`），否则 `~/.local/share/goose` 和 `~/.local/share/Block/goose`，Windows 上还有 `%APPDATA%\Block\goose\data`（只读 `sessions/sessions.db`，只读方式打开） |
| OpenCode（默认关闭） | `OPENCODE_DATA_DIR`（可用逗号分隔多个），否则 `XDG_DATA_HOME/opencode`，否则 `~/.local/share/opencode`（只读 `opencode.db` 和 `opencode-<渠道>.db`，只读方式打开） |
| Kilo CLI（默认关闭） | `KILO_DATA_DIR`（可用逗号分隔多个），否则 `XDG_DATA_HOME/kilo`，否则 `~/.local/share/kilo`（只读 `kilo.db`、`kilo-<渠道>.db` 和 `opencode-<渠道>.db`，只读方式打开） |
| ZCode（默认关闭） | `ZCODE_HOME`（可用逗号分隔多个），否则 `~/.zcode`（只读 `cli/db/db.sqlite`，只读方式打开） |
| OpenClaw（默认关闭） | `OPENCLAW_DIR`（可用逗号分隔多个），否则 `~/.openclaw`、`~/.clawdbot`、`~/.moltbot` 和 `~/.moldbot`（只读 `agents/*/sessions/` 与 `sessions/` 下的会话记录，以及 `agents/*/agent/openclaw-agent.sqlite`，只读方式打开） |
| oh-my-pi（默认关闭） | `PI_CONFIG_DIR`（home 下的文件夹名，代替 `.omp`），否则 `~/.omp`：`agent/sessions/` 和每个配置档的 `profiles/*/agent/sessions/`；设了 `XDG_DATA_HOME` 时还有 `$XDG_DATA_HOME/omp/sessions/` 及其配置档（只读 `.jsonl` 会话记录，包括子代理的） |
| Devin（默认关闭） | `DEVIN_DATA_DIR`（可用逗号分隔多个），否则 `XDG_DATA_HOME/devin` 或 `~/.local/share/devin`，Windows 上还有 `%APPDATA%\devin`（只读 `cli/sessions.db`，只读方式打开） |
| Mux（Xum）（默认关闭） | `XUM_ROOT`，其次 `MUX_ROOT`（可用逗号分隔多个），否则 `~/.xum`、`~/.mux` 和 `~/.cmux`（只读 `sessions/*/chat.jsonl`、`chat-archive.jsonl` 和 `headless-usage.jsonl`，以及已归档子代理的同名文件） |
| Zed（默认关闭） | `ZED_DATA_DIR`（可用逗号分隔多个），否则 `XDG_DATA_HOME/zed`，否则 `~/.local/share/zed`；Windows 上还有本地应用数据文件夹里的 `Zed`（只读 `threads/threads.db`，只读方式打开） |
| Forge（默认关闭） | `FORGE_CONFIG`（可用逗号分隔多个），否则 `~/forge` 和 `~/.forge`（只读 `.forge.db`，只读方式打开） |
| Mistral Vibe（默认关闭） | `VIBE_HOME`（可用逗号分隔多个），否则 `~/.vibe`：`logs/session/*/meta.json`（Vibe 2），以及 `logs/session/unified/*/generations/*/checkpoint.json` 中最新的一份和该会话的 `meta.json`（Vibe 3） |
| MiniMax Code（默认关闭） | `MINIMAX_DATA_DIR`，其次 `MAVIS_DATA_DIR`（可用逗号分隔多个），否则 `~/.minimax`（只读 `v2/sqlite/runtime-state.sqlite`，只读方式打开） |

标着“默认关闭”的来源，窗口程序只有在你于“设置 → 来源”里打开后才读取；`burndot-cli` 会读取所有来源，除非你用对应的目录参数指定只读其中几个。

Windows 上 `~` 指 `USERPROFILE`，Linux 上指 `HOME`。费用是估算值，可能与账单不同。没有已知价格的模型会按名字标出，不会当作免费。

> BurnDot 是独立项目，与 Anthropic、OpenAI、xAI、DeepSeek、Google 以及它所读取日志的其他工具作者没有隶属、认可或赞助关系。Claude、Claude Code、Codex、Grok、Grok Build、Pi、DeepSeek、Antigravity、Gemini、GitHub Copilot、Hermes、Qwen、Kimi、Amp、Droid、Codebuff、Cline、Roo Code、Goose、OpenCode、Kilo、ZCode、OpenClaw、oh-my-pi、Devin、Mux、Zed、Forge、Mistral Vibe、MiniMax Code 等名称归各自所有者，此处仅用于说明可读取哪些日志。

## 让 AI 助手带你上手

把下面这句话发给你的编程助手（Claude Code、Codex、Cursor 等均可）：

```text
Read https://raw.githubusercontent.com/wwmogu/BurnDot/main/AGENTS.md and help me install and run BurnDot.
```

想参与开发的话，克隆仓库后告诉助手：`Read AGENTS.md, then help me with <task>`。[AGENTS.md](AGENTS.md)（仅英文）会指向英文 README 的安装步骤，并包含目录说明、构建与测试命令，以及改动必须遵守的规则。

## 安装（Windows）

1. 下载发布的 zip，解压到任意位置。里面有 `burndot.exe`、`burndot-cli.exe`、README、更新日志、`LICENSE` 和 `THIRD_PARTY_NOTICES.md`。
2. 用同一发布页的 `SHA256SUMS.txt` 核对 zip（`BurnDot-X.Y.Z-windows-x64.zip`）。
3. 运行 `burndot.exe`。

注意：

- **可执行文件没有代码签名。** Windows SmartScreen 可能提示“已保护你的电脑”或发布者未知，这是未签名程序的正常现象。请核对 SHA256，或自行从源码构建。
- **Visual C++ 运行库。** MSVC 版本动态链接微软 C++ 运行库。如果提示缺少 `VCRUNTIME140.dll` 或 `MSVCP140.dll`，请安装“Microsoft Visual C++ Redistributable (x64)”（Visual Studio 2015–2022）。
- 面向 Windows 10 及以上构建，尚未专门在 Windows 10 上测试。

首次启动时会询问缓存和价格快照存放位置：选择文件夹、便携模式（程序旁的 `burndot-data`），或不保存继续。你选择之前它不会写入任何文件。

## 使用

**小球：** 可随意拖动；靠近左、右、上边缘时会吸附并半藏。点击展开卡片，右键有刷新、设置、重置位置、报告问题、退出。托盘图标提供显示/隐藏。小球可以显示今天的估算费用、今天的 token 或本周的估算费用，在“设置 → 悬浮球显示”中选择。显示今天费用或 token 时，说明文字后的小箭头把今天到目前为止的用量与你自己最近几天同一时刻的用量比较：向上表示高于平时，横线表示相近，向下表示低于平时。最近 14 天中至少有 5 天有用量时才显示；费用里含有无价格的模型时不显示。

**卡片：** 今天、本周、本月标签（更多：昨天、近 7 天、近 30 天、今年、全部、自定义范围）。来源行上方的“Token 占比”条和每行的百分比显示各来源所占的 token 份额。点击某个来源可展开输入、输出、缓存、主要模型，以及费用是代理记录的还是按价格表估算的；这一时段没有用量的来源归入“未使用 (N)”，点开即可列出。默认使用代理记录的费用，没有记录的才按价格表计算；“设置 → 价格 → 始终按价格表重新计算费用”则全部按价格表计算（命令行仍可用 `--mode auto|calculate|display`）。底部的“来源”打开设置的来源页，显示每个来源上次扫描的情况，也可以逐个关闭来源（关闭的来源完全不读取；0.6 之后新增的来源默认关闭）；原始诊断文本见 `--diagnose` 和“报告问题”。

**Claude 周限额：** Claude 的日志里没有周限额。最简单的办法是打开“设置 → 来源 → Claude 实时周限额”（默认关闭，见下方隐私说明）：窗口程序向你自己的 Claude Code 询问，你的状态栏保持不变。也可以让 Claude Code 把它交给状态栏命令：想在 Claude 这一行看到它（文本和 JSON 输出里是 `claudeWeeklyLimit`），先选好数据文件夹，再在 `~/.claude/settings.json` 里加上：

```json
{ "statusLine": { "type": "command", "command": "burndot-cli --statusline" } }
```

`burndot-cli.exe` 不在 `PATH` 里时请写完整路径。之后 Claude Code 会在输入框下方显示 `Claude 周限额已用 41% · 2天3小时后重置`，BurnDot 把百分比和重置时间存到数据文件夹的 `account-limits.json`。如果你已有自己的状态栏脚本，保留它，把它收到的输入再传给 `burndot-cli --statusline --quiet`（只保存，不输出）。需要 Pro 或 Max 套餐，且只有本机运行 Claude Code 时才会更新；在 claude.ai 或云端的用量也算进限额，但要等你下次在本机使用时才会显示出来。状态栏输入中的其他内容 BurnDot 一概不读、不存。

**主题：** 小球、卡片和 BurnDot 的窗口有浅色和深色两种外观。“设置 → 主题”可选跟随系统（Windows 的应用模式，默认）、深色或浅色。“设置 → 悬浮球与外观”把每个皮肤显示为一张带小球和卡片实时缩略图的卡片，点击（或用方向键）即可立即应用。BITE 为默认；像素是暖色纸墨配色、方角；每种皮肤都有浅色和深色版本。Windows 高对比度模式下始终使用系统颜色。

**自定义皮肤：** 把 `skin.json` 放进 `<数据文件夹>/skins/<名称>/`（文件夹名为 1 到 32 个字符，只能是小写 `a`-`z`、`0`-`9`、`-` 和 `_`），然后在“设置 → 悬浮球与外观”中选择它的卡片（那里的“打开皮肤文件夹”会打开该文件夹，缺少 `skins` 时先创建）。皮肤只是数据：颜色、三个尺寸和一个像素标志，不含代码、图片或网址。BurnDot 只从这个文件夹读取，且只在启动、打开设置和在设置里选择皮肤时读取；不会下载皮肤，也不会往 `skins` 里写任何东西。没通过检查的皮肤（例如文字颜色对比度不足）不会被使用：显示 BITE，并在设置里说明原因。格式见英文文档 [docs/skins.md](docs/skins.md)，[docs/examples/skins/pixel/skin.json](docs/examples/skins/pixel/skin.json) 是写成文件的像素皮肤，可以从它改起。

**命令行：** Windows 用 `burndot-cli.exe`，Linux 用 `burndot`。常用示例：

```text
burndot-cli --json
burndot-cli --json --report daily --timezone Asia/Shanghai
burndot-cli --since 20260101 --until 20260131 --timezone UTC
burndot-cli --diagnose
burndot-cli --data-dir C:\path\to\folder --update-prices
```

完整参数请运行 `burndot-cli --help`，或见英文 README。环境变量 `BURNDOT_DATA_DIR` 只对 `burndot-cli` 生效（未给 `--data-dir` 或 `--portable` 时使用）；窗口程序使用“设置”里选的数据文件夹。`burndot.exe` 只是窗口程序，带任何参数时只打印一行提示，让你改用 `burndot-cli.exe`。

## 隐私

- **没有遥测、没有统计、没有匿名 ID。** 用量不会上传。
- **默认离线。** 价格表已嵌入程序（LiteLLM 公开价格表的子集，MIT，另加几条 LiteLLM 缺少、取自 Z.ai、阿里云、Kimi 和 MiniMax 价格页的标价）。
- **唯一的网络请求**只在你主动要求时发生：`--update-prices`，或“设置 → 更新价格”。它通过 HTTPS 从 `raw.githubusercontent.com` 下载公开价格表（默认地址 `https://raw.githubusercontent.com/BerriAI/litellm/main/model_prices_and_context_window.json`，也可用 `--price-url` 指定其他 `https` 地址）。该服务器以及网络路径上的设备能看到你的 IP 地址，以及有一个 BurnDot 客户端取了这个文件；不会发送任何用量信息。下载上限 32 MB，且会先检查是否含可用价格再替换 `prices.json`。
- **本地文件：** 你选择数据文件夹或便携模式之前不会写任何东西。之后会在该文件夹写 `usage-cache.json`、`settings.json`、`prices.json`，设置了 Claude 状态栏、Claude 实时周限额、Antigravity 周额度或 Codex 实时周限额时还有 `account-limits.json` 和它的空锁文件 `account-limits.json.lock`，并在程序旁写一个 `burndot-home.txt` 指针文件。不会退回写到 AppData 或 `~/.config`。在 AppData 的 Roaming 和 Local 文件夹里，BurnDot 只读上面为你打开的来源列出的用量文件，以只读方式打开。删除文件夹和指针文件即可清除全部。
- **Antigravity 周额度（默认关闭）：** 在“设置 → 来源”打开后，窗口程序每 15 分钟以及你点刷新时运行官方的 `agy usage --json` 命令（需要 agy 1.5.22 或更新，且在 `PATH` 里）。联网的是 agy 自己，用它自己的登录，和你平时用它一样；BurnDot 不读 agy 的 token、密钥环或任何文件，自己也不联网。每周百分比和重置时间存到 `account-limits.json`。如果 agy 要求登录、版本太旧，或回复里出现了一次模型对话，BurnDot 会停止询问，直到你把这项关掉再打开。
- **Claude 实时周限额（默认关闭）：** 在“设置 → 来源”打开后，窗口程序每 15 分钟以及你点刷新时，在数据文件夹里启动你自己的 Claude Code（在 `PATH` 里的 `claude`），用打印模式加 `--no-session-persistence --strict-mcp-config --setting-sources project`。BurnDot 只发送两个控制请求 `initialize` 和 `get_usage`，从不发提示词，所以没有模型对话，也不计费；收到回复后 Claude Code 立刻结束。联网的是 Claude Code 自己，用它自己的登录；BurnDot 不读它的凭据或任何文件，不写对话记录，也不动你的状态栏和 hooks。Claude Code 把 `get_usage` 标为实验性，以后的版本可能会改。如果找不到 Claude、没有套餐限额（未登录或用 API key）、它拒绝请求，或回复里出现了模型对话，BurnDot 会停止询问，直到你把这项关掉再打开。
- **Codex 实时周限额（默认关闭）：** Codex 的周限额平时取自它自己的日志，所以只有你在本机用过 Codex 才会变。在“设置 → 来源”打开后，窗口程序每 15 分钟以及你点刷新时向官方的 `codex app-server`（在 `PATH` 里）询问账号限额，Codex Cloud 的用量也就能显示出来。联网的是 Codex 自己，用它自己的登录；BurnDot 只发送 `initialize` 和 `account/rateLimits/read`，不读 `auth.json` 等任何 Codex 文件，收到回复后立刻结束 app-server。如果找不到 Codex 或它拒绝（未登录或用 API key），BurnDot 会停止询问，直到你把这项关掉再打开。
- **皮肤只是数据：** 本地皮肤是你放在数据文件夹 `skins` 中的 JSON 文件，只含颜色和尺寸。BurnDot 只读取它，不跟随那里的符号链接和目录联接，不会下载皮肤，也不会往该文件夹写任何东西。
- **只读日志，不修改。** 不跟随日志文件夹内部的符号链接和目录联接（日志文件夹本身是链接时，例如链接过去的 `~/.claude`，仍会读取）。看起来像凭据的文件（`auth.json`、cookie、token、密钥）不会被打开，Codex 的 `config.toml` 也不读取。
- **“报告问题”** 在本机生成诊断文本，去掉主目录、其他完整路径、账户名和类似对话内容的行，并原样只读显示，供你复制或另存为文件。BurnDot 不会发送；“打开 GitHub”只打开空白的新 issue 页面，只有你自己粘贴，报告才会出现在那里。可从托盘菜单、“设置 → 关于”或卡片上的“扫描失败”提示打开。

## 从源码构建

需要 CMake 3.20+、支持 C++20 的编译器、Python 3（价格表和时区表在构建时嵌入）。在 Linux 上构建程序需要 libcurl，因为价格更新代码（`burndot_net`）会链接它。核心库和不更新价格的测试不需要：配置时加上 `-DBURNDOT_WITH_NET=OFF`。

**Windows（MSVC，Visual Studio 2022）：**

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

**Linux（命令行和测试）：**

```sh
sudo apt install build-essential cmake ninja-build python3 libcurl4-openssl-dev
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build
./build/burndot_tests
./build/burndot_net_tests
```

没有 libcurl 时，同样的核心测试（没有命令行程序，也没有价格更新测试）：

```sh
cmake -S . -B build -G Ninja -DBURNDOT_WITH_NET=OFF
cmake --build build
./build/burndot_tests
```

**在别的 CMake 项目里使用：**用 `add_subdirectory` 或 FetchContent（固定在某个 tag）加入本目录，链接 `burndot_core` 和 `burndot_platform`（`BURNDOT_WITH_NET=ON` 时还有 `burndot_net`）。这时不会构建 BurnDot 的测试，除非设置 `BURNDOT_BUILD_TESTS=ON`。1.0 之前 C++ 头文件可能在任何版本中变化；稳定的接口是 JSON 输出。

单元测试只用合成日志。Windows 上用 `ctest --test-dir build -C Release` 运行。`burndot_tests` 不链接价格客户端；`burndot_net_tests` 会链接。通过 shell 调用命令行程序的那部分测试（`tests/test_cli.cpp`）只在 Linux 上、并且只在构建了命令行程序时才构建。

## 已知限制

- Codex 日志按流式逐行读取，任意大小的日志都会计入，且不会整份读进内存。单行超过 64 MB 时跳过该行并给出警告。其他来源仍会跳过大于 512 MB 的日志。
- Windows：BurnDot 只从 System32 加载 DLL，放在程序旁边的同名 DLL 不会被加载。这样一来，在 BurnDot 进程里运行的第三方输入法（例如搜狗、QQ、微信、百度输入法）可能找不到自己的辅助 DLL，在设置窗口里可能无法用它打字。微软拼音已验证可用。这是已知问题，如果你遇到了，请反馈。
- DeepSeek 价格按 2026-12-01 的官方页面；`deepseek-chat`、`deepseek-reasoner` 没有价格，按 $0 并标记。中国节假日表含 2026 年和 2027 年。
- Gemini CLI：只读每个项目 `chats/` 文件夹里的对话文件，从不读 `logs.json`（你输入的提示词），也不读 `~/.gemini` 里的设置和登录文件。提示 token 数包含缓存部分，会拆成缓存读取；思考 token 算作输出。回退（rewind）掉的回复仍计入，因为 token 已经花掉了。从旧版 `.json` 文件恢复的对话只计一次。
- Hermes Agent：BurnDot 以只读方式打开 `state.db`，只读其 `sessions` 表里的 token 和费用列，从不读消息、标题或 `~/.hermes` 里的其他内容。它从不写入数据库，也不会在旁边创建任何文件。Hermes 每个会话只记一个合计，所以整个会话的用量都算在它开始的那天。费用用 Hermes 记录的值：有服务商实际扣费时用它，否则用 Hermes 自己的估算。
- Copilot CLI：只读每个会话的 `events.jsonl`，并且其中只读用量回执（`session.usage_record`）和退出时写入的按模型合计，从不读你的提示词、回复，也不读 Copilot 的设置和登录信息。每张回执只计一次，恢复的会话文件里重复出现也一样；只有会话文件里没有回执时（旧版 Copilot CLI），才用它的退出合计。输入 token 数包含缓存读取和写入，会拆分出来。Copilot 按套餐和高级请求计费，所以费用是同样的 token 按该模型 API 价格计算的数。可选的 OpenTelemetry 导出不读取。
- Qwen Code：只读每个项目 `chats/` 和 `chats/archive/` 里的对话文件（`<会话 id>.jsonl`），并且其中只读回复的 token 数，从不读你的提示词、回复正文、提示词账本，也不读 Qwen Code 的设置和登录文件。提示 token 数包含缓存部分，会拆成缓存读取。思考 token 只算一次输出：服务商已把它算进回复数时不再加，总数显示它另算时才加上。只有总数的记录计入 token 数，但不计费用。`/branch` 复制的对话、归档过程中同时出现在 `chats/` 和 `chats/archive/` 的对话都只计一次。Qwen 模型按阿里云百炼国际站的标价计算。`qwen3-coder-plus` 等模型的单价随提示长度分档，每次请求按其提示所在的档位整体计价，与阿里云的计费方式一致。Qwen Code 自己的别名（如 `coder-model`）没有标价，会标为无价格。
- Kimi：只读每个会话的 `wire.jsonl`，并且其中只读用量行（Kimi Code 的 `usage.record`、Kimi CLI 的 `StatusUpdate` token 数），从不读你的提示词、回复、会话的 `context.jsonl`，也不读可能含 API 密钥的 Kimi 配置文件。Kimi Code 每次模型请求（对话步骤、提示预测、压缩）写一条记录，写在发起请求的代理自己的文件里，所以每条只计一次。Kimi CLI 的用量行不写模型名，而配置文件不读，所以这部分 token 记在 "unknown" 下、不计费用；同一步骤重复上报只计一次。Kimi 模型按 Moonshot 的标价计算；Kimi Code 套餐的 `kimi-for-coding` 没有标价，会标为无价格。
- Amp：只读 Amp `threads/` 文件夹里的对话文件（`T-*.json`），并且其中只读 token 数，从不读你的提示词、回复，也不读 Amp 的设置和 `secrets.json`。旧版 Amp 写的对话带用量账本，每次模型调用一条；BurnDot 只读这一份，缓存数取自它指向的那条消息。新版在每条回复上记 token 数。只有总数的记录会计入，但不计费用。Amp 按额度计费，所以费用是同样的 token 按该模型 API 价格算出的金额。对话文件会随对话增长被整体重写，扫描时碰上写到一半的文件会跳过，下次扫描再读。
- Droid：只读每个会话的 `<id>.settings.json`，并且其中只读模型、提供方锁定时间和 token 总数，从不读会话的 `.jsonl`（你的提示词和回复），也不读 Factory 的设置和登录文件。Droid 每个会话只记一份累计总数，所以整个会话的用量记在它开始的时间（提供方锁定时间；缺失时用文件最后修改时间）。思考 token 在输出数之外另记，按输出价计费。Droid 没记下模型的会话记在 "unknown" 下、不计费用。同一会话出现在两个文件夹里只计一次，取最新的那份。Droid 按套餐计费，所以费用是同样的 token 按该模型 API 价格算出的金额。
- Codebuff：只读每个对话的 `chat-messages.json`，并且其中只读助手消息的 token 数、模型和时间，从不读你的提示词、回复正文、`run-state.json`，也不读 Codebuff 的设置和登录文件。随版本和提供方不同，一条消息的用量记在三个位置之一，取最先找到的那个。OpenAI 风格的提示数包含缓存部分，会拆出来记为缓存读取；AI SDK 的 `cachedInputTokens` 在总数或模型表明它含在输入里时同样拆出。Codebuff 按额度计费，额度不读：费用是同样的 token 按该模型 API 价格算出的金额，只有额度没有 token 的消息不计。三个渠道（正式、dev、staging）里同名的对话算两个对话。
- Cline 和 Roo Code：只读每个任务的 `ui_messages.json` 和每个 Cline CLI 会话的 `<id>.messages.json`，并且其中只读已完成模型请求的 token 数、费用、模型和时间，从不读你的提示词、回复、任务的对话历史或元数据，也不读扩展的设置。仍在进行的请求、已删除请求或子代理请求的汇总不计。费用取 Cline 记录的值。OpenAI 风格的提供方（OpenAI、OpenRouter、DeepSeek、Gemini 等）报告的输入数包含缓存部分，会根据 Cline 随每次请求记下的提供方拆出；旧版本不记提供方，其请求按 Anthropic 方式读取，所以若用的是 OpenAI 风格提供方，缓存可能被重复计入。没记模型的请求记在 "unknown" 下。
- Goose：BurnDot 以只读方式打开 `sessions/sessions.db`，只读每个会话的 token 总数、模型、提供方、开始时间和工作目录（项目显示为最后一级目录名），从不读消息、会话名、配方或 Goose 目录里的其他内容，也从不写数据库或在旁边创建文件。Goose 每个会话只记一份总数，所以 BurnDot 第一次看到的会话用量记在它开始的时间。设置了数据目录（有用量缓存）时，之后会话新增的用量记在后来扫描发现数据库变化的时间，跨好几天的会话会分摊到这几天。Goose 的输入数包含缓存 token，所以 BurnDot 会把 Goose 记录的缓存读取和缓存写入从输入中扣出。旧版 Goose 的数据库没有缓存数，这时输入全部按新输入计价，用过缓存的会话费用会显示偏高。
- OpenCode：BurnDot 以只读方式打开 `opencode.db`，对每个助手步骤和上下文压缩只读 token 数、费用、模型、提供方、时间和会话（以及会话的工作目录，项目显示为最后一级目录名）。这些字段由 SQLite 在查询里从每条消息中取出，所以你的提示、回复和工具调用都不会进入 BurnDot；它从不写数据库，也不在旁边创建文件。旧的 `message` 表和新的 `session_message` 表里都有的消息只算一次，分叉会话复制过来的父会话消息也不会重复计算。OpenCode 的输出数不含推理 token，所以 BurnDot 会把推理 token 加进输出。通过 OpenCode 的 Claude Code 提供方（`claude-agent`）运行的步骤不计入，因为 Claude Code 自己会记日志，由 Claude 来源读取。OpenCode 在 Windows 上也把数据放在 `~/.local/share/opencode`。OpenCode 只以事件形式记录的用量（例如生成会话标题）不读取。
- Kilo CLI：OpenCode 的分支，使用 OpenCode 的旧表，从 `kilo.db` 以同样的方式、同样的限制读取。Kilo Code 编辑器扩展现在基于 Kilo CLI 运行，会话也存在那里；旧版扩展的任务（Cline 式的任务文件夹）不读取。
- ZCode：BurnDot 以只读方式打开 `cli/db/db.sqlite`，只读其 `model_usage` 用量记录中已完成的行（编号、开始时间、模型、提供方、token 数）以及每个会话的工作目录（项目显示为最后一级目录名），从不读提示、内容或原始用量。它从不写数据库，也不在旁边创建文件。ZCode 的输入数包含缓存 token，所以缓存读取和写入会从输入中扣出。ZCode 不记录费用，所以按价格表计算，GLM 模型用 Z.ai 的标价。Z.ai 的缓存存储标为免费，所以缓存写入按输入价计算。
- OpenClaw（原名 Clawdbot、Moltbot）：只读每个代理 `sessions/` 文件夹里的会话记录（包括 OpenClaw 保留的 `.deleted` 和 `.reset` 副本），以及 OpenClaw 2026.9 起每个代理的 `openclaw-agent.sqlite`；其中只读助手消息的 token 数、费用、模型、提供方、时间和模型切换。数据库以只读方式打开，这些字段由 SQLite 在查询里从每个事件中取出，所以消息正文不会进入 BurnDot。从不读 OpenClaw 的配置、凭据和代理工作区。被 `openclaw doctor --fix` 复制进数据库的记录行只算一次，以数据库里的为准。
- oh-my-pi（omp）：只读会话记录，并且其中只读助手消息和旁路模型调用（`model_usage`）的 token 数、费用、模型和时间，以及会话头里的工作目录（项目显示为最后一级目录名）。没有用量字段的行在解析前就跳过，所以提示词、回复和工具输出不会被解码。从不打开 omp 的设置、登录信息和 blob 存储。子代理的用量从它自己的会话记录计入，不会再从父会话的 task 结果里重复计入。分叉、分支和 `/tan` 克隆会复制父会话的调用，每次调用只算一次，并保留记录的费用。提供方侧的编排（orchestration）token 计入输入、输出和缓存读取。
- Devin：BurnDot 以只读方式打开 Devin CLI 的 `cli/sessions.db`，对每个助手步骤只读请求编号、模型、时间和 token 数，以及会话的工作目录（项目显示为最后一级目录名）。这些字段由 SQLite 在查询里从每个步骤中取出，所以你的提示、回复、工具调用和思考内容都不会进入 BurnDot；它从不写数据库，也不在旁边创建文件。Devin 常把同一个步骤并排存两份（请求编号和 token 数都相同），所以每个请求只算一次；它为保持缓存发出的请求是真实请求，照样计入。`transcripts` 文件夹不读：它是同一批步骤的导出。Devin 不记录费用，所以按价格表计算。带思考档位的模型名（如 `claude-opus-5-5-medium`）和 Antigravity 一样按基础模型定价；Devin 自己的 SWE 模型不在价格表里，会标为未定价。
- Mux（coder/mux，现名 Xum）：只读每个工作区的 `chat.jsonl`、`chat-archive.jsonl` 和 `headless-usage.jsonl`，以及 Mux 复制到 `subagent-transcripts/` 下的已结束子代理的同名文件；其中只读每条回复的 token 数、模型和时间、它的工具自己发起的模型调用，以及后台调用（标题、状态行、记忆），从不读你的提示词、回复、工具输出，也不读 Mux 的 `config.json`、密钥和其他文件。输入包含缓存读取和写入，会拆成三部分（Mux 在 2026 年 2 月改用 AI SDK 6 之前写下的 Anthropic 记录，缓存不在输入里，按原样读取）；输出包含推理，按输出价计费。复制到分叉、轮转进归档、或复制进子代理归档记录的调用都只计一次。Mux 记录了提供方（`anthropic:claude-sonnet-4-5`），费用按该模型的 API 价格算，不管提供方实际收多少。
- Zed：BurnDot 以只读方式打开 Zed 的 `threads/threads.db`，对每个代理对话只读它的累计 token 数（`cumulative_token_usage`）、模型、最后更新时间和第一个文件夹（显示为项目的最后一级文件夹名），从不读消息、摘要或 Zed 的设置。每个对话的数据是 zstd 压缩的 JSON，需要整体解压，但其中别的内容都不保留。Zed 不记录每次请求的时间，所以 BurnDot 第一次看到的对话用量记在对话最后更新的时间。设置了数据目录（有用量缓存）时，之后每次扫描只把对话比上次扫描新增的用量记在对话新的更新时间，并按当时的模型计，继续一个对话不会再把之前的用量挪到今天。日期取决于 BurnDot 何时扫描：没有数据目录、删除缓存后或换一台电脑时，对话的用量又会记在最后更新的时间。累计数变少（对话被重置或替换）时，整个对话记在最后更新的时间。子代理是单独的对话。Zed 自带模型和其他提供方计费方式不同，所以费用是同样的 token 按该模型 API 价格算出的金额。
- Forge：BurnDot 以只读方式打开 Forge 的 `.forge.db`。由 SQLite 从保存的对话里只取出每条消息的 token 数（`usage`）和模型，消息、标题和 Forge 的设置都不会到达 BurnDot。提示 token 数包含缓存读取（`cached_tokens`，显示为缓存读取）和缓存写入（Forge 不单独记录，所以算作输入）。Forge 只是估算的 token 数会跳过。费用用 Forge 保存的提供方金额，没有时按该模型 API 价格计算。Forge 不记录每条消息的时间，所以一条消息记在第一次看到它的那次扫描时对话的最后更新时间。设置了数据目录（有用量缓存）时，对话继续后，之前扫描看到的消息保留原来的日期；没有数据目录时，对话的所有消息都记在它最后更新的时间。被压缩替换掉的消息不再计入。
- Mistral Vibe：BurnDot 对每个会话只读一个累计值。Vibe 2 会话读 `meta.json` 里的 `stats`（`session_prompt_tokens`、`session_completion_tokens`、`session_cached_tokens`）。Vibe 3 会话读最新一次保存的 `checkpoint.json` 里的 `committed_token_usage`，以及该会话 `meta.json` 里的模型名。只保留这些 token 数、模型和时间，消息（Vibe 3 单独存放）、标题、文件夹和 Vibe 的配置都不保留。缓存 token 显示为缓存读取；Vibe 不记录缓存写入。Vibe 3 只计入会话保留下来的回复，被丢弃的回复（中断或重试后）不计入。Vibe 不记录每次请求的时间，所以整个会话的用量记在它最后保存的时间（Vibe 2 用结束时间）。子代理是单独的会话。在 Vibe 配置里用 `save_dir` 指定的会话文件夹不会自动找到，请用 `--vibe` 指定。较新版本的 Vibe 若改用其他存储布局，暂时读不到。费用按 Mistral 的标价计算。Vibe 2 记的是 Vibe 自己的模型别名：`devstral-2` 按 Devstral 2 计价，`devstral-small` 按 Devstral Small 计价；本地模型（`local`）没有标价，会标为无价格。
- MiniMax Code（命令行 `mcode` 和桌面版）：BurnDot 以只读方式打开 `v2/sqlite/runtime-state.sqlite`，只读其中的 `local_runtime_token_usage` 记录，每次模型调用一行（会话、模型、时间和 token 数），以及每个会话的工作目录（项目显示为最后一级目录名），从不读消息、标题、原始用量、MiniMax 的 `config.yaml` 和登录信息。输入不含缓存读取和写入，输出已包含推理。你自己添加的提供方，MiniMax Code 记录的费用是 0，所以所有行都按价格表计算，MiniMax 自己的模型用其官网标价；M Plan 订阅的计费方式不同。M3 及之后的模型没有列出缓存写入价，所以缓存写入按输入价计算。不计入的有：MiniMax Code 没有记在这里的调用（如压缩会话）、回退会话时被它删掉的轮次，以及 `v2` 文件夹出现之前的版本的用量。配置档的文件夹（`~/.minimax-<profile>`）不会自动找到，请用 `--minimax` 指定。
- Antigravity：只读纯文本对话记录，不读会话数据库，也不读旧版本加密的 `.pb` 文件。记录里没有缓存写入数，输出 token 已包含思考 token（两者都按输出价计费，所以费用不受影响）。带思考档位的模型名（如 `gemini-3.8-flash-high`、`claude-opus-5-5-medium`）按基础模型定价。旧版 `agy` 写的记录不带 token 数，这些步骤不计入。Antigravity 多为订阅制，所以费用是同样的 token 按 Gemini API 价格计算的数。
- 未验证：读屏软件、各种 DPI 缩放、多显示器混合 DPI、Windows 10、ARM64 等，详见英文 README。

## 贡献、安全、许可

见 `CONTRIBUTING.md`、`SECURITY.md`、`CHANGELOG.md`。BurnDot 使用 MIT 许可（`LICENSE`），内置第三方代码与数据见 `THIRD_PARTY_NOTICES.md`。
