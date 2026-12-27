# HDF5 Browser

轻量、快速、跨平台、只读的 HDF5 桌面浏览器。使用 C++20、Dear ImGui、GLFW/OpenGL 与官方 HDF5 C 库构建，面向需要直接查看 HDF5 文件结构、属性与常见数据的科研、工程和开发场景。

当前版本完成 **H01–H03 阶段**：工程建设、基础文件浏览、基础数据类型与内容预览，以及大型数值 Dataset 的一维分页、二维矩阵局部窗口和高维通用二维切片浏览。

## 当前功能

- 多文件标签：原生文件对话框（Ctrl+O）、拖放打开、命令行参数打开、重复路径复用已有标签、关闭标签（Ctrl+W）与切换（Ctrl+Tab）。
- 文件管理器式主界面：左侧懒加载导航树、中间 Group 列表 / 对象查看区、右侧即时预览与属性面板；左右面板可拖拽调整宽度、可隐藏。
- 导航语义：单击只选择并预览，双击进入 Group 或打开 Dataset / 命名类型；路径栏可点击跳转到祖先 Group，Ctrl+L 可直接编辑 HDF5 绝对路径；支持前进 / 后退 / 返回上级，历史记录保存各位置的选择与过滤状态。
- 当前 Group 内容：名称、类别/类型、形状、有限预览列；按名称过滤与 Group 优先 / 名称升序 / 降序排序；右键复制名称、路径、完整值或截断预览（明确标注截断）。
- 数据类型展示：
  - 标量数值（8/16/32/64 位有符号/无符号整数、Float32/Float64），保留 64 位整数精度、NaN/±Inf/-0 与可往返解析的完整精度文本；
  - 固定长度与可变长度字符串：按 HDF5 `NULLTERM` / `NULLPAD` / `SPACEPAD` 规则解码，显示 ASCII / UTF-8 标记与编码/填充诊断；非法 UTF-8 以 `\xNN` 明确转义显示，原始字节视图可查看存储字节；
  - **H03 范围浏览（数值 Dataset）**：
    - 一维数组分页：默认每页 1000 元素，可选 256 / 512 / 1000 / 2048 / 4096；首页 / 上一页 / 下一页 / 末页、指定起始索引跳转、当前范围与页码显示、复制当前页 TSV；完整保留 Int64/UInt64 精度与 NaN/±Inf/-0；
    - 二维矩阵局部窗口：默认 100 行 × 50 列，可调整行/列起始与行列窗口大小；边缘窗口按实际剩余行列截取并显示实际范围；上移/下移/左移/右移/回到起点；复制当前矩阵区域 TSV；单次窗口受元素数（8192）、列数（256）与字节预算（1 MiB）约束，超预算明确提示且不读取；
    - 三维及以上通用二维切片：默认最后两个维度为横轴（列）/纵轴（行），其余维度固定索引为 0；任意选择两个不同维度作为横纵轴、交换轴、修改固定索引；读取缓冲按原始维度顺序解释并通过显示层映射/转置到行列方向，不修改 Dataset；非法轴/固定索引/边界与空维度均不会越界读取；
    - 范围输入只接受非负十进制整数，拒绝负数/溢出/非数字；输入在按 Enter 或点击“应用/跳转”后才读取，不在键入字符时访问 HDF5；当前页/窗口/切片状态随 Dataset 视图缓存，切换对象后返回可恢复；
  - 一维/二维字符串表格与单元素文本详情（沿用 H02 的有限读取范围）；
  - 标量字符串 / 长文本视图：自动换行、只读可选中文本模式、复制原文、原始字节十六进制视图；有效 JSON 可切换格式化显示（保留原始数字与转义词法，复制原文始终可用）；
  - 空数据状态：明确区分 Null Dataspace、零长度维度数组、空字符串；
  - 暂不支持的类型（Enum、Compound、H5T_ARRAY、Vlen 序列、Reference、Opaque、Bitfield、Complex 等）展示递归结构描述、类型/空间/存储元数据与明确的非崩溃提示。
