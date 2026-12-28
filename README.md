# HDF5 Browser

轻量、快速、跨平台、只读的 HDF5 桌面浏览器。使用 C++20、Dear ImGui、GLFW/OpenGL 与官方 HDF5 C 库构建，面向需要直接查看 HDF5 文件结构、属性与常见数据的科研、工程和开发场景。

## 快速浏览

1. 将文件拖入窗口，或按 `Ctrl+O` 打开。多个文件会分别显示在标签页中。
2. 在中间列表按名称筛选，单击对象查看右侧预览，双击或点击预览中的“进入组”“打开”继续浏览。按 `Alt+↑` 返回上级并选中刚离开的对象。
3. 点击属性行查看详情。变长字符串等需要手动读取的属性，点击“读取内容”后才会加载。
4. 打开数值数据集后，可按维度切换表格、曲线和热图。行列索引从 0 开始，范围摘要中的“列 0–49”表示前 50 列。查看高维热图时，展开“调整行列范围与切片”选择坐标轴和固定索引。

**宽表与复制**　一次读入超过 256 列时，用“上一组列”和“下一组列”切换显示。复制当前表格或当前页的 TSV 时，包含本次读取范围内的全部已选列。例如，读入 600 列后，即使屏幕只显示第 256–511 列，复制结果仍包含这 600 列。

## 当前功能

