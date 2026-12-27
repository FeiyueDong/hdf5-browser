# 第三方组件与许可

本项目自身代码采用 MIT 许可证（见仓库根目录 `LICENSE`）。以下第三方组件保留各自许可证；本项目不修改其许可条款。

| 组件 | 版本（本仓库配置/已验证） | 用途 | 获取方式 | 许可证 |
|---|---|---|---|---|
| HDF5 C Library | 2.3.1（系统安装，xmake 系统包） | HDF5 文件读取 | 系统开发包 | HDF5 License（BSD-3-Clause 风格）https://www.hdfgroup.org/licenses/ |
| Dear ImGui | 1.91.9 | GUI 控件与绘图后端接口 | xmake 包 `imgui 1.91.9`（configs: glfw, opengl3） | MIT https://github.com/ocornut/imgui/blob/master/LICENSE.txt |
| GLFW | 3.4 | 窗口、OpenGL 上下文、事件与拖放 | xmake 依赖包（由 imgui 的 glfw 配置引入） | zlib/libpng https://www.glfw.org/license |
| ImPlot | 0.16（`third_party/implot`，已复制源码） | H04-1 一维数值曲线绘制与交互（缩放/平移/坐标轴） | 随仓库提供（取自参考工具仓库；原始项目 MIT） | MIT（见 `third_party/implot/LICENSE.txt`） |
| nativefiledialog-extended (nfd) | 1.4.1 | 原生文件选择对话框 | xmake 本地包定义 `xmake/packages/n/nfd.lua`（GitHub tag v1.4.1） | zlib https://github.com/btzy/nativefiledialog-extended/blob/main/LICENSE |
| Noto Sans CJK（运行时可选） | 主机已安装版本（Linux 环境为 NotoSansCJK-Regular.ttc） | 中文字体显示 | 运行时从系统字体目录查找，**不随仓库分发** | SIL Open Font License 1.1 |

## 运行与构建环境说明

- Linux 构建时 `nfd` 使用 GTK3 静态后端，需要系统 GTK3 开发库（`gtk-3`、`gobject-2.0`、`glib-2.0`、`gdk-3`、`pango-1.0`、`cairo`、`gdk_pixbuf-2.0`）。
- 构建配置中的依赖版本固定在 `xmake.lua` 与本地 `xmake/packages/n/nfd.lua` 中；若使用系统包，实际版本以构建时检测结果为准。
- 本项目不自动加载 HDF5 动态插件（过滤器和 VOL/VFD 插件），以降低打开不可信文件时的风险。
- 样本数据生成辅助脚本使用 Python 3、h5py、numpy 和 C 编译器（仅用于开发与测试，不作为桌面程序运行依赖）；生成的样本均为合成数据，不含真实工程/保密数据。