- Attribute：根 Group、普通 Group、Dataset 与命名类型的属性列表（名称、类型、形状、有限值预览）；变长属性默认不自动读取，点击属性详情后可显式请求读取；大属性在预算外不自动读取；属性列表提供“刷新属性列表”按钮，可只刷新该对象的属性元数据与属性值预览缓存。
- 缓存与刷新：读取缓存按 Dataset 路径 + 完整 N 维 Selection 区分并设置条目/字节 LRU 上限；F5 刷新当前 Group 时仅清理该 Group 子树相关列表/预览/读取/属性/树节点缓存，刷新 Dataset 时仅失效该 Dataset 的读取、预览、Viewer 状态与属性缓存并重新获取父 Group 列表元数据（不影响无关分支缓存）；刷新 Attribute 只失效该对象的属性状态、属性预览和属性读取缓存；关闭标签释放文件会话与全部缓存。
- 访问安全边界：
  - 只读打开，不写入或修复原文件；
  - 禁用 HDF5 动态插件加载，不加载不可信过滤器插件；
  - 默认不跟随外部链接；外部原始存储、虚拟数据集、含第三方/未知过滤器的 Dataset 仅展示元数据；
  - 内部软链接受控解析（深度上限与循环检测）；通过祖先对象身份识别并阻止 Group 循环分支；悬空/循环/外部链接显示可理解的错误；
  - 所有 Dataset 内容读取都受元素数量、字节数与可变长度分配预算限制（使用自定义 VLEN 内存分配器限制 Dataset 的可变长度字符串读取）。

## 界面与快捷键

| 操作 | 行为 |
|---|---|
| Ctrl+O | 打开 HDF5 文件（可多选） |
| Ctrl+W | 关闭当前标签 |
| Ctrl+Tab / Ctrl+Shift+Tab | 切换下一个 / 上一个文件标签 |
| Ctrl+L | 编辑地址栏 HDF5 绝对路径（Enter 定位，Esc/取消退出） |
| Alt+← / Alt+→ | 后退 / 前进 |
| Alt+↑ | 返回上级 Group |
| F5 | 刷新当前 Group / Dataset / 命名类型：仅失效当前对象或 Group 子树相关缓存后重新读取，范围视图恢复默认范围 |
| 单击对象行 | 选择并更新右侧预览 |
| 双击对象行 | 进入 Group / 打开 Dataset 或命名类型 |
| 右键对象行 | 打开、复制名称、复制路径、复制完整值或截断预览 |
| 拖入文件 | 作为新标签打开（不依赖扩展名） |

## 构建

环境要求：

- Linux x86_64（已验证）或 Windows（代码已包含平台处理，但本环境未验证构建/运行）；
- C++20 编译器（已验证 GCC 16.2.1）；
- xmake >= 3.0（已验证 3.1.3）；
- HDF5 C 库开发包（已验证 2.3.1；代码为 HDF5 >= 1.12 设计，并对 HDF5 2.x 的 `H5T_COMPLEX` 做了版本保护，其他版本未实测）；
- Linux 额外系统依赖：pkg-config、GTK3 开发库（nativefiledialog-extended 的 Linux 后端）、OpenGL / X11 开发库；
- xmake 包：`imgui 1.91.9`（glfw + opengl3 配置）、`glfw 3.4`、`nfd 1.4.1`（本地包定义见 `xmake/packages/n/nfd.lua`）。首次构建需要网络下载或本机 xmake 包缓存；`third_party/implot` 已随仓库提供（MIT）。

Linux 构建与运行：

```bash
xmake f -m release -y
xmake build hdf5_browser
./build/linux/x86_64/release/hdf5_browser [file1.h5 file2.h5 ...]
# 或
xmake run hdf5_browser tests/samples/basic.h5
```

调试构建：