- 多文件标签：原生文件对话框（Ctrl+O）、拖放打开、命令行参数打开、重复路径复用已有标签、关闭标签（Ctrl+W）与切换（Ctrl+Tab）。
- 文件管理器式主界面：左侧懒加载导航树、中间 Group 列表 / 对象查看区、右侧即时预览与属性面板；左右面板可拖拽调整宽度、可隐藏。
- 导航语义：单击只选择并预览，双击进入 Group 或打开 Dataset / 命名类型；路径栏可点击跳转到祖先 Group，Ctrl+L 可直接编辑 HDF5 绝对路径；支持前进 / 后退 / 返回上级，历史记录保存各位置的选择与过滤状态。
- 当前 Group 内容：名称、类别/类型、形状、有限预览列；按名称过滤与 Group 优先 / 名称升序 / 降序排序；右键复制名称、路径、完整值或截断预览（明确标注截断）。
- 数据类型展示：
  - 标量数值（8/16/32/64 位有符号/无符号整数、Float32/Float64），保留 64 位整数精度、NaN/±Inf/-0 与可往返解析的完整精度文本；
  - **H04-3 Enum（枚举）Dataset / Attribute**：
    - HDF5 Enum 的实际内容以基础整数形式存储，类型语义由原始 `TypeInfo`（Enum 类别、基础类型 `super` 与成员表）保存，读取后复用现有 `Int64` / `UInt64` 数据缓冲区与缓存、预算和错误语义，不引入独立的 Enum 值类型；
    - 支持基础类型为完整精度、零位偏移、可识别字节序（Little Endian / Big Endian）的标准 Int8/Int16/Int32/Int64 与 UInt8/UInt16/UInt32/UInt64；读取时使用 HDF5 原生基础整数类型完成字节序转换并保留真实底层数值，包含未在成员表中的未定义枚举值；
    - 展示统一为 `名称 (底层整数值)`，例如 `Normal (0)`、`Critical (2)`；未匹配成员的值显示 `未定义 (7)` 并保留精确底层数值，绝不替换为零或默认成员；有符号按 Int64、无符号按 UInt64 精确匹配（不使用 double 中间值，保留负数与大于 2^53 的 UInt64 精度），支持连续、非连续、非递增成员顺序；
    - 支持 Enum 标量、一维分页表格、二维矩阵局部窗口、三维及以上切片、Dataset 预览与截断提示、单元素/当前范围 TSV 复制，以及 Group / Dataset / Named Datatype 上的 Enum Attribute 自动预览、显式读取与预算拒绝；底层数值和显示名称始终同时保留；
    - **Enum 暂不支持曲线和热图**：虽然底层读取映射为整数，但基于原始 `TypeClass::Enum` 显式阻止进入 H04-1/H04-2 曲线、多曲线、热图规划与视图切换；非标准整数宽度/精度、位偏移或无法判断符号/字节序的基础整数 Enum 仅保留结构描述与元数据，不读取内容；
  - **H04-4 Compound（复合）Dataset / Attribute**：
    - 独立 Compound Viewer（不塞入普通数值表格/矩阵）：展示完整递归成员结构、文件偏移、成员类型与可读取性；默认选中所有受支持顶层成员并保持 HDF5 定义顺序，支持勾选/取消、全选、全不选、恢复默认，以及上移/下移调整字段显示顺序（不修改文件类型定义）；第一版读取字段集合 = 显示字段集合；无可选字段时仍展示完整结构与 Shape，且不发起读取；
    - 成员支持范围：顶层标准 Int8/16/32/64、UInt8/16/32/64、Float32/64、H04-3 规则支持的 Enum（保留原始 Enum 类型/成员表与底层整数，含负数、大 UInt64 与未定义值）以及固定长度字符串（NullTerm/NullPad/SpacePad、ASCII/UTF-8，复用现有解码与诊断）；以下成员保留完整结构但不可读取并给出具体原因：嵌套 Compound、Vlen、可变长度字符串、Reference、Opaque、Bitfield、Time/Complex、非标准宽度/精度/位偏移或字节序基础数值以及非标准基础 Enum（`H5T_ARRAY` 成员已在 H04-5 中纳入支持，见下）；不支持成员不阻断同记录中其他受支持成员读取；
    - 读取机制：Core 按文件成员名称匹配所选成员，为每个所选成员构建原生内存类型并计算紧凑内存偏移与记录大小（全部 checked 加法/乘法），创建临时 `H5T_COMPOUND` 后通过一次 `H5Dread`（Dataset）或 `H5Aread`（Attribute）完成组合转换，再按偏移用 `memcpy` 安全分发到各字段 `DataBuffer`；不依赖文件偏移/顺序/填充与内存一致，不 `reinterpret_cast` 为 C++ 结构体；支持文件端非连续偏移、定义顺序≠偏移顺序、成员间填充、LE/BE 数值与 Enum；Enum 实测通过原生基础整数内存成员保留未定义值/负数/大 UInt64；固定字符串内存成员保持定长、填充与字符集语义；
    - 对象范围：Scalar Compound Dataset 直接键值详情；Rank 1 Compound Dataset 提供记录表格（首列元素索引+按显示顺序的所选字段列）、单条记录详情（复用当前读取缓存）、分页/记录范围控件（每页记录数与起始记录跳转）；Rank 2+ Compound Dataset 仅展示完整类型结构与 Shape 并明确说明不提供记录表格，不会静默展平为一维；Scalar/Rank 1 Compound Attribute 复用属性预览、显式读取、预算与同一 Compound 控件/表格/详情；Rank 2+ Compound Attribute 仅展示结构与 Shape；
    - 复制：支持单单元格复制与当前页/当前表格 TSV 复制；TSV 每个单元格使用与界面一致的类型感知完整格式（数值/Enum/固定字符串），字符串中的制表符、换行、回车、NUL、双引号与反斜杠使用双引号包裹并转义为 `\t`、`\n`、`\r`、`\0`、`\"`、`\\`，保证可辨识且不改变底层值；
    - 预算与缓存：复用 `ReadLimits`（元素数=记录数、字节数、0=不限）；预算同时计入临时记录缓冲区与分发后各字段 `DataBuffer` 的实际分配规模（`临时字节 + 字段结果字节`），溢出/预算拒绝/HDF5 读取或转换失败明确返回错误且不留下部分成功结果；Compound 读取缓存键包含对象身份、Attribute 名称、记录起始/数量、规范化字段集合（固定排序，因此相同字段集合不同显示顺序复用缓存）与完整类型签名；不同字段集合缓存隔离；显示顺序变化只影响 UI 不重新读取 HDF5；Compound 视图状态（已选字段/显示顺序/记录范围/每页大小）保存在 Dataset 视图状态缓存，刷新/设置应用失效、关闭会话释放；Attribute Compound 视图状态与属性缓存/刷新/关闭生命周期一致；
    - **Compound 暂不支持曲线和热图**：基于原始 `TypeClass::Compound` 在支持判断、视图规划、模式切换与 GUI 入口全部拦截，部分数值成员不会让 Compound 误入普通数值分页/曲线/热图；
  - **H04-5 Array（数组）Dataset / Attribute / Compound 成员**：
    - `TypeInfo` 保留 `super` 基础元素类型与 `array_dims` 内部维度；新增统一 checked 辅助接口（`validate_array_layout` / `array_values_per_element` / `array_element_byte_offset` / `type_values_per_record` / `value_flat_index`），统一计算维度乘积、基础值偏移、每记录元素数与扁平索引，检查 ndims > 0、维度合法、乘积/字节/偏移溢出、总大小与基础类型大小一致性；嵌套 Array、Array 内 Compound/Vlen/可变长 String/Reference/Opaque/Bitfield/Time/Complex、非标准宽度/精度/偏移/字节序数值及非标准基础 Enum 均保留完整结构并返回具体原因；
    - 第一版支持标准 Int8/16/32/64、UInt8/16/32/64、Float32/64、H04-3 规则支持的 Enum（保留未定义值/负数/大 UInt64 与 LE/BE 转换）和固定长度字符串（保留长度、NullTerm/NullPad/SpacePad 填充与 ASCII/UTF-8 字符集）；独立 Array Dataset/Attribute 通过 `H5Tarray_create2` 构造对应 Memory Array Type（数值 `H5T_NATIVE_*`、Enum 原生基础整数、固定字符串 `H5Tcopy`），一次 `H5Dread` / `H5Aread` 后安全分发到现有扁平 `DataBuffer`，不引入递归值容器，不混淆外部 Dataspace 与内部 Array 维度，不展平 Rank 2+ 外部数据空间；
    - 独立 Array Dataset/Attribute 支持 Scalar（1 个外部元素，缓冲区含 `values_per_element` 个基础值）和 Rank 1（按外部元素分页/读取，`count × values_per_element` 个基础值）；Rank 2+ 仅展示完整类型结构与 Shape 并明确说明不提供内容表格。内部维度遵循 HDF5 C 顺序（最后一维变化最快），如 `[2, 3]` 与 `[3, 5, 13]`；
    - 独立 Array Viewer：Scalar 显示完整 Array 详情（一维向量、二维矩阵行列、三维+维度信息与有限首切片摘要）；Rank 1 表格每行一个外部元素（首列外部索引 + 一个 Array 摘要单元格），复用现有分页/起始记录控件，选中行详情复用已读取数据；完整类型/内部维度/基础类型信息与空/不支持/预算/读取失败状态分别呈现；Array Attribute 复用属性预览、显式读取、自动预览与显式预算区分（NeedsExplicit / OverBudget / Unsupported / Error）与同一 Array 展示/详情；
    - Compound 内 Array 成员：将构造好的 Memory Array Type 作为成员插入临时 Memory Compound Type，继续复用按名称匹配、紧凑内存偏移、单次 `H5Dread`/`H5Aread` 与 `memcpy` 分发架构；`CompoundFieldBuffer` 数据为每记录 `values_per_record = product(array_dims)` 个基础值的扁平序列，支持 Enum/固定字符串语义且不支持成员不阻断其他字段；普通 Compound 表格中 Array 始终占一个字段列：小型一维显示完整内容，较大一维显示有限预览 + 总元素数（如 `[...] (128 elements)`），二维/三维+显示 `Array[3 × 5]` / `Array[3 × 5 × 13]` 维度摘要；记录详情显示一维列表、二维矩阵（保持 C 顺序行列对应）或三维+维度信息与有限切片，并复用已读取缓冲区；
    - 复制：Array 单元格/当前记录/当前页 TSV/详情均支持完整复制（明确复制完整数组而非表格截断摘要）；Array 在 Compound 表格中仍占一个 TSV 字段，数组文本内部的分隔符/引号/制表符/换行统一经 `escape_tsv_cell` 转义（双引号包裹，`\t` `\n` `\r` `\0` `\"` `\\`），不破坏 TSV 列结构；复制字符串仅在用户操作时生成，不在每帧预生成大字符串；
    - 预算与安全：Array/Compound-Array 读取同时约束外部记录数与内部基础元素数，并计算临时数组缓冲 + 最终 DataBuffer 字节（固定字符串槽位计入原始字节与 `std::string` 结果开销），全部维度/记录/偏移/字节容器计算使用 checked 运算；遵守现有 `ReadLimits`（0=不限）、只读/RAII/链接循环/虚拟/外部存储/未知过滤器策略；失败/溢出/分配失败/转换失败不留下部分结果，句柄正确释放，预算失败可按预算签名重试；
    - 缓存与隔离：独立 Array 读取复用现有严格 LRU 读取缓存，键包含对象/Attribute 身份、记录范围、完整类型签名（`TypeInfo` 类别/大小/字节序/精度/Enum 成员/Array 维度与基础类型/Compound 成员偏移顺序/截断标记等）与失败预算签名；Array 视图状态（page_size/record_start）保存在 Dataset 视图 LRU 缓存，Array Attribute 视图状态随属性/对象刷新与关闭失效；多文件标签缓存彼此隔离；
    - **Array 禁用普通数值表格分页/曲线/多曲线/热图**：基于原始 `TypeClass::Array` 在 `plan_dataset_content` / `plan_dataset_preview` / `plan_dataset_range` / `supports_range_view` / `supports_plot_view` / `plan_plot_data` / `supports_heatmap_view` / `plan_heatmap_data` / 视图模式切换 / GUI 入口全部拦截，数值基础类型不会使 Array 被当作普通数值 Dataset；普通数值、Enum、Compound 既有行为保持；
  - 固定长度与可变长度字符串：按 HDF5 `NULLTERM` / `NULLPAD` / `SPACEPAD` 规则解码，显示 ASCII / UTF-8 标记与编码/填充诊断；非法 UTF-8 以 `\xNN` 明确转义显示，原始字节视图可查看存储字节；
  - **H03 范围浏览（普通数值与 Enum Dataset）**：
    - 一维数组分页：默认每页 1000 元素，可选 256 / 512 / 1000 / 2048 / 4096；首页 / 上一页 / 下一页 / 末页、指定起始索引跳转、当前范围与页码显示、复制当前页 TSV；完整保留 Int64/UInt64 精度与 NaN/±Inf/-0；
    - 二维矩阵局部窗口：默认 100 行 × 50 列，可调整行/列起始与行列窗口大小；边缘窗口按实际剩余行列截取并显示实际范围；上移/下移/左移/右移/回到起点；复制当前矩阵区域 TSV；默认单次最多读取 8192 个元素、1 MiB，可在设置中另行限制列数，超出上限时提示并停止读取；
    - 三维及以上通用二维切片：默认最后两个维度为横轴（列）/纵轴（行），其余维度固定索引为 0；任意选择两个不同维度作为横纵轴、交换轴、修改固定索引；读取缓冲按原始维度顺序解释并通过显示层映射/转置到行列方向，不修改 Dataset；非法轴/固定索引/边界与空维度均不会越界读取；
    - 范围输入只接受非负十进制整数，拒绝负数/溢出/非数字；输入在按 Enter 或点击“应用/跳转”后才读取，不在键入字符时访问 HDF5；当前页/窗口/切片状态随 Dataset 视图缓存，切换对象后返回可恢复；
  - **H04-1/H04-2 数值曲线（Rank 1/2/3+ 普通整数、Float32、Float64；Enum 暂不支持）**：
    - 表格、曲线（以及 Rank>=2 的热图）视图可切换；曲线视图使用 ImPlot 原生缩放（滚轮）、拖拽平移、坐标轴双击适配与右键菜单，显示当前坐标范围与鼠标坐标/最近绘制点；提供“重置缩放”按钮；
    - Rank=1 为单曲线；Rank=2 支持“按行绘制”（每行一条曲线，横坐标=列索引）和“按列绘制”（每列一条曲线，横坐标=行索引）；Rank>=3 复用切片轴/固定索引思路：选择横坐标轴、曲线序列轴、其余维度固定索引，支持单曲线与多曲线；默认只绘制 1 条曲线/行/列，可输入曲线起始索引与数量；
    - 曲线默认 **原始数据直接绘制（不强制降采样）**，横坐标始终为原始 Dataset 逻辑索引；支持完整轴范围与局部 `[start, start+count)` 范围（超过末尾按实际剩余元素截取并标明），曲线局部状态与 H03 表格分页/矩阵窗口状态互不影响；
    - 可选 **Min-Max Envelope** 降采样（默认关闭）：每条曲线按桶独立保留最小值/最大值及原始索引，按原始索引顺序输出，同索引极值只输出一次；NaN/±Inf 与全非有限值区间正确处理并作为断线缺口；多曲线共享**总** Min-Max 目标点数预算（默认 20,000，按曲线数分配，输出总点数不超过预算；不是每条曲线各用完整 20,000）；
    - 默认全局预算按统一约定配置（0 = 不限）：原始曲线点数上限默认不限（0）；Min-Max 总目标 20,000；最大曲线数量/总绘图点数上限默认不限；单块读取继续受资源预算（默认 8192 元素 / 1 MiB）约束，绘图预算与读取预算分离；超出任意已配置预算时明确提示，不静默截断；
    - 多曲线按选定矩形区域一次读取（分块扫描，不按曲线逐条读取 HDF5）；扫描采用分块读取并复用读取缓存；大于 2^53 的整数索引/数值显示 double 坐标精度边界提示，表格与原始读取仍保留完整整数精度；
    - 绘图数据由 Viewer 构建为统一 `PlotData/PlotSeries` 多曲线结构，Document 组装并按“路径 + 完整请求 + 设置签名”缓存，GUI 仅提交给 ImPlot；降采样结果独立于原始读取缓存，刷新 Dataset/Group、修改设置与关闭标签会正确失效并释放；
  - **H04-2 热图（Rank=2 矩阵与 Rank>=3 切片，普通整数/Float32/Float64；Enum 暂不支持）**：
    - 复用 H03 的矩阵窗口与高维切片轴/固定索引/行列范围控件；矩阵窗口可超出单次读取预算，Document 按分块读取并聚合到有界显示网格（默认最大 512×512，可在设置中调整或设为不限）；
    - 显示映射：降采样时每个显示格为覆盖源单元格的有限值均值，NaN/±Inf 使用专用颜色标记（NaN 灰、+Inf 洋红、-Inf 青；有限值与非有限值混合格混色并标明）；未降采样时 1:1 显示；始终保留原始行列索引映射；
    - 提供 Viridis/Plasma/Hot/Cool/Jet/RdBu 色标、色标尺（colorbar）、自动颜色范围（基于窗口内有限值最小/最大）以及手动颜色范围输入（拒绝非有限值或 min>=max）；
    - 鼠标悬停显示原始行/列索引、显示格索引、数值/特殊值标记，降采样时显示该显示格覆盖的源行列范围；ImPlot 原生缩放/平移可用；纹理按需生成，不每帧读取 HDF5 或重新降采样；
    - 热图数据使用独立有界缓存与统计，修改颜色范围/色标只重建纹理、不重新读取 HDF5；
  - **统一设置与资源预算（H04-2.0）**：
    - 独立设置窗口（“视图 → 设置…”）分三区：数据展示（默认分页大小、二维默认行列数、曲线局部默认点数、预览文本参数）、绘图设置（原始曲线上限、Min-Max 总目标点数、最大曲线数量、总绘图点数上限、绘图/热图缓存、热图最大显示行列数）、资源管理（单次读取元素/字节上限、视图列数上限、Vlen 预算、字符串/属性预览预算、各类缓存容量、自动预览/属性读取逐帧预算、JSON 格式化预算）；
    - 统一无限制约定：**0 = 不限**，设置界面为目标参数提供“不限”复选框；判断统一为 `limit == 0 || actual <= limit`；溢出与数据类型/空间/内存安全检查不因不限被绕过；
    - 配置以版本化 `key=value` 文本保存到平台用户配置目录（Linux `$XDG_CONFIG_HOME` 或 `~/.config/hdf5-browser/settings.conf`，Windows `%APPDATA%/HDF5Browser/settings.conf`，macOS `~/Library/Application Support/HDF5Browser/settings.conf`）；支持缺失文件默认值、缺失字段默认值、未知字段忽略、非法值回退默认并报告错误、保存后重新加载、恢复默认值；
    - 支持应用/取消/恢复默认值；应用设置后更新运行时预算并重新验证受影响的 Dataset 计划、清空受影响缓存；当前 Dataset 的行列窗口、矩阵/切片方向、曲线选择、热图轴/窗口/颜色状态等局部浏览状态不被全局设置覆盖；
  - 一维/二维字符串表格与单元素文本详情（沿用 H02 的有限读取范围）；
  - 标量字符串 / 长文本视图：自动换行、只读可选中文本模式、复制原文、原始字节十六进制视图；有效 JSON 可切换格式化显示（保留原始数字与转义词法，复制原文始终可用）；
  - 空数据状态：明确区分 Null Dataspace、零长度维度数组、空字符串；
  - 暂不支持内容读取的类型（非标准整数基础类型的 Enum、包含不支持成员的 Compound、嵌套 Array / Array 内 Compound 或其它不支持基础类型、Vlen 序列、Reference、Opaque、Bitfield、Time、Complex 等）展示递归结构描述、类型/空间/存储元数据与明确的非崩溃提示。
- Attribute：根 Group、普通 Group、Dataset 与命名类型的属性列表（窄面板显示名称和值预览，点击查看类型和形状）；Enum 属性按与 Dataset 统一的枚举名称+数值规则预览、详情展示与复制；Compound Attribute 支持 Scalar/Rank 1 的字段选择、多字段组合读取、表格/键值详情与 TSV/单元格复制（Rank 2+ 仅结构与 Shape），超出自动预览预算显示需显式读取、显式读取预算不足显示超出预算、成员不支持给出具体原因且不阻断其他受支持成员；Array Attribute 支持 Scalar/Rank 1 的预算内预览与显式读取、Array 摘要/详情/完整复制，Rank 2+ 仅结构与 Shape，自动预览预算（NeedsExplicit）与显式读取预算（OverBudget）及 Unsupported/Error 状态明确区分；变长属性默认不自动读取，点击属性详情后可显式请求读取；大属性在预算外不自动读取；属性列表提供“刷新属性”按钮，可只刷新该对象的属性元数据与属性值预览缓存及 Array/Compound 属性视图状态。
- 缓存与刷新：读取缓存按 Dataset 路径 + 完整 N 维 Selection 区分（Compound 另含记录范围、规范化字段集合与完整类型签名，Array 另含记录范围与完整类型签名，Attribute 另含属性名/字段集合与类型签名）并设置严格 LRU 条目/字节上限（命中会刷新最近使用顺序，失败按预算签名区分）；Dataset 视图状态（范围/绘图请求/视图模式/Compound 字段选择与顺序/记录范围/Array page_size 与 record_start）使用独立的有界 LRU 容器（64 项），不会到上限后整体清空；曲线/热图准备数据分别使用独立的有界 LRU（默认 24 项 / 16 MiB，可配置），不与原始读取缓存混用，缓存键包含影响结果的关键预算/设置签名；F5 刷新当前 Group 时仅清理该 Group 子树相关列表/预览/读取/绘图/属性/Compound 与 Array 属性视图/树节点缓存，刷新 Dataset 时仅失效该 Dataset 的读取、预览、Viewer/绘图、Compound/Array 视图与属性缓存并重新获取父 Group 列表元数据（不影响无关分支缓存）；刷新 Attribute 只失效该对象的属性状态、Compound/Array 属性视图状态、属性预览和属性读取缓存；关闭标签释放文件会话与全部缓存。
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
| Alt+↑ | 返回上级组并选中刚离开的对象 |
| 视图 → 设置… | 打开统一设置窗口（数据展示 / 绘图设置 / 资源管理），支持不限、应用、取消、恢复默认值 |
| F5 | 刷新当前 Group / Dataset / 命名类型：仅失效当前对象或 Group 子树相关缓存后重新读取，范围/曲线/热图局部状态恢复默认设置 |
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