```bash
xmake f -m debug -y
xmake build hdf5_browser
./build/linux/x86_64/debug/hdf5_browser tests/samples/basic.h5
```

Windows 说明：

- `src/platform/path.cpp` 严格转换宽字符命令行参数为 UTF-8（使用 `WideCharToMultiByte` 返回长度包含终止符的约定、检查实际返回值并移除终止符；失败时向 stderr 返回明确错误并退出，不静默使用部分结果）。
- 文件路径优先以 UTF-8 传给 HDF5（`hdf5_file_path_candidates` 第一个候选）；若当前 Windows HDF5 窄字符文件驱动需要 ANSI 代码页，仅在该路径可无损、往返验证通过时提供第二个 ANSI 候选，绝不进行有损转换。实际 Windows HDF5 构建对 UTF-8 的支持情况尚未在本环境实测，需在目标 Windows/中文路径样本上按 H03 验收清单验证。
- 需要提供 HDF5 C 库（xmake 系统包或自定义包），并配置 MSVC C++20 工具链。

## 测试与样本

测试为无窗口 Core / Document / Viewer 正确性测试，不依赖 ImGui、GLFW 或 OpenGL：

```bash
xmake f -m release --build_tests=y -y
xmake build hdf5_browser_tests
./build/linux/x86_64/release/hdf5_browser_tests
```

测试覆盖 2077 项断言：路径与字符串工具、UTF-8 / 填充规则、JSON 格式化、数值精度与特殊值、字节序、形状语义、空/Null 空间、全部样本文档的读取与链接/循环/安全策略、导航与历史语义、预览预算与缓存重试、属性全文读取策略、内容计划与预算规则、H03 一维分页/二维窗口/高维切片模型与边界、轴交换后的显示索引映射、缓存命中与 LRU 淘汰、Group/Dataset/Attribute 分级刷新失效、只读快照核对、会话关闭后的 HDF5 句柄释放检查。

生成可复用测试样本（需要 Python 3、h5py、numpy；另需 C 编译器生成特殊的固定字符串/链接/外部存储样本）：

```bash
python3 scripts/gen_samples.py           # 生成 tests/samples/*.h5
python3 scripts/gen_samples.py --large   # 额外生成 tests/samples-large/large.h5（不提交）
```

注意：`gen_samples.py` 会覆盖 `tests/samples/` 下文件。若 GUI 正以只读方式打开这些样本，HDF5 文件锁可能导致写入失败，请先关闭对应标签/程序再重新生成。

样本说明：

| 文件 | 覆盖内容 |
|---|---|
| `tests/samples/basic.h5` | 根属性、Group 层级、空 Group、同名不同路径对象、标量/字符串/数组与属性 |
| `tests/samples/types.h5` | 常见整数与浮点标量、极值、NaN/Inf/-0、大端存储、各类形状、长/多行/JSON 字符串、固定与可变字符串数组 |
| `tests/samples/containers.h5` | Enum、Compound（含嵌套）、`H5T_ARRAY` 命名类型与数据集、Vlen 序列、Reference、Complex、虚拟数据集、多种 Attribute |
| `tests/samples/ranges.h5` | H03 分页样本（有符号/无符号 64 位、Float64 特殊值、单元素、恰好一页）、分块压缩二维矩阵（300×200 Float32、150×120 Float64）、3/4/5 维切片、长度 1 退化维度与空高维数组 |
| `tests/samples/special.h5` | NULLTERM/NULLPAD/SPACEPAD、UTF-8/ASCII 标记不一致、非法 UTF-8、内嵌 NUL、变长字符串、外部存储、硬链接/软链接/悬空/循环链接、Group 循环、Opaque、Bitfield |
| `tests/samples/vds_source.h5` | 虚拟数据集源文件 |

## 目录结构