测试覆盖 5,779 项断言：路径与字符串工具、UTF-8 / 填充规则、JSON 格式化、数值精度与特殊值、字节序、形状语义、空/Null 空间、全部样本文档的读取与链接/循环/安全策略、导航与历史语义、预览预算与缓存重试、属性全文读取策略、内容计划与预算规则、H03 一维分页/二维窗口/高维切片模型与边界、轴交换后的显示索引映射、读取缓存严格 LRU 命中更新与淘汰顺序、Dataset 视图状态 64 项 LRU 保留行为、H04 曲线计划/原始绘图/局部范围/Min-Max 桶极值与顺序/窄峰/NaN/Inf/全非有限值/整数精度提示/分块读取与绘图缓存预算/刷新失效与句柄释放、H04-2 设置默认值/0=不限/配置保存加载版本与非法回退/设置应用后局部状态保留与缓存失效、Rank 2 按行按列多曲线/多曲线共享 Min-Max 预算/Rank 3+ 轴与固定索引、热图规划/分块降采样/特殊值/采样映射/颜色范围/缓存与句柄释放、H04-3 Enum 基础整数识别（Int8/16/32/64、UInt8/16/32/64）、LE/BE 读取与成员原始值解码、未定义枚举值原样保留、有符号负数/大 UInt64 精确映射、连续/非连续/非递增成员顺序、标量/分页/矩阵窗口/3D/4D 切片/预览与复制语义、Group/Dataset/Named Datatype 的 Enum Attribute 预览/显式读取/预算拒绝、非标准整数基础 Enum 元数据保留与内容拒绝、Enum 曲线/多曲线/热图入口与模式切换拦截、H04-4 Compound 成员支持性分析与具体不支持原因（嵌套 Compound/Vlen/可变长字符串/Reference/Opaque/Bitfield/非标准数值与非标准 Enum；原 Array 成员在 H04-5 中转为支持并验证）、完整结构保留、checked 布局/临时+结果字节预算与溢出保护、Scalar/Rank1 读取与记录范围、Rank2+ 仅元数据与拒绝展平、偏移/填充/定义顺序≠偏移顺序/BE+LE 数值与 Enum/未定义负值与大 UInt64 保留、固定字符串 NullTerm/NullPad/SpacePad 与 ASCII/UTF-8 解码、不支持成员不阻断其他字段、字段集合校验/重复/未知/空选择、规范化缓存键同集合不同顺序复用与字段集合隔离、类型签名变化、TSV 转义与单单元格/整页复制格式、Scalar/Rank1/Rank2 Compound Dataset 与 Group/Dataset/Named Datatype Attribute 预览/读取/预算 NeedsExplicit 与 OverBudget 区分、损坏 gzip Chunk 的 HDF5 读取失败及随后重试、缓存刷新/关闭句柄释放、Compound 禁用曲线/热图/普通范围路径、H04-5/H04-6 Array 布局校验与溢出/尺寸不一致保护、Array 基础类型支持性分析与具体原因（嵌套 Array/Compound/Vlen/可变长字符串/Reference/Opaque/Bitfield/Time/Complex/非标准数值与非标准基础 Enum）、独立 Array Scalar/Rank1 读取与 C 顺序索引映射、LE/BE 与 UInt64 精度、Enum 未定义值、固定字符串 NullTerm/NullPad/SpacePad 与 ASCII/UTF-8、Rank2+ 仅元数据、Array Attribute 自动预览/显式预算（NeedsExplicit/OverBudget/Unsupported/Error）、Array 格式化摘要/详情/完整复制与 TSV 转义/大数组有界预览、Compound Array 成员单次 Memory Compound 读取与布局/偏移/填充/字段顺序/分页/多基础类型（Int/Float/Enum/String）、Array 缓存键类型签名/记录范围/预算失败隔离、Array/Compound-Array 禁用普通分页/曲线/热图路径、comprehensive.h5 综合类型组合、多文件标签缓存隔离、失败重试与句柄释放，以及普通整数/浮点/字符串回归、只读快照核对。

生成可复用测试样本（需要 Python 3、h5py、numpy；另需 C 编译器生成特殊的固定字符串/链接/外部存储、Enum、Compound、Array 与综合样本，脚本为 `scripts/gen_special_samples.c`、`scripts/gen_enum_samples.c`、`scripts/gen_compound_samples.c`、`scripts/gen_array_samples.c`、`scripts/gen_comprehensive_samples.c`）：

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
| `tests/samples/containers.h5` | 基础 Enum 标量/数组、Compound（含嵌套）、`H5T_ARRAY` 命名类型与数据集、Vlen 序列、Reference、Complex、虚拟数据集、多种 Attribute |
| `tests/samples/ranges.h5` | H03 分页样本（有符号/无符号 64 位、Float64 特殊值、单元素、恰好一页）、分块压缩二维矩阵（300×200 Float32、150×120 Float64）、3/4/5 维切片、长度 1 退化维度与空高维数组 |
| `tests/samples/plots.h5` | H04-1 曲线样本：10,000 点 Float32、常值、人工窄峰/突变、NaN/±Inf、全非有限值、2^53 边界 Int64/UInt64、单点、分块 gzip 20,000 点 Float64、空数组 |
| `tests/samples/h04_2.h5` | H04-2 多曲线/热图样本：3×4 NaN/±Inf 矩阵、4×1000 分块 gzip 多行尖峰矩阵 |
| `tests/samples/enums.h5` | H04-3 Enum 样本：Int8/16/32/64 与 UInt8/16/32/64、LE/BE 基础整数、正/负/零/边界、连续/非连续/非递增/负值与未定义成员、大 UInt64（含 2^64-1）、标量/2501 元素分页/8×10 矩阵/3D/4D、Group；Dataset；Named Datatype 上的标量与数组 Attribute、超预算数组 Attribute、非标准宽度/精度/位偏移 Enum Dataset 与 Attribute |
| `tests/samples/compounds.h5` | H04-4 Compound 样本（C API 生成）：单一整数/浮点、整数+浮点混合、全整数宽度/符号与 Float32/64 特殊值、数值+Enum+固定字符串（NullTerm/NullPad/SpacePad、ASCII/UTF-8、制表符/换行/引号/反斜杠/中文）、填充与非连续偏移、定义顺序≠偏移顺序、LE/BE 数值与 Enum、大 UInt64/负数/未定义 Enum、Scalar/Rank1/Rank2 Dataset（含 2501 条分页记录与 64 成员；`accel` 为 Array(Float32,[3]) 成员）、根 Group/普通 Group/Dataset/Named Datatype 上的 Scalar/Rank1/Rank2 Compound Attribute、嵌套 Compound/Vlen/可变长字符串/Reference/Opaque/Bitfield/非标准数值与非标准 Enum 混合的不支持成员样本 |
| `tests/samples/arrays.h5` | H04-5 Array 样本（C API 生成）：独立 Array Dataset（Scalar/Rank1/Rank2，内部维度 `[3]` / `[2,3]` / `[3,5,13]`、2501 条分页）、LE/BE、Int/Float/UInt64 精度、Enum 未定义值与负值、固定字符串 NullTerm/NullPad/SpacePad 与 ASCII/UTF-8 特殊字符、不支持 Array 基础类型（嵌套 Array/Compound/Vlen/可变长字符串/Reference/Opaque/Bitfield/Complex/非标准整数与非标准 Enum）、根 Group/普通 Group/Dataset/Named Datatype 上的 Scalar/Rank1/Rank2 Array Attribute、大/超预算 Array Attribute 与同名属性缓存隔离 |
| `tests/samples/comprehensive.h5` | H04-6 综合样本（C API 生成）：Compound 含 Int32/Float64/Enum/FixedString/Array(Float32,[3])/UInt64，带填充偏移、非连续布局、定义顺序≠偏移顺序与 LE/BE、多维 Array 顺序 `[2,3]`、Enum 未定义值、固定字符串特殊字符、1005 条分页记录、Compound 内 Array(Enum)/Array(FixedString)/Array(UInt16) 变体、Scalar/Rank1/Rank2 Compound Attribute、Group 属性、独立 Array Dataset/Attribute 组合 |
| `tests/samples/special.h5` | NULLTERM/NULLPAD/SPACEPAD、UTF-8/ASCII 标记不一致、非法 UTF-8、内嵌 NUL、变长字符串、外部存储、硬链接/软链接/悬空/循环链接、Group 循环、Opaque、Bitfield |
| `tests/samples/vds_source.h5` | 虚拟数据集源文件 |