```text
hdf5-browser/
├── xmake.lua                 # Core 静态库 + GUI 可执行文件 + 测试目标
├── src/
│   ├── core/                 # 独立 HDF5 访问层（RAII、类型/空间/链接、受控解析与读取）
│   ├── document/             # 文件会话、导航/历史/选择、树状态、读取与预览缓存
│   ├── viewer/               # 不依赖 GUI 的类型格式化、字符串解码、JSON、预算计划与预览模型
│   ├── browser/              # ImGui 界面：标签、工具栏、导航树、Group 列表、内容视图、预览、属性
│   ├── app/                  # 主程序窗口、应用状态与调度
│   └── platform/             # 路径编码转换、原生文件对话框
├── tests/                    # test_core.cpp 与小型验证样本
├── scripts/                  # 样本生成脚本（gen_samples.py / gen_special_samples.c）
├── third_party/implot/       # ImPlot 0.16（MIT，预留给 H04 绘图阶段）
├── resources/                # 预留资源目录（当前字体使用系统字体，不随仓库分发）
└── docs/dev/                 # 总体设计、阶段任务书与阶段总结
```

## 当前限制（H01–H03 范围）

- 仅支持只读访问；不提供编辑、创建、删除对象或修复原文件。
- H03 范围浏览仅支持标准有符号/无符号整数与 Float32/Float64 Dataset。高维字符串数组、Enum、Compound、`H5T_ARRAY`、Vlen 序列、Reference、Opaque、Bitfield、Complex 等仍仅展示结构/元数据，不解析内容；字符串一维/二维表格仍沿用 H02 的有限读取范围（不支持分页/任意窗口）。
- 数值范围浏览单次读取预算：最多 8192 个元素、最多 256 列、最多 1 MiB；一维分页档位 256/512/1000/2048/4096（每页实际元素数还受总元素数截断）；二维/切片默认窗口 100 行 × 50 列，可调整但超出预算会明确提示且不执行读取。
- 分页、矩阵窗口和高维切片只影响读取范围与显示映射，不修改原 Dataset；不支持步长抽取/间隔采样、三维及以上可视化、自动推断物理轴含义。
- 范围状态保存在当前会话的 Dataset 视图缓存中；切换对象后返回同一 Dataset 可恢复上次范围，F5 刷新 Dataset 会失效该视图并恢复默认范围；不把页码范围写入导航历史。
- 读取为同步操作（本阶段未引入后台 I/O 线程或取消机制）；同步读取期间界面不重绘，因此“正在读取”状态不会持续显示为一个独立画面，读取成功 / 范围无效 / 超出预算 / HDF5 读取失败 / 类型不支持 / 空数据均有明确区分。慢速文件或复杂过滤器仍可能造成短暂阻塞。
- 对分块/压缩 Dataset 的局部读取可能触发一个或多个完整 Chunk 的解压（HDF5 行为），不保证磁盘 I/O 严格与返回元素数成正比；本阶段未引入预取或异步任务。
- 非标准精度/非 IEEE 标准浮点、保留字符串字符集等类型不会回退为 double 或静默截断，只会标注为暂不支持。
- 可变长度属性因 `H5Aread` 无法设置局部选择或自定义内存分配器，默认不自动读取；在属性详情中显式点击“读取内容”后才读取（存在无法预先严格限制库内部分配的风险，界面已提示）。Dataset 的变长字符串读取通过自定义分配器限制在 1 MiB（预览 64 KiB）内。
- 与 HDF5 文件锁/外部变化相关的自动监控不提供；F5 按上述范围刷新当前对象/Group 子树/属性缓存，或关闭后重新打开。
- 字体使用主机系统中文字体（优先 Noto Sans CJK）；若系统没有可用中文字体，界面中文可能显示为方框。仓库不包含字体文件。
- 仅在 Linux x86_64（Xvfb 软件 OpenGL 环境）验证了构建、运行与交互；Windows 平台代码（包括 H03-0 命令行参数与路径编码策略修复）已编写但尚未在本环境实测。

## 许可证与第三方组件

项目采用 MIT 许可证（见 `LICENSE`）。第三方组件与许可证记录见 `THIRD_PARTY.md`。