## 目录结构

```text
hdf5-browser/
├── xmake.lua                 # Core 静态库 + GUI 可执行文件 + 测试目标
├── src/
│   ├── core/                 # 独立 HDF5 访问层（RAII、类型/空间/链接、受控解析与读取）
│   ├── document/             # 文件会话、导航/历史/选择、树状态、读取与预览缓存
│   ├── viewer/               # 不依赖 GUI 的类型格式化、字符串解码、JSON、统一设置结构、范围/曲线/热图/Compound/Array 数据模型与降采样
│   │   ├── browser/              # ImGui 界面：标签、工具栏、导航树、Group 列表、表格/曲线/热图/Compound/Array 视图、设置窗口、预览、属性
│   ├── app/                  # 主程序窗口、应用状态与调度
│   └── platform/             # 路径编码转换、原生文件对话框
├── tests/                    # test_core.cpp 与小型验证样本
├── scripts/                  # 样本生成脚本（gen_samples.py / gen_special_samples.c / gen_enum_samples.c / gen_compound_samples.c / gen_array_samples.c / gen_comprehensive_samples.c）
├── third_party/implot/       # ImPlot 0.16（MIT，H04-1 曲线视图绘图库）
├── resources/                # 预留资源目录（当前字体使用系统字体，不随仓库分发）
└── docs/dev/                 # 总体设计、阶段任务书与阶段总结
```

## H04-6 数据类型与 Dataspace 支持矩阵

### HDF5 基底版本与关键 API

- 构建与验证基底：HDF5 **2.3.1**（系统库 `pkg-config --modversion hdf5` = 2.3.1；以当前仓库构建配置为准），C++20 / xmake、官方 HDF5 C API RAII；不建立旧版本条件编译矩阵，仅对 `H5T_COMPLEX` 等 2.x 枚举保留现有版本保护。
- 本阶段使用并验证的关键 HDF5 API：`H5Tget_super`、`H5Tget_array_ndims`、`H5Tget_array_dims2`、`H5Tarray_create2`、`H5Tget_native_type`、`H5Tcopy`、`H5Tcreate`/`H5Tinsert`、`H5Dread`/`H5Aread`、`H5Screate_simple`/`H5Screate`/`H5Sselect_hyperslab`、Enum/固定字符串/Compound/Array 类型查询与转换 API。已验证范围：Linux x86_64 Release 构建、自动测试与 Xvfb 软件 OpenGL 界面冒烟；Windows/MSVC 尚未实测。

### Datatype 支持矩阵（元数据描述 / 内容读取 / 默认展示 / 复制）

| Datatype | 元数据描述 | 内容读取 | 默认展示 | 复制 | 说明 |
|---|---|---|---|---|---|
| Integer（标准 8/16/32/64） | 完整 | 支持 | 标量/分页/矩阵/切片/曲线/热图 | 支持（完整精度/TSV） | 含 LE/BE、UInt64 精度 |
| Float（Float32/64） | 完整 | 支持 | 标量/分页/矩阵/切片/曲线/热图 | 支持（完整往返精度/TSV） | 含 NaN/±Inf/-0；非 IEEE/非标准精度不支持 |
| String（固定长度） | 完整 | 支持 | 文本/字符串表格/摘要详情 | 支持（逻辑文本/TSV、原始字节视图） | 保留 NullTerm/NullPad/SpacePad、ASCII/UTF-8 及诊断 |
| String（可变长度） | 完整 | Dataset 支持、Attribute 显式读取 | 文本/字符串表格 | 支持 | 受 Vlen 内存预算；Compound 内可变长字符串不支持 |
| Enum | 完整（含成员原始值） | 支持标准整数基础 | 标量/分页/矩阵/切片/Compound/Array 元素/Attribute；不进入曲线/热图 | 支持（名称 + 精确底层值） | 保留未定义值、负数、大 UInt64；非标准基础 Enum 仅元数据 |
| Compound | 完整（成员名/文件偏移/嵌套结构/填充） | 支持 Scalar/Rank1 顶层常见成员一次 Memory Compound 读取 | 独立 Compound Viewer（字段选择/记录表/详情/预览） | 支持字段/记录/页 TSV 与单元格完整复制 | 支持 Integer/Float/Enum/FixedString/Array；嵌套 Compound/不支持成员保留结构并阻断该项 |
| Array | 完整（`super` 基础类型 + `array_dims` + 布局校验） | 支持标准 Integer/Float/Enum/FixedString 基础；独立 Scalar/Rank1 Dataset/Attribute；Compound 内 Array 成员 | 独立 Array Viewer（Scalar 详情 / Rank1 分页表+详情 / Rank2+ 仅元数据）；Compound 单元格摘要+详情 | 支持完整数组（非截断摘要）与 TSV 单字段转义 | 不支持嵌套 Array、Array 内 Compound/Vlen/可变长字符串/Reference/Opaque/Bitfield/Time/Complex、非标准数值/Enum 基础 |
| Vlen | 完整（元素类型/变长标记） | 不承诺通用内容读取；Compound 成员不支持 | 结构/元数据提示 | 不适用 | 可变长字符串单独有上述有限支持 |
| Reference | 完整 | 不支持（不解析/不跳转） | 结构/元数据提示 | 不适用 | 保留结构描述 |
| Bitfield | 完整（精度/偏移/字节序） | 不支持 | 结构/元数据提示 | 不适用 | 保留结构描述 |
| Opaque | 完整（大小/标签） | 不支持 | 结构/元数据提示 | 不适用 | 不实现通用字节 Viewer |
| Time | 完整（类别/大小） | 不支持 | 结构/元数据提示 | 不适用 | 不实现专用 Viewer |
| Complex | 完整（类别/大小） | 不支持 | 结构/元数据提示 | 不适用 | 不实现专用 Viewer |

说明：普通变长字符串支持不等于 Compound 内变长字符串支持；Compound 常见成员读取不表示任意递归组合；Array 常见基础类型读取不表示嵌套 Array 或 Array 内 Compound；表格/详情/预览与复制规则在 Dataset、Attribute、Compound 与 Array 路径保持同一类型语义。

### Dataspace 与视图支持矩阵

| 对象 / Datatype | Scalar | Rank 1 | Rank 2+ |
|---|---|---|---|
| 普通数值 Dataset | 标量详情；曲线单点/单值可作为曲线数据读取 | 分页表格（可切换曲线） | 矩阵窗口/高维切片表格、曲线、热图 |
| 字符串 Dataset | 文本/JSON 详情 | 字符串表格（有限范围，沿用 H02） | 仅元数据与提示 |
| Enum Dataset | 标量详情 | 分页表格（无曲线/热图） | 矩阵窗口/高维切片表格（无曲线/热图） |
| Compound Dataset | 单记录详情（所选字段） | 记录表格分页 + 记录详情 | 仅完整类型结构与 Shape |
| Array Dataset | 单个完整 Array 详情（1 个外部元素） | Array 元素分页表 + 选中元素详情 | 仅完整类型结构与 Shape，不展平 |
| Enum / 普通 / Array Attribute | 预算内读取、详情/复制 | Attribute 整体读取，预算内表格/详情 | 仅完整类型结构与 Shape |
| Compound Attribute | 单记录详情（所选字段） | 单次整体读取的记录表/详情，受预览/显式预算约束 | 仅完整类型结构与 Shape |
| Array Attribute | 标量 Array 详情（显式预算） | 单次整体读取的 Array 元素表/详情，区分 NeedsExplicit/OverBudget | 仅完整类型结构与 Shape |

Array 与 Compound-Array 明确不进入普通数值分页表格、曲线、多曲线或热图路径；Rank 2+ 外部 Dataspace 不会被静默展平为一维或普通二维。

## 当前限制（H01–H04 范围）

- 仅支持只读访问；不提供编辑、创建、删除对象或修复原文件；不提供 Enum、Compound 或 Array 写入/编辑能力。
- H03 范围浏览支持标准有符号/无符号整数、Float32/Float64，以及基础类型为标准 Int8/16/32/64 或 UInt8/16/32/64 的 Enum Dataset 与 Attribute；Enum 读取字节数预算按基础整数宽度计算，显示名称与底层整数值。基础整数非标准宽度/精度、存在位偏移或无法判断符号/字节序的 Enum 仅展示结构/元数据，不读取内容。H04 曲线和 H04-2 热图仅支持标准有符号/无符号整数与 Float32/Float64 Dataset（热图要求 Rank>=2），Enum 因属离散类别数据而暂不支持曲线/多曲线/热图，Compound 与 Array 因属结构化/数组数据类型也不支持曲线/热图/普通数值分页。字符串/Enum/Compound/Array 读取范围之外的类型（嵌套 Compound、嵌套 Array、Array 内 Compound、Vlen 序列、Reference、Opaque、Bitfield、Time、Complex 等）仍仅展示结构/元数据，不解析内容；字符串一维/二维表格仍沿用 H02 的有限读取范围（不支持分页/任意窗口）。
- H04-4/H04-5 Compound 与 Array：Compound 读取 Scalar 与 Rank 1 的顶层受支持成员（标准整数/浮点/Enum/固定长度 ASCII 或 UTF-8 字符串及第一版 Array 成员）；嵌套 Compound、嵌套 Array、Array 内 Compound/Vlen/可变长字符串/Reference/Opaque/Bitfield/Time/Complex、非标准宽度/精度/偏移/字节序基础数值或 Enum 不读取但完整保留类型结构并显示原因。独立 Array 支持标准整数/浮点/Enum/固定字符串基础；Rank 2+ Dataset/Attribute 仅展示结构与 Shape；当前不支持 Compound 嵌套递归读取、复合记录查询语言、Array 旧式数据编辑、局部 Hyperslab 读取 Array 内部元素、曲线/热图、编辑/写入，Compound 读取为整条所选字段组合（无单字段独立读取主路径）。
- Compound/Array 读取预算按应用程序可计算的临时 Memory Compound/Array 记录缓冲 + 分发后的字段 `DataBuffer` 分配规模（固定字符串数组计入每槽位原始字节与结果字符串开销）计算，同时约束外部记录数与内部 Array 基础元素数，并受记录数/元素数与字节预算限制；HDF5 库内部因 Chunk/压缩/类型转换产生的临时内存或物理 I/O 不在此精确限制范围内。HDF5 读取/转换错误与内存分配失败会明确返回错误且不留下部分结果；不保证对损坏文件或第三方过滤器做修复。Array 预览/表格摘要限制为 Viewer 内部常量（非全局设置），较大数组不会在每帧预生成完整字符串；完整内容仅在明确复制/详情请求时生成。
- Compound/Array 表格与 TSV 复制使用统一规则：Array 在 Compound 表格中始终占一个 TSV 字段；完整复制数组内容而非摘要；数组/字符串文本中的制表符、换行、回车、NUL、双引号与反斜杠统一以双引号包裹并转义为 `\t` `\n` `\r` `\0` `\"` `\\`，不破坏 TSV 列结构且不修改底层值；不提供自定义 TSV 方言或 CSV 导出。字段显示顺序调整只改变界面列顺序/复制列顺序与读取选择顺序展示，不修改 HDF5 文件成员定义顺序；关闭/刷新行为与现有缓存一致。
- 统一设置默认值：一维分页 1000、矩阵默认 100×50；单次读取元素默认 8192、字节默认 1 MiB；二维视图列数上限默认 0（不限）；原始曲线点数上限默认 0（不限）；Min-Max 总目标点数默认 20,000；最大曲线数量/总绘图点数上限默认 0（不限）；热图显示网格默认最大 512×512；读取缓存默认 128 项 / 24 MiB，绘图/热图缓存默认各 24 项 / 16 MiB，自动预览预算保留有限默认值。配置项均可在设置窗口调整，0 统一表示不限。
- 分页、矩阵窗口、高维切片、曲线与热图只影响读取范围、绘图/纹理副本与显示映射，不修改原 Dataset；不支持步长抽取/间隔采样、自动推断物理轴含义；曲线不自动推断时间/采样频率/物理单位，不提供跨 Dataset 曲线叠加、图像导出或绘图样式编辑器。
- 曲线绘图通过 ImPlot 使用 double 坐标：Float32/Float64 值可精确提升/保留，但绝对值或索引超过 2^53 的整数在绘图坐标中可能损失低位精度；界面会明确显示精度边界提示，表格与原始读取仍保留完整整数精度。
- 按统一策略，原始曲线点数上限默认不限（0），Min-Max 总目标点数默认 20,000（多曲线共享总预算）；若用户显式把原始上限设为不限并绘制超大数据集，曲线数据内存与绘制点数为 O(数据范围点数的约 25 字节/点)，可能产生显著内存/界面耗时，建议使用 Min-Max、局部范围或降低曲线数量；超出已配置上限时不静默截断。Min-Max 是保峰降采样，不保证在所有像素位置与原始曲线完全等价；未实现 LTTB 等其他算法。
- 热图降采样时每个显示格使用有限值均值（非保峰），NaN/±Inf 单独/混合标记；显示网格超过默认 512×512 或超过 GPU 最大纹理尺寸时需调整设置，否则明确提示；不提供自定义色标/调色板编辑、导出或每像素精确保峰降采样。热图/曲线数据准备仍为同步操作（无后台异步读取/取消框架），超大范围或重压缩 Chunk 可能造成短暂停顿，已通过分块读取、显示网格上限、Min-Max 与有界缓存控制资源。
- 曲线全量扫描/局部范围读取仍为同步操作；当前工程内样本规模（最大 10,000,000 点）下未发现不可用阻塞，但超大/慢速存储或重压缩 Chunk 扫描可能造成短暂界面停顿，未引入后台异步 I/O 或取消机制。
- 范围/轴/曲线选择/热图颜色等局部状态保存在当前会话的 Dataset 视图缓存中；切换对象后返回可恢复，F5 刷新 Dataset 会失效该视图并恢复默认设置；全局设置不会覆盖当前 Dataset 的局部浏览状态。设置保存于用户配置目录（不写仓库/系统硬编码目录），不支持多用户配置迁移。
- 读取为同步操作（本阶段未引入后台 I/O 线程或取消机制）；同步读取期间界面不重绘，因此“正在读取”状态不会持续显示为一个独立画面，读取成功 / 范围无效 / 超出预算 / HDF5 读取失败 / 类型不支持 / 空数据均有明确区分。慢速文件或复杂过滤器仍可能造成短暂阻塞。
- 对分块/压缩 Dataset 的局部读取可能触发一个或多个完整 Chunk 的解压（HDF5 行为），不保证磁盘 I/O 严格与返回元素数成正比；本阶段未引入预取或异步任务。
- 非标准精度/非 IEEE 标准浮点、保留字符串字符集、非标准整数宽度/精度/位偏移的 Enum 等类型不会回退为 double 或静默截断，只会标注为暂不支持。Enum 未定义值的底层整数读取经 HDF5 原生基础整数转换路径验证并保留原值（测试覆盖 Little/Big Endian、有符号与 UInt64 边界）；界面仅在名称匹配失败时显示 `未定义 (value)`，不会改写底层数据。非标准基础整数 Enum 即使成员原始值存在也不会进行不可靠的数值解释，仅保留类型结构描述。
- 可变长度属性因 `H5Aread` 无法设置局部选择或自定义内存分配器，默认不自动读取；在属性详情中显式点击“读取内容”后才读取（存在无法预先严格限制库内部分配的风险，界面已提示）。Dataset 的变长字符串读取通过自定义分配器限制在 1 MiB（预览 64 KiB）内。
- 与 HDF5 文件锁/外部变化相关的自动监控不提供；F5 按上述范围刷新当前对象/Group 子树/属性缓存，或关闭后重新打开。
- 字体使用主机系统中文字体（优先 Noto Sans CJK）；若系统没有可用中文字体，界面中文可能显示为方框。仓库不包含字体文件。
- 仅在 Linux x86_64（Xvfb 软件 OpenGL 环境）验证了构建、运行与交互（含 H04-1/H04-2 曲线缩放/平移/局部范围/多曲线/Min-Max、热图/颜色范围/悬停/大样本、设置窗口界面验证、H04-3 Enum 标量/一维表格/二维矩阵/命名类型属性预览与曲线热图入口隐藏的界面冒烟，H04-4 Compound Scalar/Rank1 记录表格/详情、字段选择/排序/全不选空选择/不支持成员不可选与原因、Rank2 仅元数据、Compound Attribute 预览/详情/空选择、复制按钮与曲线/热图入口隐藏的界面检查，以及 H04-5/H04-6 Array Scalar 详情、Rank1 Array 分页表/选中记录详情/复制按钮、Rank2 仅元数据、不支持 Array 状态、3D Array 有限切片摘要、Array Attribute 自动预览 NeedsExplicit/显式读取/OverBudget 状态、Compound Array 字段摘要与记录详情、Compound 多基础类型 Array 变体与曲线/热图入口隐藏的界面检查）；性能数字受此软件 OpenGL 环境限制，不代表真实 GPU 表现。Windows 平台代码（包括 H03-0 命令行参数与路径编码策略修复）已编写，但 **H04-0 要求的 Windows 实机构建、路径编码与打开流程验收，以及 H04-2/H04-3/H04-4/H04-5/H04-6 Windows 实机回归尚未完成**（当前环境无 Windows/MSVC/Wine 运行时）。

## 许可证与第三方组件

项目采用 MIT 许可证（见 `LICENSE`）。第三方组件与许可证记录见 `THIRD_PARTY.md`。
