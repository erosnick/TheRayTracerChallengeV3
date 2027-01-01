# SceneEditor 开发记录

按北京时间记录。折叠区保留原稿，正文记录实际实现。截图仅保留问题描述。

- [首版需求与选型](#design) · [首版实施](#implementation) · [拾取原理](#picking) · [相机排查与修复](#camera) · [后续记录格式](#logging)
- 代码基线为 `980b900`（编辑器）、`b84e87b`（拾取注释）。第 10 步的相机补丁已应用到工作区，归档时尚未提交。

<a id="design"></a>

## 2026-12-24 · 需求与选型

### 01 · 17:43 · 确定编辑范围

<details>
<summary>提示词原文</summary>

~~~text
我想制作一个功能比较简单的编辑器，能够实现以下功能：
1.使用Modern OpenGL作为渲染API(可以使用GLAD，GLFW和GLM库)。
2.使用ImGUI作为界面交互，先通过界面按钮实现球体/平面的添加。
3.添加到场景中的物体位于世界原点，然后能够通过鼠标点击选中，选中会有高亮状态。
4.实现gizmo功能，包括平移，旋转和缩放(可以使用[*imguizmo*](https://www.google.com/search?newwindow=1\&hl=zh-CN\&sca_esv=6dd8608d58f62d59\&biw=2552\&bih=1316\&sxsrf=AKL5yDi_FEDoDzB9lv3CgDTulQTce1TYAg:1798105342113\&q=imguizmo\&spell=1\&sa=X\&ved=2ahUKEwi3pb2x4OuYAxXCbfUHHXpJJQ8QkeECKAB6BAgzEAE)  )。

先进行前期分析，逐步落实实现细节和步骤，如有疑问进行询问，待我确认之后才开始动工。
~~~

</details>

首版聚焦球体、平面、鼠标选取和变换。先分析，等用户确认后开发。

### 02 · 17:44 · 增加 YAML 保存与加载

<details>
<summary>提示词原文</summary>

~~~text
我想制作一个功能比较简单的编辑器，能够实现以下功能：\
1.使用Modern OpenGL作为渲染API(可以使用GLAD，GLFW和GLM库)。\
2.使用ImGUI作为界面交互，先通过界面按钮实现球体/平面的添加。\
3.添加到场景中的物体位于世界原点，然后能够通过鼠标点击选中，选中会有高亮状态。\
4.实现gizmo功能，包括平移，旋转和缩放(可以使用[*imguizmo*](https://www.google.com/search?newwindow=1\&hl=zh-CN\&sca_esv=6dd8608d58f62d59\&biw=2552\&bih=1316\&sxsrf=AKL5yDi_FEDoDzB9lv3CgDTulQTce1TYAg:1798105342113\&q=imguizmo\&spell=1\&sa=X\&ved=2ahUKEwi3pb2x4OuYAxXCbfUHHXpJJQ8QkeECKAB6BAgzEAE)  )。
5.制作好的场景能保存为yaml文件，同时编辑器本身也要能加载yaml场景。

先进行前期分析，逐步落实实现细节和步骤，如有疑问进行询问，待我确认之后才开始动工。
~~~

</details>

**前期分析**

- 编辑器需要交互帧率。OpenGL 负责实时预览，章节光追器负责离线渲染，二者通过 YAML 交换场景。
- 球体和平面有解析求交公式。CPU 在局部空间拾取即可，无需从 GPU 回读物体 ID。
- 多个物体从原点创建，可能完全重合。自动选中新对象，保留对象列表作为另一种选取入口。
- 光追平面无限延伸。编辑器使用有限网格显示和拾取，保留同一套变换。
- 初稿建议将欧拉角按度写入专用 YAML。第 06 步改用章节兼容的变换列表和弧度。

<details>
<summary>展开原始前期分析、方案草图、十步计划与八项确认问题（初稿）</summary>

~~~markdown
## 前期结论

建议把编辑器作为现有仓库中的独立项目，例如：

`E:\Development\Books\Ray Tracing Series\TheRayTracerChallenge\TheRayTracerChallengeV3.git\SceneEditor`

这样可以保持 Chapter 1–8 的光线追踪代码稳定。当前只做了只读检查，没有修改文件。

首版范围如下：

- Windows x64
- OpenGL 4.5 Core Profile
- GLFW 创建窗口和输入
- GLAD 加载 OpenGL
- GLM 处理矩阵和相机
- Dear ImGui 提供界面
- ImGuizmo 提供变换工具
- yaml-cpp 保存和加载场景
- 只支持球体和平面
- 暂不加入光线追踪渲染

## 建议架构

### 场景数据

```text
Scene
 ├── Camera
 ├── objects
 └── selectedObjectId

SceneObject
 ├── id
 ├── type
 ├── transform
 ├── color
 └── geometryData
```

对象类型使用枚举：

```text
Sphere
Plane
```

变换包含：

```text
position
rotation
scale
```

建议内部保存欧拉角，YAML 中也使用角度值，便于阅读和修改。

### OpenGL 渲染

使用一个离屏 framebuffer 渲染编辑器视口：

```text
Scene objects
      ↓
OpenGL framebuffer
      ↓
ImGui::Image
      ↓
ImGuizmo overlay
```

渲染内容包括：

- 球体 UV 网格
- 有限尺寸的平面网格
- 深度测试
- 基础光照
- 选中对象颜色高亮
- 可选的网格和坐标轴

平面在光线追踪中是无限平面，但 OpenGL 编辑器需要使用有限网格显示。建议默认显示 `20 × 20` 的 XZ 平面，局部法线为 `+Y`。

### 添加对象

界面提供两个按钮：

```text
Add Sphere
Add Plane
```

新对象的初始状态：

```text
position = (0, 0, 0)
rotation = (0, 0, 0)
scale    = (1, 1, 1)
```

添加后自动选中新对象。

### 鼠标选取

鼠标点击视口后：

1. 将屏幕坐标转换为世界空间射线。
2. 对球体进行射线求交。
3. 对有限平面进行射线求交。
4. 选择最近的命中对象。
5. 更新选中状态并改变显示颜色。

由于新对象都位于原点，初始对象可能重叠。建议规则是：

- 新添加对象自动选中
- 点击时选择最近对象
- 命中距离相同时选择 ID 较新的对象

### Gizmo

ImGuizmo 绑定到当前选中对象：

- Translate
- Rotate
- Scale

建议首版使用局部坐标模式，并提供局部坐标和世界坐标切换按钮。Gizmo 修改矩阵后，将结果回写到对象的 `position`、`rotation` 和 `scale`。

### ImGui 布局

```text
┌──────────────────────────────────────┐
│ Toolbar  Add Sphere  Add Plane  Save │
├─────────────┬────────────────────────┤
│ Scene Tree  │                        │
│             │      3D Viewport       │
│             │                        │
├─────────────┤                        │
│ Inspector   │                        │
└─────────────┴────────────────────────┘
```

Inspector 显示当前对象的：

- 类型
- 位置
- 旋转
- 缩放
- 颜色
- 球体半径或平面尺寸

### YAML 格式

建议使用带版本号的编辑器专用格式：

```yaml
version: 1

camera:
  position: [0.0, 3.0, 8.0]
  target: [0.0, 0.0, 0.0]

objects:
  - id: sphere_1
    type: sphere
    transform:
      position: [0.0, 0.0, 0.0]
      rotation: [0.0, 0.0, 0.0]
      scale: [1.0, 1.0, 1.0]
    radius: 1.0
    color: [0.8, 0.2, 0.2]

  - id: plane_1
    type: plane
    transform:
      position: [0.0, -1.0, 0.0]
      rotation: [0.0, 0.0, 0.0]
      scale: [1.0, 1.0, 1.0]
    size: [20.0, 20.0]
    color: [0.6, 0.6, 0.6]
```

加载器需要：

- 检查 `version`
- 检查对象类型
- 为缺少字段提供默认值
- 报告 YAML 解析错误
- 加载失败时保留当前场景

后续可以增加从编辑器场景转换为现有 `World`、`Sphere`、`Plane` 的功能。

## 实施阶段

1. 确定项目位置和依赖管理方式。
2. 创建窗口、OpenGL 上下文和基础 shader。
3. 接入 ImGui。
4. 接入 ImGuizmo。
5. 建立场景对象和球体、平面网格。
6. 实现添加按钮和视口渲染。
7. 实现鼠标拾取和选中高亮。
8. 实现平移、旋转、缩放。
9. 实现 YAML 保存和加载。
10. 添加最小验证场景和构建运行说明。

## 需要你确认

请确认以下选择：

1. 是否在现有仓库中创建独立的 `SceneEditor` 项目。
2. 构建方式使用哪一种
   - 现有 Visual Studio `slnx` 项目
   - 独立 CMake 项目
   - CMake 生成 Visual Studio 工程
3. 依赖采用哪种方式
   - vcpkg
   - Git 子模块
   - 手动放置第三方源码
4. 首版是否先独立于现有光线追踪 `World`、`Sphere`、`Plane` 类型。
5. 平面是否使用有限 `20 × 20` 网格显示。
6. 是否需要首版加入相机轨道旋转、平移和缩放。
7. 对重叠对象是否采用“自动选中新对象，点击时选择最近对象”的规则。
8. 保存和加载是否使用文件路径输入，还是需要 Windows 文件选择对话框。

确认后我再开始创建工程和代码。
~~~

</details>

### 03 · 17:57 · 确认方案并开始实施

<details>
<summary>提示词原文</summary>

~~~text
1.将SceneEditor作为解决方案的项目。
2.暂时使用现有slnx项目。
3.Git子模块。
4.可以先独立于现有Object类型，只要OpenGL版本满足能保存光线追踪所需的属性即可。
5.平面也可以进行变换。
6.假如基础的fly camera。
7.是的。
8.使用Windows文件选择对话框。

可以先按照上面的分析和建议进行第一版的实现，有疑问可以进行询问。
~~~

</details>

| 确认项 | 实施决定 |
| --- | --- |
| 项目与构建 | 独立 `SceneEditor` 项目，加入现有 [解决方案](../TheRayTracerChallenge.slnx)，Windows x64、C++20、v145 |
| 依赖 | [Git 子模块](../.gitmodules) 管理 GLFW、GLAD、GLM、Dear ImGui、ImGuizmo 和 yaml-cpp |
| 数据 | 编辑器对象独立于光追类型，保存几何、变换、材质、相机和点光源 |
| 平面 | 默认 20 × 20，位于局部 XZ 平面，法线 +Y，支持平移、旋转、缩放 |
| 相机 | 采用 Fly Camera，取代初稿中的轨道相机建议 |
| 选取 | 新对象自动选中。点击取最近命中，等距取后加入者 |
| 文件 | Windows 原生打开和保存对话框 |

<a id="implementation"></a>

## 2026-12-24 · 首版实施

### 04 · 19:04 · 分离编辑器与依赖

> 先把SceneEditor的项目目录组织一下，现在编辑器文件和第三方依赖库的混在一起了

源码与依赖混排，查找和维护困难。同步整理磁盘目录、[项目文件](SceneEditor.vcxproj) 和 [VS 筛选器](SceneEditor.vcxproj.filters)。

```text
SceneEditor/
├── Include/          编辑器头文件
├── Source/           编辑器实现与入口
└── SceneEditor.vcxproj
ThirdParty/
├── Generated/glad/   OpenGL 加载器生成文件
└── 各依赖子模块
```

已通过 VS 2026 MSBuild 的 Debug x64 构建。

### 05 · 19:37 · 排查首次启动布局

> 继续推进

启动后面板叠在左上角。[EditorApp::SetupDock](Source/EditorApp.cpp) 在首次取得有效尺寸时用 DockBuilder 建立布局。顶部为工具栏，左侧为场景树，中间为视口，右侧为属性面板，底部为状态栏。下一步用渲染回读确认布局。

### 06 · 21:00 · 跑通编辑、预览与存取

> 继续推进，如有疑问先暂存，先跑通现有设计

**原定十步与实际落点**

| 步骤 | 实施内容 | 关键文件或入口 |
| --- | --- | --- |
| 1 | 在现有解决方案接入项目，固定依赖版本 | [SceneEditor.vcxproj](SceneEditor.vcxproj) |
| 2 | GLFW 创建 OpenGL 4.5 Core 上下文，GLAD 加载接口，编译 GLSL | [main.cpp](Source/main.cpp) · [EditorApp::Init](Source/EditorApp.cpp) |
| 3 | 接入 ImGui 的 GLFW、OpenGL 后端和停靠布局 | [DrawUi](Source/EditorApp.cpp) |
| 4 | 每帧初始化 ImGuizmo，绑定视口矩形及当前相机 | [DrawGizmo](Source/EditorApp.cpp) |
| 5 | 建立相机、点光源、对象和材质，生成 UV 球与平面网格 | [SceneTypes.h](Include/SceneTypes.h) · [CreateMeshes](Source/Renderer.cpp) |
| 6 | `+ Sphere`、`+ Plane` 在原点创建对象。离屏绘制网格、Phong 光照和深度，再由 `ImGui::Image` 显示 | [Scene::Add](Source/SceneTypes.cpp) · [Renderer::Render](Source/Renderer.cpp) |
| 7 | 通过视口射线或场景树选中对象，金色高亮，点击空白清除选中 | [Renderer::Pick](Source/Renderer.cpp) |
| 8 | 支持 Move、Rotate、Scale。仅回写当前操作分量，拖动时暂停拾取 | [DrawGizmo](Source/EditorApp.cpp) · [Transform::SetMatrix](Source/SceneTypes.cpp) |
| 9 | 通过 Windows 宽字符文件对话框选择路径，由 yaml-cpp 读写 | [SceneFile](Source/EditorApp.cpp) · [SceneYaml.cpp](Source/SceneYaml.cpp) |
| 10 | 使用章节样例、中文路径和隐藏窗口验证，后续补充双球回归场景 | [第 09 步](#camera) |

**交互细节**

- 右键转向，WASD 移动，Q/E 下降和上升，中键平移，滚轮调速。
- 平移和旋转支持 Local / World。默认视角下 X 轴缩放手柄难以命中，改用 `ImGuizmo::SCALEU`，缩放固定在局部空间。
- 变换顺序为 `T × Rz × Ry × Rx × S`。绘制与拾取共用模型矩阵，球半径或平面尺寸在局部空间生效。

**场景读写**

| 数据 | 实际约定 |
| --- | --- |
| 相机与光源 | `version: 1`，相机保存分辨率、`field_of_view`、`from/to/up`，点光源保存 `position/intensity` |
| 角度 | 属性面板用度，YAML 中 `field_of_view` 和 `rotate_x/y/z` 用弧度。按列表顺序右乘变换矩阵 |
| 几何 | 球半径乘入导出缩放，回读时除回半径。平面 `size` 只控制预览和拾取 |
| 材质 | 保存 `color`、`ambient`、`diffuse`、`specular`、`shininess`、`reflective`、`transparency`、`refractiveIndex`。Chapter8 当前读取颜色、漫反射和高光系数 |
| 兼容与失败处理 | 可读取无版本号章节场景和早期 TRS 映射。先解析临时场景，成功后替换并清除选中。保存先写同目录临时文件，再替换目标 |

**当时的验证**

- Debug、Release x64 均构建成功。RTX 2060 隐藏窗口测试覆盖新增、拾取、高亮、三种变换和相机输入，未报告 OpenGL 错误。
- Chapter8 六对象样例通过中文路径保存、重载及材质抽查。Windows 文件对话框的完整人工操作流程尚未验证。

<a id="picking"></a>

## 2026-12-25 · 拾取原理

### 07 · 09:53 · 从点击到物体 ID

> 能详细讲解一下Pick函数的原理吗

[HandleViewportInput](Source/EditorApp.cpp) 在视口左键点击时调用 [Renderer::Pick](Source/Renderer.cpp)。这一步是原理讲解。

1. 扣除视口原点，按宽高转换到 NDC，反转 Y。
2. 对近裁剪面 `z = -1` 逆投影，得到世界射线。
3. 通过逆模型矩阵将射线变到物体局部空间。起点用 `w = 1`，方向用 `w = 0`。局部方向保留长度，使不同缩放下的命中参数仍可直接比较。
4. 单位球取最近非负根。平面求 `y = 0` 的交点，剔除平行射线和超出局部半宽 0.5 的交点。
5. 在近远裁剪范围内保留最近命中。等距时后遍历者覆盖前者。未命中时调用方用初始 ID 0 清除选中。

### 08 · 10:29 · 拆解逆投影

**提示词原文**

~~~text
```cpp
const glm::vec3 ray =
    glm::mat3(inverseView)
    * glm::vec3(nearPoint)
    / nearPoint.w;

这段不是很理解，需要进一步讲解
```
~~~

相机空间原点就是眼睛。齐次除法得到的近裁剪面点也表示从眼睛到该点的位移。只旋转位移，最后加一次相机位置。

```cpp
const glm::vec3 nearView = glm::vec3(nearPoint) / nearPoint.w;
const glm::vec3 cameraToNear = glm::mat3(inverseView) * nearView;
const glm::vec3 rayOrigin = camera.Position() + cameraToNear;
const glm::vec3 rayDirection = glm::normalize(cameraToNear);
```

`b84e87b` 在 [Renderer.cpp](Source/Renderer.cpp) 保留了分步写法和注释。

<a id="camera"></a>

## 2026-12-25 · 相机排查与修复

### 09 · 11:40 · 对照 OpenGL 与 Chapter8

> 测试发现两边场景光源和视角有不一致的情况，排查一下问题。

截图中红绿球、高光及墙地交线一起水平翻转。两份 YAML 逐字节相同，两个加载器均读到光源 `(-6, 9, 6)`、强度 `(1, 1, 1)`。原版重渲染结果与现场 PPM 一致。

| 差异 | 原因 | 处理 |
| --- | --- | --- |
| 左右翻转 | [rayForPixel](../Chapter7.MakingAScene/Camera.cpp) 用 `halfWidth_ - xOffset`，画面左侧对应正 X，OpenGL 对应负 X | 第 10 步校正 |
| 物体大小 | [viewTransform](../Chapter4.Transformations/Transformations.h) 的横纵轴长度为 0.974386，实际水平 FOV 约 56.23°，编辑器为 55° | 第 10 步校正 |
| 墙面高光 | 编辑器按 715 × 621 面板投影，1280 × 720 输出范围较窄，高光落在画面上方 | 待统一预览宽高比 |
| 明暗与阴影 | [预览着色器](Source/Renderer.cpp) 应用 Gamma 2.2 并叠加选中高亮。[PPM](../Chapter2.Canvas/Canvas.cpp) 写线性颜色，[光追世界](../Chapter7.MakingAScene/World.cpp) 计算遮挡 | 待统一颜色输出，预览暂无阴影 |

同为 1280 × 720 时，临时校正相机后，441 条采样射线的最大单位方向差约 `2.49 × 10⁻⁸`，两球高光位置偏差均小于 1 像素。

<details>
<summary>展开双球回归场景（编辑器导出的 YAML 快照）</summary>

~~~yaml
version: 1
camera:
  horizontal_size: 1280
  vertical_size: 720
  field_of_view: 0.959931076
  from: [2.47954679, 3.3837893, 11.1621714]
  to: [1.95680463, 1.46238923, 2.8534708]
  up: [0, 1, 0]
light:
  position: [-6, 9, 6]
  intensity: [1, 1, 1]
objects:
  - type: sphere
    color: [1, 0, 0.180392161]
    ambient: 0.100000001
    diffuse: 0.899999976
    specular: 0.899999976
    shininess: 200
    reflective: 0
    transparency: 0
    refractiveIndex: 1
    radius: 1
    transform:
      - translate: [0, 1, 0]
      - scale: [1, 1, 1]
  - type: plane
    color: [0.449999988, 0.550000012, 0.649999976]
    ambient: 0.100000001
    diffuse: 0.899999976
    specular: 0.899999976
    shininess: 200
    reflective: 0
    transparency: 0
    refractiveIndex: 1
    size: [20, 20]
    transform:
      - translate: [0, 0, 0]
      - scale: [1, 1, 1]
  - type: sphere
    color: [0.180392161, 1, 0.180392161]
    ambient: 0.100000001
    diffuse: 0.899999976
    specular: 0.899999976
    shininess: 200
    reflective: 0
    transparency: 0
    refractiveIndex: 1
    radius: 1
    transform:
      - translate: [3.04907918, 1, 0]
      - scale: [1, 1, 1]
  - type: plane
    color: [0.449999988, 0.550000012, 0.649999976]
    ambient: 0.100000001
    diffuse: 0.899999976
    specular: 0.899999976
    shininess: 200
    reflective: 0
    transparency: 0
    refractiveIndex: 1
    size: [20, 20]
    transform:
      - translate: [0, 2.13409493e-07, -4.88224077]
      - rotate_x: 1.57079637
      - scale: [1, 1, 1]
~~~

</details>

### 10 · 11:57 · 应用相机补丁

> 应用修复补丁。

仅修改 [Chapter8 的加载器](../Chapter9.Planes/SceneLoader.cpp)，保留原书的相机和视图变换。对 `version: 1` 场景，取视图矩阵首行前三项的长度 `s`，检查其有限且大于零，再左乘 `scaling(-1/s, 1/s, 1)`。负号校正 X，除以 `s` 恢复横纵单位长度。

**验证结果**　Release x64 构建通过。编辑器双球场景与校正参考图逐字节一致，原书无版本号场景与修复前逐字节一致。原始 PPM 保留。

<a id="logging"></a>

## 2026-12-25 · 归档约定

### 11 · 11:59 · 建立持续备份

**提示词原文**

~~~text
将目前为止SceneEditor实现的提示词，前期分析和实施方案保存为MD文档备用，后面实施每一步都这样写入备份文档。\
~~~

**前期分析**　原始方案与当前实现有差异，临时文件也可能丢失。保留原稿、实际决策和可复现的 YAML 快照。

**实施方案**　已在仓库根目录的 [AGENTS.md](../AGENTS.md) 记录追加规则。每个实施步骤按时间追加。同一请求的后续步骤可引用提示词编号，更正另起条目。

**验证结果**　已核对 11 条提示词、前期方案和文档链接。从本文提取双球 YAML，用 Chapter8 Release x64 重渲染，PPM 与校正参考图逐字节一致。

**复现方法**　将第 09 步的 YAML 存为独立目录下的 `scene.yaml`。在该目录运行已构建的 `Chapter9.Planes.exe`，避免覆盖已有的 `sphere.ppm`。本次输出的 SHA-256 为 `346adf6d7ea8ecbc06a8f117d084626cc42df1ada457d286c8280c3adf14036a`。

**后续条目模板**

```markdown
### 编号 · 日期时间 · 主题

> 用户提示词原文或本次提示词编号

**前期分析**　现状、约束和原因。

**实施方案**　步骤、涉及文件、实际改动与偏差。

**验证结果**　实际运行的检查、结果、未验证项与遗留问题。
```

## 2026-12-25 · 变换快捷键、删除与 Undo/Redo

### 12 · 14:30 · 前期分析与待确认方案

<details>
<summary>提示词原文</summary>

~~~text
进一步添加以下功能，后续添加功能都保持前期分析，细节询问，方案确定的步骤进行：
1.选中物体时，按W切换到平移，按S切换到缩放，按R切换到旋转。
2.加入删除物体的功能。
3.针对删除，物体变换，加入Undo/Redo功能。
~~~

</details>

**当前代码检查**

- `W/S` 当前用于 Fly Camera 前进和后退，`R` 未占用。
- Inspector 已有 `Delete object` 按钮，但没有 `Delete` 键。
- `Scene::DeleteSelected()` 直接删除并清空选中，没有历史记录。
- Inspector 拖动和 Gizmo 拖动都是多帧操作，需要合并成一次 Undo。
- 变换通过引用直接修改，历史需要在编辑器层围绕一次交互建立快照。

**候选实施方案**

1. 仅在视口激活、未输入文本、未右键飞行、未拖动 Gizmo 时，`W/S/R` 切换 Move、Scale、Rotate。右键飞行时保留 `W/S` 相机移动。
2. 保留 Inspector 删除按钮，增加 `Delete` 键。
3. 每次拖动或删除只生成一条历史记录。保存和加载后清空历史。
4. 撤销删除时恢复对象 ID 和 
extId`，保持选中状态可重现。
5. 首版只记录添加、删除、Gizmo/Inspector 变换，不记录材质、相机和灯光。
6. 使用有上限的对象快照历史，默认最多 100 条。

**待确认**

- `W/S/R` 的作用范围，以及右键飞行时是否继续保留 `W/S`。
- 删除是否同时支持 Inspector 按钮和 `Delete` 键，删除后清空还是转移选中。
- Undo/Redo 使用的快捷键。
- 历史是否包括添加、半径、平面尺寸，还是只包括删除和变换。
- 历史容量是否设为 100 条。
- 是否在工具栏加入 Undo/Redo 按钮。

确认后再实施。此条目暂不修改功能代码。

### 13 · 14:30 · 方案确认

> 1.W/S/R仅在选中物体时生效
> 2.默认使用Del键删除，需要二次确认，选中的物体删除之后，清空选中状态
> 3.Ctrl +Z / Ctrl + Y
> 4.暂时先记录物体的变换和删除，历史记录50
> 5.加入工具栏按钮

**确定方案**

- `W/S/R` 仅在存在选中对象且未进入右键飞行状态时切换 Move、Scale、Rotate。文本输入和 ImGui 控件激活时不拦截按键。
- Inspector 保留删除入口，增加 `Delete` 键。两者都打开确认弹窗，确认后删除当前对象并清空选中。
- `Ctrl+Z` 撤销，`Ctrl+Y` 重做，工具栏同步提供 Undo、Redo 按钮。
- 仅记录对象的位置、旋转、缩放以及删除。相机、灯光、材质、选择变化暂不记录。
- 历史最多保存 50 条，超出后丢弃最旧记录。一次 Gizmo 拖动或 Inspector 变换编辑只生成一条记录。
- YAML 成功加载后清空历史。撤销删除恢复原对象 ID、对象顺序、
extId` 和删除前选中状态。

**实施步骤**

1. 为 `Scene` 增加只包含对象数据的快照接口，避免历史回滚相机和灯光。
2. 在 `EditorApp` 增加 50 条 Undo/Redo 栈和一次编辑会话状态。
3. 接入 `W/S/R`、`Delete`、`Ctrl+Z`、`Ctrl+Y` 和工具栏按钮。
4. 将 Inspector 变换和 Gizmo 拖动接入单次历史记录。
5. 为删除增加确认弹窗，成功删除后清空选择。
6. 构建并验证快捷键、确认删除、撤销重做和历史上限。

### 14 · 15:05 · 实施与验证

**实际改动**

- `Scene::Snapshot` 只保存对象列表、选中 ID 和 
extId`，用于回滚对象变换与删除。
- `EditorApp` 增加容量为 50 的 Undo/Redo 栈。新编辑清空 Redo，超限丢弃最早记录。
- `W/S/R` 仅在有选中物体时切换平移、缩放、旋转。选中物体后普通飞行模式不再用 `W/S` 移动相机，右键飞行仍保留相机移动。
- `Delete` 键和 Inspector 按钮均打开二次确认弹窗。确认后删除对象并清空选中状态。
- `Ctrl+Z`、`Ctrl+Y` 和工具栏 Undo/Redo 按钮已接入。
- Gizmo 拖动、Inspector 位置/旋转/缩放编辑各生成一条历史记录。相机、灯光、材质和对象添加暂不记录。
- YAML 成功加载后清空历史。删除撤销会恢复对象 ID、顺序、选中状态和 
extId`。

**验证结果**

- Debug x64 和 Release x64 构建通过。
- 隐藏窗口测试覆盖 W/S/R、删除确认、删除后清空选中、Gizmo 变换 Undo/Redo、Inspector 变换 Undo/Redo 和工具栏 Undo。
- OpenGL 错误计数为 0。
- 未提交 Git commit。已有 Chapter8、`.vs`、场景文件和未跟踪文件保持不变。

**遗留问题**

- 当前历史范围按确认方案执行，不包含对象添加、材质、相机和灯光。

## 2026-12-25 · 新建场景与滚轮镜头

### 15 · 前期分析与方案确认

**提示词原文**

~~~text
1.加入新建场景按钮，如果场景有未保存的操作，进行提示。
2.鼠标滚轮前/后添加拉近/拉远摄像机的功能。
~~~

**前期分析**

- 工具栏已有打开和保存 YAML，但没有新建入口。
- 当前滚轮只调整飞行速度。
- YAML 同时保存场景、相机和灯光，因此未保存状态需要覆盖这些内容。
- 现有 Undo/Redo 只覆盖物体变换和删除，不能作为完整的未保存判断。

**确定方案**

- 新建场景清空物体和选中状态，重置相机、灯光、Undo/Redo，并将路径重置为 `scene.yaml`。
- 记录物体、材质、相机和灯光的修改。保存或加载成功后清除脏标记。
- 新建时若有未保存修改，显示 `Save / Discard / Cancel`。保存取消或失败时不新建。
- 普通视口状态下滚轮沿视线方向拉近或拉远。右键飞行状态下继续调整移动速度。

**实施步骤**

1. 为 `EditorApp` 增加脏标记和新建场景状态。
2. 增加 `New Scene` 按钮及未保存确认弹窗。
3. 接入场景、材质、相机和灯光修改的脏标记。
4. 增加普通视口滚轮镜头拉近/拉远，保留右键飞行调速。
5. 构建并验证新建确认流程、保存分支和滚轮输入。

### 16 · 15:40 · 新建场景与滚轮镜头实施

> 需求与确认方案见第 15 步。

**实际改动**

- [EditorApp](Source/EditorApp.cpp) 在点击 `New Scene` 时比较上次保存、加载或新建后的场景。检查物体、材质、灯光及相机，忽略选择、编辑器 ID 和飞行速度。
- 有改动时显示 `Save / Discard / Cancel`。保存成功或选择放弃后才重置。取消、保存对话框取消或写入失败都保留原场景。
- 新建清空物体、选择和撤销重做记录，恢复默认相机、灯光及文件名 `scene.yaml`。打开文件和退出沿用原流程。
- [Camera](Source/SceneTypes.cpp) 沿视线同步移动相机和目标点。滚轮每格移动 0.5 个世界单位，保持 FOV。按住右键时滚轮调速。

**排查与修正**

- 新建弹窗的打开和绘制统一到工具栏所在的 ImGui 窗口，确保弹窗 ID 一致。
- 鼠标静止时跳过旋转计算，避免重算目标点产生舍入误差。调速前后的 YAML 已逐字节比对。

**验证结果**

- Debug、Release x64 构建通过。Release 启动后正常关闭，退出码为 0。
- Debug 隐藏窗口共验证 447 帧，OpenGL 错误为 0。使用 Windows 对话框验证取消、保存和重新打开。通过测试程序传入不存在的目录，验证写入失败后场景和历史保留。
- 已验证放弃后重置、撤销回保存状态、仅改变选择或速度、物体增删与变换、尺寸、材质、灯光、分辨率和 FOV。前后滚动的相机位移符合预期，反向滚回后测试视口像素一致。

## 2026-12-25 · 新增物体配色

### 17 · 15:47 · 前期分析与候选方案

> 添加一个开关，添加物体的时候是否使用随机颜色(不是真正的随机，而是随机出让人愉悦的色系)。

**前期分析**　手动添加和加载 YAML 都会调用 `Scene::Add`。将配色限定在 `EditorApp::AddObject` 内，保留旧文件缺省颜色。开关属于编辑器偏好，切换时不修改场景。

**候选方案**　在添加按钮旁提供 `Random Color`。每轮打乱 8 色，避免连续同色。颜色可在 Inspector 修改，并按原格式写入 YAML。

**配色预览**　用现有 OpenGL 视口在相同光照下渲染三组球体，按着色器的 2.2 次幂转换输入色值。以下为预览用 RGB 十六进制色值。

- A 柔和彩色　`F08F85 F3B473 EDD074 A3CE8A 63C4B3 78B6E6 AA9AE3 E493B6`
- B 清凉蓝绿　`87C8AC 61BABA 73C6DB 78AADC 8992CD A9A0CF B8B6D1 A6BBC9`
- C 明快彩色　`F35E67 FF913C F7C534 90C84C 20BA9E 428FEE 9A69DF EC64A0`

**待确认**　配色、初始开关状态、适用物体。

### 18 · 15:50 · 方案确认

> 三组配色都保留，做成下拉框选择。
> 新建或打开场景时保留选择。
> 所有新增物体都使用配色。

用户选择默认关闭。开启后，球体和平面共用当前色板。

**实施方案**　在添加按钮旁放置开关与三组带色样的下拉选项。初始选中 A，切换色板后重新洗牌。仅手动添加时取色，新建和打开保留当前设置。验证小窗口布局、连续取色、跨场景保持以及 YAML 读写。

### 19 · 15:56 · 配色开关实施与验证

> 需求见第 17 步，确认方案见第 18 步。

**实际改动**　[EditorApp.h](Include/EditorApp.h) 与 [EditorApp.cpp](Source/EditorApp.cpp) 增加私有配色状态和取色逻辑。工具栏提供 `Random Color` 及带色样的 `Soft / Cool / Vivid` 下拉框，分别对应 A、B、C。启动时关闭，预选 Soft。窄窗口下 Gizmo 控件整体换行。

- 球体和平面共用一轮 8 色。切换色板后重新洗牌，换轮时避免连续同色。按视口的 2.2 次幂转换将色样写入材质。
- 开关和选择仅在本次运行中保留。新建和打开场景不重置偏好，切换偏好不触发未保存提示。YAML 只保存物体实际颜色。

**验证结果**　Debug、Release x64 构建通过。Debug 隐藏窗口检查了 1280×720 与 1024×600 的布局，OpenGL 错误为 0。

- 三组色板各连续添加 17 个物体，检查了两轮完整取色及换轮边界。
- 验证了默认颜色、开关切换、新建与加载、旧 YAML 缺省色、撤销删除。通过 Windows 对话框保存并重新打开后，已有颜色保持不变，新增物体采用当前色板。

### 20 · 16:27 · PPM 伽马校正方案

> 先对PPM输出也进行伽马校正

**分析与实施方案**　SceneEditor 在光照和裁剪后使用 `pow(value, 1 / 2.2)`。在 Canvas 的 PPM 通道量化处应用相同转换。颜色仍在线性空间存于 Canvas，负值和超范围值仍先裁剪。更新 PPM 像素与长行测试，运行 Chapter2 Canvas RunTest。Chapter8 验证在临时工作目录写出 PPM，保留现有 `sphere.ppm`。

**实施与验证**　`Canvas::ppmChannel` 先裁剪，再用 `pow(channel, 1 / 2.2)` 编码。`pixelAt` 和 Canvas 内部颜色保持线性。

- Chapter2 RunTest 通过，210 条断言、8 个测试用例。
- Chapter8 Release 构建和 1280×720 临时渲染通过。采样点 `(641,617)` 从已有 PPM 的 `(155,59,94)` 映射到 `(203,131,162)`。原工作区 `sphere.ppm` 未被本次渲染覆盖。
- `git diff --check` 通过。Chapter8 原有场景和 PPM 修改保持原样。

### 21 · 16:43 · Compute Shader 光追视口前期分析

> 添加另一个Viewport，使用Computer Shader渲染同一个场景的光追效果。

**现状**　编辑器使用 OpenGL 4.5 Core、GLAD 和 ImGui DockSpace。现有 Renderer 为光栅化 FBO。编辑器场景含可变换球体、有限平面、Phong 材质、点光源、反射和透明参数。Chapter 7 CPU 光追已有球体/无限平面相交、Phong、阴影、反射和折射实现，可供语义参考。

**候选方案**　新增可停靠 `Ray Trace` 视口，默认与现有 `Viewport` 并排。新 compute renderer 使用独立输出纹理和 SSBO，将同一场景与相机数据实时上传/派发。两视口共享相机数据，各自按显示区域计算宽高比。现有视口继续处理拾取和 Gizmo，光追视口只显示结果。首版用每像素单射线，不做随机采样和渐进累积。

**待确认**

- 光照范围是否包含硬阴影、反射和折射。推荐以 Phong + 硬阴影起步，第二步再做反射/折射。
- 平面是否按编辑器当前有限 `planeSize` 求交，还是按 Chapter 8 的无限平面。
- 是否接受并排显示、共享相机、光追视口只读这一布局。
- 是否接受首版无抗锯齿，场景变动后实时重新计算。

确认后再实施，并继续分步记录改动和验证。

### 22 · 16:47 · 方案确认与实施步骤

> Phong 光照 + 硬阴影；有限平面遵守 `planeSize`；视口并排共享相机且光追视口只读；每像素一条射线、无抗锯齿、实时重算。

**确定范围**　支持当前编辑器场景的球体与有限平面、TRS 变换、颜色、Phong 参数、单点光源和硬阴影。先不实现反射、折射、抗锯齿和渐进累积。两视口共用相机状态，按各自宽高比生成射线。拾取、Gizmo 与飞行输入仍由现有 Viewport 处理。

**实施步骤**

1. 新增 ComputeRenderer，管理计算程序、动态场景 SSBO 和输出纹理。
2. 在 EditorApp DockSpace 加入并排 `Ray Trace` 窗口，随面板尺寸调整纹理与派发尺寸。
3. 上传对象逆变换、法线变换和材质，计算球体/有限平面最近命中、Phong 光照及点光硬阴影。
4. 用同一场景、光源和相机状态每帧渲染，输出伽马与 SceneEditor 一致。
5. Debug/Release 构建并验证窗口布局、几何/光照、实时更新和 OpenGL 错误。

### 23 · 17:14 · Compute Shader 光追视口实施

> 需求和确认范围见第 21、22 步。

**实际改动**

- 新增 [ComputeRenderer](Source/ComputeRenderer.cpp) 与头文件。每帧上传同一 Scene 的对象逆变换、法线变换、颜色和 Phong 参数到 SSBO。Compute Shader 对球体和按 `planeSize` 缩放的有限平面逐像素求交，计算点光源 Phong 和硬阴影，并按 `1/2.2` 转换写入输出纹理。
- 新增可停靠 `Ray Trace` 视口，与原 Viewport 默认并排。共享相机、场景和点光，按各自窗口比例重建射线。原视口继续负责 Gizmo、拾取和飞行输入，光追视口只显示。
- 派发尺寸通过查询 Compute Shader 的本地工作组尺寸取得。视口大小变化时重建图像纹理，场景和视图每帧实时更新。

**验证结果**

- Debug、Release x64 构建通过。Release 启动并正常关闭，退出码 0。
- NVIDIA RTX 2060 / OpenGL 4.5 下实测 Compute 着色器编译和派发。隐藏窗口测试覆盖 1280×720、1024×600 和 Chapter8 三物体场景，两种尺寸下 GL 错误均为 0。
- Chapter8 场景中两视口使用同一组对象、相机和光源。光线追踪视口可见有限地面与球体硬阴影。

**首版限制**　未实现反射、折射、抗锯齿、渐进采样及选中描边。光追视口每帧重算，场景变大时 GPU 成本会增加。

### 24 · 2026-12-25 · 保存与未保存提示

> Save Scene按钮是另存为，将Save和Save As分开来，并且添加Ctrl + S保存的快捷键。
>
> 关闭编辑器时如有未保存的变动，进行提示。
>
> 场景有改动时，添加星标提示。

**确认范围**　星标同时显示在窗口标题和工具栏。Save 写入已关联路径，首次保存使用 Save As；Save As 始终弹出文件对话框。快捷键为 Ctrl+S 和 Ctrl+Shift+S。New、Open YAML 与关闭窗口遇到未保存改动时，均显示 Save / Discard / Cancel。保存取消或失败时保留当前操作和确认框。

**实施步骤**

1. 拆分当前保存、另存为和打开行为，记录当前场景是否关联文件路径。
2. 增加保存快捷键与标题、工具栏星标，并复用脏状态比较。
3. 将 New、Open 和窗口关闭接入统一未保存确认流程。
4. 构建 Debug/Release 并运行差异检查。

**实际改动**

- 工具栏拆分为 Save 与 Save As。新场景首次保存走文件对话框，加载或另存后 Save 写回当前 YAML 路径。
- 加入 Ctrl+S 与 Ctrl+Shift+S。根据 `IsDirty()` 在窗口标题与工具栏显示星标。
- New、Open YAML、窗口关闭共用 Save / Discard / Cancel 确认框。关闭请求会先被 GLFW 拦截，确认后才退出。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- Release 启动通过。干净场景收到 WM_CLOSE 后退出码为 0。
- 添加球体后标题和工具栏星标均可见。脏场景收到 WM_CLOSE 后显示确认框，选择 Discard 后退出码为 0。
- `git diff --check` 通过。

**未单独验证**　Save As 对话框中的实际写入、取消和失败分支未做交互测试。
### 25 · 2026-12-25 · 章节归属更正

> 之前章节代码划分错误，应该是Chapter8.Shadows，Chapter9.Planes，目前应该把Chapter 8的内容写入了Chapter7，根据历史记录修正一下

**历史核对**　提交 `e54e3e1` 标题为 `Chapter 8 Planes`，创建了原 `Chapter8.Planes` 项目，同时改动了 Chapter7 的渲染入口。此后 `World::isShadowed` 和阴影测试仍位于 Chapter7。平面项目的根命名空间已写为 `Chapter9Planes`，证实目录编号未同步。

**修正范围**　Chapter7 保留无阴影着色、场景 YAML、相机、渲染、多线程及既有反射/折射。新建 Chapter8.Shadows，承载阴影 World 和原有 5 条阴影测试。原平面项目移动并改名为 Chapter9.Planes，加载场景使用 Chapter8.Shadows 的阴影实现。同步更新解空间和本记录中已失效的平面项目路径。

**实施步骤**

1. 从 Chapter7 移出阴影接口、实现和测试，新增独立的 ShadowWorld。
2. 将原平面项目及场景文件迁入 Chapter9.Planes。
3. 将 Chapter8.Shadows 和 Chapter9.Planes 注册到解空间并修正依赖。
4. 构建并运行 Chapter7、Shadows 与 Planes 测试，检查差异。
**实际改动**

- Chapter7 `World` 删除阴影查询，`shadeHit` 使用无阴影光照。原 5 条阴影测试移至新 `Chapter8.Shadows/ShadowWorld`。
- 反射与折射递归留在两个 World 实现中。Chapter7 两个依赖阴影的透明地板场景测试改为无阴影期望值。
- 原 Chapter8 平面项目、加载器、场景和测试迁至 Chapter9.Planes。加载器改用 `ShadowWorld`，保留有限平面 YAML 场景行为。
- 解空间注册 Chapter8.Shadows 与 Chapter9.Planes。两个新项目均提供 RunTest 配置。修正本记录中旧 Chapter8 平面路径。

**验证结果**

- Chapter7 Debug、Release、RunTest x64 构建通过，26 个测试全部通过。
- Chapter8.Shadows Debug、Release、RunTest x64 构建通过，5 个测试全部通过，示例程序报告检测到阴影。
- Chapter9.Planes Debug、Release、RunTest x64 构建通过，5 个测试全部通过。
- 用缩小至 64×36 的 Chapter9 YAML 场景实际渲染，生成有效 PPM。
### 26 · 2026-12-25 · 视口帧率显示

> 给视口加入帧率显示

**确认方案**　两个视口左上角都显示编辑器 FPS，使用 ImGui 的 `Framerate` 估算值。两个视口显示相同值，不单独统计各渲染器耗时。

**实施步骤**

1. 添加可复用的 FPS 文字覆盖层。
2. 在 Viewport 和 Ray Trace 图像上绘制覆盖层。
3. 构建 Debug/Release 并检查界面。

**实际改动**

- 新增 FPS 绘制辅助函数，读取 `ImGui::GetIO().Framerate`，以半透明底框显示一位小数。
- 在 Viewport 和 Ray Trace 图像绘制后分别叠加同一 FPS 值。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- Release 运行截图确认两个视口都显示相同 FPS 覆盖层，窗口可正常关闭。
- `git diff --check` 通过。
### 27 · 2026-12-26 · 高 DPI 显示

> 在4K显示器上界面文字变得非常小

**分析**　编辑器加载固定 16px 字体，未启用 ImGui DPI 字体缩放。GLFW/ImGui 后端已经提供当前窗口的显示器缩放值。

**实施方案**　启用 ImGui 按显示器 DPI 缩放字体。以当前窗口内容缩放系数重设基础 Style 并缩放间距、内边距和控件尺寸，窗口跨屏移动时更新。保留基础样式副本，避免反复累计缩放。

**实施步骤**

1. 保存基础 Style 并查询 GLFW 窗口内容缩放。
2. 启用 ImGui DPI 字体缩放，在主循环更新 Style 比例。
3. 构建 Debug/Release 并检查运行状态。
**实际改动**

- 启用 ImGui 按显示器 DPI 缩放字体。
- 保存未缩放的基础 Style。`UpdateDpiScale` 查询当前 GLFW 窗口缩放，仅在缩放变化时恢复基础样式并重设尺寸比例。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- Release 在 144 DPI（1.5×）显示器缩放下启动正常，运行截图确认字体和控件同步放大。
- `git diff --check` 通过。

**验证范围**　测试显示器为 2560×1440，未直接连接 4K 面板。DPI 缩放路径已在 1.5× 下验证。

### 28 · 2026-12-28 · SceneEditor Pattern

> 现在SceneEditor也需要加入Pattern，通过合理的UI界面布局进行支持

**分析**　Pattern 参数需能在对象材质中编辑，并同步 YAML、撤销和两个视口。

**方案**　在 Inspector 的 Material 区下加入可折叠 Pattern 面板，按需显示类型、A/B 颜色和独立变换。

**实际改动**　加入启用开关、条纹/渐变/环形/棋盘格选择、双颜色编辑和图案 TRS。两种渲染器及 YAML 读写使用同一组参数，编辑接入撤销历史。

**验证结果**　Debug、Release x64 构建通过。运行时检查四种图案、双视口显示、带非单位变换的 YAML 载入和保存，以及 Pattern 开关撤销。

**遗留问题**　没有自动化 Pattern 测试，当前验证为交互检查。

### 29 · 2026-12-28 · Check Pattern 光追

> 解决Check光追渲染异常

**分析**　Compute 重建的平面命中点在局部 y=0 附近有浮点误差，3D checker 因符号变化产生噪点。

**方案**　先转到物体局部坐标，将平面局部 y 归零，再应用 Pattern 变换。

**实际改动**　在 Compute 图案采样中固定平面局部 y，避免命中重建误差改变 checker 奇偶性。

**验证结果**　Debug、Release x64 构建通过。运行时棋盘格恢复为稳定四区，实时视口与光追结果一致。

**遗留问题**　没有自动化回归测试，已做交互验证。
### 27 · 2026-12-28 · 视口背景与 Pattern 变换隔离

> 1.给视口加个Corn Flower的背景色。
> 2.Pattern的Transform不要共用

**确认方案**　两个视口的空背景使用 CornflowerBlue `#6495ED`。Material 接收或复制 Pattern 时各自克隆 Pattern 实例，避免不同材质共享 Pattern transform。保留现有 SceneEditor 与 Chapter10 未提交改动。

**实施步骤**

1. 统一声明 CornflowerBlue 并用于栅格和计算着色器背景。
2. 为 Pattern 增加克隆机制，使 Material 设置和复制时变换独立。
3. 添加独立变换回归测试，构建相关项目并运行测试。
**实际改动**

- 在 SceneTypes 中集中定义标准 CornflowerBlue。栅格渲染器以该值清屏，并将参考网格改为与背景混合绘制；计算渲染器将同一 sRGB 值作为未命中像素颜色输出。
- Pattern 增加私有虚克隆接口。各图案类型实现克隆。Material 设置 Pattern 和复制 Material 时均深拷贝图案，保持变换独立。
- 增加回归测试，覆盖共享 Pattern 输入、Material 拷贝构造和赋值。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- Chapter5 至 Chapter10 相关 RunTest x64 构建通过。测试均通过，分别为 53、11、26、5、6、19 个用例。
- Release 运行截图采样两个视口空白区域，颜色均为 RGB (100, 149, 237)，对应 `#6495ED`。
- `git diff --check` 通过。
### 28 · 2026-12-28 · Gradient 变换映射

> Gradient单元矩阵变换下效果不对，应该映射到0\~1范围

**确认方案**　在 Pattern 空间将 x 限制到 [0,1]，区间外保持对应端色，并同步 CPU、栅格和 Compute 实现。

**实施步骤**

1. 将 Chapter10 CPU Gradient 从周期渐变改为端色钳制。
2. 同步 SceneEditor 栅格和 Compute Shader 的采样逻辑。
3. 添加越界和变换回归测试，构建并运行测试。

**实际改动**

- Chapter10 `GradientPattern`、栅格 GLSL 和 Compute GLSL 均使用 `clamp(x, 0, 1)` 后插值。
- 增加负值、区间端点、超出上界以及缩放变换下的 CPU 回归检查。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- Chapter5 至 Chapter10 RunTest x64 构建和测试通过。Chapter10 共 20 个用例、51 条断言。
- Release 启动成功，Compute Shader 运行时编译通过并进入渲染循环。
- `git diff --check` 通过。

**验证范围**　未单独做 GPU 渐变图像的像素级比对。

### 30 · 2026-12-28 · 恢复周期渐变

> 刚才的决策有点问题，渐变能够通过缩放x坐标体现出变换，不能统一映射到[0, 1]区间

**分析**　上一条的端色钳制仍支持缩放，但会停止重复渐变。经询问，用户确认“恢复周期渐变（建议）”。本条替代上一条的渐变方案，保留历史。

**实施方案**　先应用物体与 Pattern 的逆变换，再以 `x - floor(x)` 插值。缩放改变周期，负坐标按相同规则重复。

**实际改动**

- CPU 恢复 `x - floor(x)`，栅格与 Compute 恢复 `fract(x)`。
- 回归测试覆盖负坐标、整数边界、重复区间，以及 X 放大和缩小。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- Chapter10 RunTest x64 通过，20 个用例、54 条断言。
- Release 启动成功，Compute Shader 运行时编译通过。
- `git diff --check` 通过。

**遗留问题**　未做 GPU 输出的像素级比对。

### 31 · 2026-12-28 · 按物体 X 缩放设置渐变周期

> 还是有点问题，例如默认变换下(scaleX = 1)，默认平面的变换从左边过渡到右边，如果scaleX = 2，则渐变从左边到中线，然后从中线开始重复

**分析**　用户确认 `scaleX` 指物体 Transform。有限平面网格的本地 x 范围是 [-0.5, 0.5]，而逆模型变换会消去物体缩放。直接对 x 取小数部分会在平面中线处回绕。

**实施方案**　以几何本地 x 为基准，按形状半宽偏移，再乘物体 `Scale.X` 作为重复次数后取小数部分。平面默认一次横跨全宽，Scale.X 为 2 时在中线重启。球体使用本地半径 1 的同类映射。两个 SceneEditor 视口保持相同计算。

**实际改动**

- 栅格着色器和 Compute Shader 使用 `fract((x + halfExtent) * abs(objectScaleX))`。
- 按形状传入半宽和平面/球体物体 X 缩放。其他图案不变。

**验证结果**

- SceneEditor Debug、Release x64 构建通过。
- 临时运行场景验证 Scale.X 为 1 时全宽渐变，Scale.X 为 2 时在中线回绕。栅格与 Compute 视口一致。
- Release 启动成功，栅格与 Compute Shader 均通过运行时编译。
- `git diff --check` 通过。

**遗留问题**　尚无独立 SceneEditor 渐变像素测试。

### 32 · 2026-12-28 · 核对渐变截图运行版本

> scaleX = 1和scaleX = 2的情况，看起来不对

**分析**　截图对应的运行进程路径为仓库根目录 `x64/Release/SceneEditor.exe`，时间与截图一致。当前项目配置的输出路径是 `SceneEditor/x64/Release/SceneEditor.exe`，两份可执行文件不同。

**实施方案**　保留仍在运行且标题带未保存标记的旧进程，强制重建 SceneEditor Debug、Release，再用项目输出路径验证。

**实际改动**　无新增代码。移除临时验证代码并从恢复后的源文件重建 Release。

**验证结果**

- 临时场景在当前项目 Release 下验证 Scale.X 为 1、2 的渐变周期，两个视口均符合设定。
- 新 Release 干净启动成功。旧根目录进程仍在运行，未关闭或覆盖。
- `git diff --check` 通过。

**遗留问题**　用户截图所示旧进程仍需保留其未保存场景状态；要查看修复效果，请使用项目输出目录中新构建的程序。

### 33 · 2026-12-28 · 更正 SceneEditor Release 输出路径

> 没有 SceneEditor/x64/Release/SceneEditor.exe，输出是到 x64/Release/SceneEditor.exe，运行问题仍然存在

**更正**　上一条误读了直接构建项目时的输出路径。用户通过解决方案构建，实际目标是仓库根目录 `x64/Release/SceneEditor.exe`。先前报告的项目子目录路径不适用于用户的启动方式。

**实际改动**　将 Release 明确构建到仓库根目录 `x64/Release`，渲染代码按平面几何本地半宽和物体 `Scale.X` 计算渐变周期。

**验证结果**

- 根目录目标的 Release 构建成功，时间戳更新。
- 直接启动根目录目标成功，运行时 Shader 初始化通过。
- 先前针对同一源码的临时场景像素检查覆盖 Scale.X 为 1、2，两个视口都正确显示横跨和中线回绕。
- 构建前未检测到旧进程。新目标启动路径已核实为根目录 `x64/Release`。

**遗留问题**　没有用用户原截图中的场景文件重新打开后做交互验证。

### 34 · 2026-12-28 · 根目录 Release 渐变复测

> scaleX = 2的效果

**分析**　新截图仍显示单次渐变。需要验证根目录最终可执行文件实际运行的 Shader 输出，避免只依据编译和公式判断。

**实际改动**　临时在启动场景中创建 Scale.X 为 2 的平面并设置纯色端点，直接运行根目录 Release 截取两个视口。验证后还原 `EditorApp.cpp` 并重建根目录 Release。

**验证结果**　根目录 `x64/Release/SceneEditor.exe` 的临时测试图中，两视口均在平面中线回绕并显示两段渐变。恢复后的 Release 重新构建成功。`git diff --check` 通过。

**遗留问题**　用户截图未显示进程路径。若它来自重新编译前已启动的进程，需关闭并重启才能载入新 Shader；本次根目录 Release 的新进程已验证正确。

### 35 · 2026-12-28 · 按 Pattern X 缩放重复 Gradient

> scaleX = 2的时候问题仍未解决，渐变没有周期性重复

**分析**　新截图中物体 Scale.X 为 1，Pattern Transform Scale.X 为 2。此前只把物体 X 缩放作为重复倍率，没有把 Pattern transform 纳入 Gradient 的重复坐标，截图中的设置因此未生效。

**实施方案**　Gradient 采样从物体局部坐标出发，加上形状半宽偏移，再应用 Pattern 正向变换并乘物体 X 缩放，最后取小数部分。这样 Pattern 或物体 X 缩放为 2 均产生两个周期。其他 Pattern 保留现有逆变换行为。

**实际改动**　栅格和 Compute Gradient 分支使用相同的正向 Pattern 变换映射。增加 GPU 对齐数据中的矩阵字段。

**验证结果**

- SceneEditor Debug 构建通过。
- 临时场景设物体 Scale.X 为 1、Pattern Scale.X 为 2。临时 Release 截图确认两个视口均在平面中线开始第二个周期。
- 根目录 Release 输出先因运行中的程序锁定而构建失败。窗口关闭后已完整重建成功，并从根目录输出启动，运行时 Shader 初始化通过。
- 临时场景代码已还原。

**遗留问题**　未在用户原场景文件中做交互复测。

**用户复测 · 2026-12-29**

> 这次问题解决了

用户确认 Pattern Transform 的 Scale.X 为 2 时，渐变正常重复。

### 36 · 2026-12-29 · Perlin 噪声 Pattern 扰动

> 实现一个经典Perlin噪声，将处理过的点再传给Pattern，添加一个开关控制

**前期分析**　Pattern 采样点在物体变换和 Pattern 变换后进入图案函数。Perlin 应在此处扰动坐标，关闭时保持原采样。两个视口需使用同一置换表和算法。

**实施方案**　每个材质 Pattern 保存独立的 Perlin 开关、强度和频率。默认关闭，默认值为 0.2 和 1.0。支持 Stripe、Gradient、Ring、Checkers，并写入 YAML。平面固定在图案坐标的 Y=0 层，避免微小浮点误差改变棋盘格结果。栅格与 Compute Shader 使用相同的经典 Perlin 置换表。

**实际改动**　新增 Chapter10.Patterns/Perlin.h 和 CPU 噪声、坐标扰动。SceneEditor 增加 Pattern 面板开关及强度、频率控件，YAML 保存和加载。栅格 Fragment Shader、Compute Shader 和 GPU 对齐数据同步接入。

**验证结果**

- Chapter10.Patterns RunTest 通过，60 个断言、22 个场景。
- SceneEditor Debug、Release 构建通过。
- 使用带 Perlin 配置的临时场景启动 Release 版，窗口正常运行，随后恢复原场景文件。
- git diff --check 通过。

**遗留问题**　未进行逐像素 CPU 与 GPU 截图对比。
**验证补充 · 2026-12-29**

首次使用 Gradient + Perlin 启动时发现栅格 Shader 的局部置换表过大，已移至全局常量。修复后使用 Gradient + Perlin 临时场景启动 Release，两个渲染器均初始化成功，场景文件已恢复。
### 37 · 2026-12-29 · 修复 Compute Perlin SSBO 字段错位

> 截图显示 Viewport 已有 Perlin 扰动，Ray Trace 仍显示规则图案或材质底色。

**分析**　GLSL 的 ObjectData 字段顺序是 gradient、perlin、type。C++ 上传初始化列表却先写入 perlin 再写入 gradient，Compute Shader 因此读取了错位数据。

**实施方案**　按 SSBO 结构声明顺序调整 C++ 上传顺序，保持栅格和 Compute 使用同一组材质数据。

**验证结果**

- 根目录 x64/Release/SceneEditor.exe 重建通过。
- Chapter10.Patterns RunTest 通过，60 个断言、22 个场景。
- git diff --check 通过。

**遗留问题**　未在用户当前场景截图中再次完成交互截屏确认。
### 38 · 2026-12-29 · Chapter11 反射修复

> Chapter11现在是空项目，先从Chapter10复制代码和场景文件，scene.yaml中地板材质reflective = 1，然后再解决问题

**实施方案**　复制 Chapter10 的 Pattern、Perlin、测试、主程序和场景到 Chapter11。Chapter11 场景地板保持 reflective: 1。CPU 光追复用 ShadowWorld 的递归反射，Compute 光追使用固定 6 次迭代，避免 GLSL 不支持递归函数。实时 OpenGL 视口不处理阴影、反射和折射。

**实际改动**　Chapter11 项目已接入 Chapter10 源文件和 Chapter9 场景加载器。加载器补充读取 ambient、shininess、reflective、transparency、refractiveIndex。Compute SSBO 增加光学材质字段，反射射线沿法线偏移后迭代追踪，达到深度或非反射材质时停止。

**验证结果**

- Chapter11 RunTest 通过，62 个断言、23 个场景。
- Chapter11 Release 构建通过。
- Chapter11 Release 主程序渲染完成并写出 PPM。
- SceneEditor Release 构建通过，Compute Shader 递归错误已改为迭代。

**遗留问题**　未对编辑器中的反射场景截取最终画面。实时 OpenGL 视口按本次范围未加入反射。
### 39 · 2026-12-29 · 修复非原点平面的 Checker 采样

> 如果平面不在原点，Checker模式就会异常

**分析**　Compute 和 CPU Pattern 对平面局部坐标做了 Y 轴归零。实时栅格 Shader 没有这一步，平面平移后重建坐标的浮点误差会影响 Checker 的 Y 单元判断，Perlin 开启时同样会扰动错误采样层。

**实施方案**　栅格 Shader 在应用 Pattern 变换前将平面物体局部 Y 归零，变换后也与 Compute Shader 一样固定 Pattern Y。球体采样不变。

**实际改动**　增加平面类型 uniform 并在 Pattern 采样处执行坐标归零。新增 Y 平移平面的 Checker + Perlin CPU 回归测试。

**验证结果**

- Chapter10.Patterns RunTest 通过，62 个断言、23 个场景。
- SceneEditor Release 构建通过，启动后 GLSL 初始化成功。
- git diff --check 通过。

**遗留问题**　未用用户截图中的具体场景做最终画面对照。
### 40 · 2026-12-29 · 对齐 CPU 与 GLSL 平面 Checker

> 图中有 3 个问题：CPU Ray Trace 和 OpenGL/GLSL Ray Trace 的平面尺寸对不上，Checker 缩放对不上，CPU Ray Trace 有噪点而 GLSL 正常。

**分析**　CPU SceneLoader 忽略了 YAML 的 size，CPU 使用无限平面，GLSL 使用有限平面。两者的物体空间范围和 Checker 坐标因此不同。CPU Pattern 对平面只在 Perlin 开启时把局部 Y 归零，旋转平面会因浮点误差让 floor(Y) 在 Checker 单元间跳变。

**实施方案**　让 CPU Plane 支持有限边界，读取 YAML 的 size 后使用与 GLSL 相同的 [-0.5, 0.5] 局部范围，并将尺寸乘入物体变换。所有 CPU 平面 Pattern 采样固定局部 Y=0。保留无 size 场景的无限 Plane 兼容行为。

**实际改动**　增加有限 Plane 构造和边界求交。SceneLoader 解析两维 size，创建有限平面并应用尺寸变换。Checker 回归测试覆盖平移平面，Plane 测试覆盖边界拒绝。

**验证结果**

- Chapter9.Planes RunTest 通过，20 个断言、7 个场景。
- Chapter10.Patterns RunTest 通过，62 个断言、23 个场景。
- Chapter11.ReflectionAndRefraction RunTest 通过，62 个断言、23 个场景。
- SceneEditor Release 构建通过。
- CPU 单线程、多线程输出一致。
- 修复后 CPU PPM 噪点消失。
- git diff --check 通过。

**遗留问题**　未完成 CPU PPM 与当前编辑器 Compute 视口的逐像素自动比较。之前一次对照误用了仓库根目录工作目录，已重新用 Chapter11 工作目录验证。
### 41 · 2026-12-29 · 补充 GLSL Ray Trace 折射

> GLSL Ray Trace没有折射效果

**分析**　Compute Shader 的材质 SSBO 已包含透明度和折射率，但主循环只处理了反射分支，没有生成折射射线。

**实施方案**　在 Compute Shader 中使用固定深度路径栈。每次命中后计算直接光照，并按材质透明度生成 Snell 折射射线。反射与折射同时存在时使用 Schlick 近似分配权重。路径深度限制为 5，避免递归函数和无限路径。

**实际改动**　增加路径状态、介质折射率、Schlick 计算、折射方向和折射面偏移。反射路径保留当前行为，透明材质现在沿 underPoint 方向继续追踪。

**验证结果**

- SceneEditor Release 构建通过。
- GLSL Compute Shader 启动编译通过。
- Chapter11.ReflectionAndRefraction RunTest 通过，62 个断言、23 个场景。
- 实时 OpenGL 视口未修改。

**遗留问题**　未对透明球体场景做 GPU 与 CPU 的逐像素自动比较。当前 GLSL 介质栈按单个物体的折射率跟踪，复杂嵌套透明物体仍需后续扩展。

### 42 · 2026-12-29 · 统一 CPU Ray Trace 背景色

> CPU Ray Trace背景色和OpenGL版本统一

**分析**　SceneEditor 栅格和 Compute 视口使用标准 CornflowerBlue `#6495ED`。CPU `ShadowWorld::colorAt()` 未命中时返回黑色，反射和折射射线未命中也因此得到黑色。

**实施**　在 `Chapter8.Shadows/ShadowWorld.cpp` 集中定义相同的 CornflowerBlue。`colorAt()` 的未命中和兜底路径返回该颜色，命中物体及无光源的着色逻辑保持不变。

**验证**

- Chapter8.Shadows RunTest 通过，7 个断言、5 个场景。
- Chapter11.ReflectionAndRefraction RunTest 通过，62 个断言、23 个场景。
- Chapter11 Release 构建并运行成功，写出 `sphere.ppm`。
- SceneEditor Release 构建通过，启动保持运行 3 秒后正常退出测试进程。
- `git diff --check` 通过。

**说明**　CPU PPM 仍使用 Canvas 现有的 2.2 gamma 编码，颜色数值保持线性空间。

### 43 · 2026-12-29 · 将点光源作为可变换实体

> 让灯光成为可以在场景中变换的实体。

**确认方案**　保留单个 PointLight。灯光支持视口标记和选择，Gizmo 只支持平移。两个视口显示编辑器辅助标记，标记不参与光线追踪。灯光位置纳入历史记录、场景保存和加载流程。

**实际改动**　Scene 增加灯光选择状态，并把灯光位置和强度加入快照。Scene 面板和 Inspector 支持选择、编辑位置与强度。两个视口绘制灯光标记，实时视口可点击标记选择灯光。选中灯光后 Gizmo 仅显示平移操作，移动结果直接更新栅格和 Compute 光源位置。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动 3 秒未退出。
- YAML 仍使用现有 `light.position` 和 `light.intensity` 字段，旧场景格式保持兼容。
- `git diff --check` 通过。

**范围说明**　Ray Trace 视口保持只读，灯光标记仅用于显示。灯光仍是单个点光源，未扩展为多光源系统。

### 44 · 2026-12-29 · 透明平面阴影可见度

> 模拟水平的透明平面产生了投影，平衡透明度和阴影效果。

**原因**　CPU `ShadowWorld::isShadowed()` 和 GLSL `shade()` 只判断光线是否命中物体。透明材质虽然生成折射射线，仍会被阴影光线当作不透明遮挡物。

**实施**　CPU 增加光源可见度计算，沿光线累乘所有遮挡物的 `transparency`，并将可见度用于直射光的漫反射和高光。保留布尔阴影接口兼容现有测试。GLSL 增加最多 16 层的透明阴影遍历，透明平面不再产生全黑投影，半透明物体按透射率衰减直射光。

**验证**

- Chapter8.Shadows RunTest 通过，10 个断言、6 个场景。
- 新增透明遮挡回归测试，完全透明遮挡物不会移除直射光。
- Chapter6.LightAndShading RunTest 通过，22 个断言、11 个场景。
- Chapter11.ReflectionAndRefraction RunTest 通过，62 个断言、23 个场景。
- SceneEditor Release 构建通过，GLSL 启动检查保持运行 3 秒。
- `git diff --check` 通过。

**范围说明**　当前透明阴影使用无色透射率乘积，未加入 Fresnel 阴影分配和 Beer-Lambert 吸收。

### 45 · 2026-12-29 · 场景物体显隐与改名

> 场景物体添加显隐功能和 F2 改名功能。

**确认方案**　隐藏对象不参与两个视口的渲染、GLSL 求交、阴影和拾取。隐藏后保留选择状态，Inspector 可恢复显示。Scene 面板提供显隐按钮，Inspector 提供 `Visible` 复选框。名称按类型独立编号并保持唯一。功能范围为 SceneEditor 和 YAML。

**实际改动**　SceneObject 增加名称和可见性字段。新增对象自动命名为 `Sphere 1`、`Plane 1` 等可用名称。Scene 面板支持 Hide/Show，Inspector 支持 Visible。选中对象后按 F2 进入行内编辑，Enter 提交，Esc 取消，重复或空名称拒绝。名称、显隐和相关编辑纳入脏标记、Undo/Redo。Renderer、ComputeRenderer 和拾取逻辑跳过隐藏对象。YAML 写入 `name` 和 `visible`，旧场景缺少字段时使用默认值。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动 3 秒未退出。
- `git diff --check` 通过。

### 49 · 2026-12-29 · 修复反射辅助 FBO 失败导致主视口不可用

> 截图显示 `Viewport framebuffer unavailable`。

**实施**　主视口、平面反射和 Cubemap 使用独立的 FBO 清理路径。辅助 FBO 创建失败时只释放对应纹理、深度缓冲和 FBO，保留主视口颜色纹理。为三个 FBO 显式设置颜色读写附件。Cubemap 面和深度缓冲使用 `min(width, height)` 的正方形尺寸，避免非正方形 Cubemap 不完整。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- 启动窗口截图中主视口正常显示，未出现 `Viewport framebuffer unavailable`。
- `git diff --check` 通过。

**范围说明**　若驱动不支持某个辅助反射 FBO，主视口仍可渲染，对应反射功能会被跳过。

### 47 · 2026-12-29 · OpenGL 平面反射

> 先实现平面反射。

**实施**　栅格 Renderer 为第一个可见且 `reflective > 0` 的平面创建镜像摄像机和反射颜色纹理。反射通道使用独立深度缓冲和帧缓冲，按平面方程裁剪平面背后的物体，并排除反射平面自身。主视口在平面着色时采样反射纹理，按材质 `reflective` 混合局部光照和反射颜色。反射通道关闭二次反射，避免递归。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动和 Shader 初始化检查通过。
- `git diff --check` 通过。

**范围说明**　当前只处理第一个可见的反射平面，多个反射平面之间不会互相反射。实时 GLSL Ray Trace 视口保持原有实现。

### 48 · 2026-12-29 · 单个球体动态 Cubemap 反射

> 先加入单个球体动态 Cubemap。

**实施**　Renderer 为第一个可见且 `reflective > 0` 的球体创建动态 Cubemap。每帧以球心为中心渲染六个 90 度视图，使用独立 Cubemap 帧缓冲和深度缓冲，并排除球体自身。主视口在球体片元中根据世界空间法线计算反射向量，采样 Cubemap，再按 `reflective` 混合局部光照。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动和 OpenGL 资源初始化检查通过。
- `git diff --check` 通过。

**范围说明**　当前只更新第一个反射球体。球体之间不会互相反射，反射球体仍不参与自身 Cubemap。Fresnel 和球体折射暂未加入。

**范围说明**　Chapter11 CPU Ray Trace 暂不读取 `visible` 字段，后续需要时再扩展 CPU 场景对象模型。

### 46 · 2026-12-29 · 优化显隐和改名交互

> 将显隐按钮移到右侧，支持眼睛图标和双击改名。

**实际改动**　Scene 面板每个对象行的显隐控件移到右侧，使用 ImGui 自绘眼睛图标并保留 Hide/Show 工具提示。对象名称支持双击进入编辑。F2、双击均可进入改名，Enter 提交，Esc 取消，失去焦点后仍可用 Esc 退出。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动 3 秒未退出。
- `git diff --check` 通过。

### 50 · 2026-12-29 · DX12 后端代码注释

> 为DX12后端实现添加详细的代码注释，后续实现新功能都这样添加注释。

**分析**　DX12 后端包含 RHI 适配、离屏目标、光栅 PSO、DXR State Object、加速结构、场景缓冲、readback 和 OpenGL 显示桥接。注释应说明数据布局、资源状态、绑定顺序和当前实现范围，便于后续扩展。

**实施**　为 `Dx12Renderer.h/.cpp` 增加分段注释，覆盖 GPU 结构与 HLSL 布局、初始化和清理顺序、适配器与 DXR 特性检测、光栅和 DXR 管线、Shader Table、全局 AABB、对象上传、射线调度、readback 行跨度和 OpenGL 纹理上传。删除临时 DXR 日志，恢复默认 OpenGL 启动，并恢复 DX12 拾取器初始化。后续 SceneEditor 功能继续按代码块说明目的、数据关系和限制。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动 3 秒后保持运行，随后正常结束测试进程。
- 默认后端恢复为 OpenGL，DX12 拾取器初始化路径已恢复。
- `git diff --check` 通过。

**范围说明**　DXR 当前仍使用覆盖场景的单个全局 AABB，命中着色器线性遍历对象缓冲区。DX12 图像通过 CPU readback 后上传到 OpenGL，尚未实现跨 API 纹理共享和独立对象 BVH。

### 51 · 2026-12-29 · 修复视口分栏拖动时刷新闪烁

> 渲染看起来正常，但是视口刷新有问题，拖动中间的视口分栏渲染时隐时现。

**分析**　栅格视口先提交 `ImGui::Image`，之后才调用 `rasterBackend_->Render()`。分栏拖动会让后端每帧重建尺寸相关纹理，Image 在本帧渲染前读取新纹理，导致空白或上一帧内容。Ray Trace 视口原本先渲染再显示，因此表现不同。

**实施**　栅格视口改为先执行后端渲染，再提交 `ImGui::Image`，最后处理悬停输入并绘制灯光标记、Gizmo 和 FPS 覆盖层。没有改变后端资源或分栏布局逻辑。输入沿用原有顺序，渲染结果最多延后一帧反映输入。

**验证**

- SceneEditor Release 构建通过，0 个警告、0 个错误。
- SceneEditor 启动 3 秒保持运行。
- 最大化窗口中自动拖动中间分隔条后，两个视口持续显示背景和网格，没有出现空白帧。
- `git diff --check` 通过。

**范围说明**　分栏缩到小于最小视口尺寸时仍会跳过该视口渲染，这是现有保护逻辑。自动拖动测试使用空场景，未覆盖复杂反射场景的长时间拖动。

### 52 · 2026-12-29 · 修复 DX12 光栅视口只显示背景

> DX12光栅化只显示背景色，但是场景中的物体虽然没有绘制，但是能够被选中

**分析**　CPU 拾取复用正常，readback 也已修复，问题位于 DX12 图形 PSO。`D3D12_GRAPHICS_PIPELINE_STATE_DESC` 使用零初始化，`SampleMask` 保持为 0，导致所有光栅样本被屏蔽，最终只剩清屏色。

**实施**　将 `SampleMask` 设置为 `D3D12_DEFAULT_SAMPLE_MASK`。光栅顶点着色器补充 OpenGL 到 D3D12 的 Y、Z 裁剪空间转换。像素着色器恢复选中高亮。DX12 后端选择保持左侧为光栅，DXR 仅用于右侧光追视口。

**验证**

- Release 和 Debug x64 构建通过，0 个警告、0 个错误。
- Display 2 上的 DX12 后端独立纹理测试通过。球体和平面均产生像素，不再只有 CornflowerBlue。
- 513x395、384x512 和 512x512 三种尺寸均通过 CPU 拾取对照，最多一个边界采样差异。
- `git diff --check` 通过。

**遗留问题**　未在桌面窗口上完成手工拖动分栏验证。独立纹理测试覆盖了渲染输出和拾取几何的一致性。

### 53 · 2026-12-29 · 为 DX12 Raster 添加 Checker Pattern

> DX12 Raster没有渲染出Checker

**分析**　DX12 光栅像素着色器此前只读取对象颜色，没有读取 `SurfacePattern`。GLSL 路径会把世界命中点还原到对象空间，再应用 Pattern 的逆变换和 Checker 单元判断。

**实施**　扩展 DX12 光栅根常量到 64 DWORD。顶点着色器传递对象空间坐标，像素着色器接收三个逆 Pattern 矩阵行，按平面规则固定对象空间 y，并计算 Checker 的 A/B 颜色。Pattern B 复用灯光、强度和观察点常量未使用的 w 分量，保留现有根常量布局。非 Checker Pattern 继续使用对象颜色。

**验证**

- Release x64 构建通过，0 个警告、0 个错误。
- Display 2 的 DX12 后端独立纹理测试显示 Checker，覆盖默认变换和 `scale = [0.05, 1, 0.05]` 场景。
- 编辑器启动 3 秒保持运行，随后正常退出。
- `git diff --check` 通过。

**范围说明**　本次只补齐 DX12 Raster 的 Checker。Stripe、Gradient、Ring 和 Perlin 仍由 OpenGL/GLSL 路径处理。

### 54 · 2026-12-29 · 补齐 DX12 Pattern 和 DXR 折射

> DXR没有支持Pattern。DX12 Raster需要支持其他Pattern。DXR的折射没有效果

**分析**　DXR 对象缓冲只保存基础颜色，光栅路径此前只支持 Checker。DXR 的折射使用单次 `TraceSurface`，没有递归路径，也没有区分进入和离开介质，因此透明材质无法穿过物体继续求交。

**实施**　光栅路径改用每对象 512 字节常量缓冲，支持 Stripe、Gradient、Ring 和 Checker 的颜色、对象空间坐标、Pattern 逆变换和正变换。DXR 对象缓冲同步保存相同 Pattern 数据，并在手动求交后的直接光照中采样 Pattern。DXR 反射和折射改为固定路径队列，加入介质 IOR、Schlick 反射率、全反射判断和 4 层路径深度限制。

**验证**

- Release x64 构建通过，0 个警告、0 个错误。
- Display 2 独立测试覆盖 Stripe、Gradient、Ring、Checker。DX12 Raster 和 DXR 输出哈希一致。
- 透明球体前后图像有 7087 个像素变化，折射路径已穿过球体继续命中平面。
- DXR Shader 运行时编译通过。
- `git diff --check` 通过。

**范围说明**　四种 Pattern 已接入两条 DX12 路径。Perlin 噪声参数仍未在 DX12 Shader 中实现。DXR 仍使用全局 AABB 加线性对象遍历。

### 55 · 2026-12-29 · 补全 DX12/DXR Perlin Noise

> 补全DX12/DXR后端的Perlin Noise实现，自己进行测试验收，待我确认截图没有问题之后再进行提交。

**分析**　DX12 Raster 的 `PerlinPoint` 为空实现，DXR 完全没有应用 Perlin 位移。两条路径已有相同的 `SurfacePattern` 数据，但缺少固定排列表、Fade、梯度和三轴偏移采样。

**实施**　将 Chapter10 使用的 256 项排列表和经典 Perlin 计算移植到 Raster HLSL 与 DXR HLSL。保留 `enabled`、`strength` 和 `frequency` 参数，使用 z 偏移 151、160 生成三轴扰动，并在 Stripe、Ring、Checker 和 Gradient 的对应 Pattern 坐标阶段应用。同步修正 DX12 PatternType 从枚举值到 Shader 分支值的映射。

**验证**

- Release x64 构建通过，0 个警告、0 个错误。
- OpenGL、DX12 Raster、DXR 的 Stripe、Gradient、Ring、Checker 输出逐像素一致。
- Perlin Checker 强度 0.2 和 Gradient 强度 0.8 在三条路径上逐像素一致。
- Perlin 开关差异像素数：Checker 63762，Gradient 151315。
- DX12 Raster 和 DXR 运行时 Shader 编译通过。
- 对比截图暂存于 `E:/Temp/User/SceneRaster-c0be5ad98d2a441abe61f582903a9afa/Perlin_0.2.png` 和 `Perlin_0.8.png`，等待确认后再提交。

**范围说明**　本次未提交或推送。DXR 仍使用全局 AABB 加线性对象遍历，Perlin 采样使用单个固定频率层。

### 56 · 2026-12-30 · 首版 PBR 支持方案确认

> 为两个 API 的渲染路径，包括 CPU Ray Tracer 添加 PBR 支持。用户要求将 AO、Emission、IBL/HDRI 纳入备忘，其他按建议实施。

**前期分析**　当前 OpenGL Raster、OpenGL GLSL Compute Ray Trace、DX12 Raster、DXR 和 CPU Ray Tracer 均使用 Phong 参数。SceneEditor 与 CPU 材质字段需要同步，才能让同一 YAML 场景在各路径保持一致。用户确认首版采用 Cook-Torrance GGX、Schlick Fresnel、Smith 几何项，保留旧 Phong 行为并通过开关选择。

**实施方案**

- 增加 `pbrEnabled`、`metallic`、`roughness`，默认关闭。`baseColor` 复用现有 Color。
- 使用现有 Point Light 计算直接光，沿用现有阴影、反射和折射流程。
- SceneEditor Inspector 增加 PBR 控件，YAML 保存和加载新字段。
- CPU Chapter7~Chapter11 共用 Material/Lighting 实现，场景加载器同步读取字段。
- OpenGL、DX12 Raster、DXR 传递相同材质字段和光照参数，使用同一 PBR 公式。
- 首版暂不实现 AO、Emission、IBL、HDRI 和纹理贴图。它们作为后续扩展项保留。

**后续备忘**　添加 AO、Emission 参数项，并加入 IBL/HDRI 支持。实现后需提醒用户确认环境光和发光项的语义、范围及资源格式。

**验证计划**　构建 CPU 章节和 SceneEditor，运行材质单元测试，使用同一场景对比五条渲染路径的基础材质、金属、粗糙度边界和阴影结果。

### 57 · 2026-12-30 · 首版 PBR 实施与验收

**实际改动**

- CPU `Material` 增加 PBR 开关、metallic、roughness，并修正复制构造和赋值运算符。
- Chapter6 增加 Cook-Torrance GGX、Schlick Fresnel 和 Smith 几何项。Chapter7、Chapter9 加载器读取新字段，Chapter10/11 复用 Chapter9 加载器。
- SceneEditor 材质、撤销快照、脏状态比较、Inspector 和 YAML 同步增加 PBR 字段。
- OpenGL Raster、GLSL Compute、DX12 Raster、DXR 同步传递 PBR 字段。DX12 结构保持 16 字节对齐，Shader 字段顺序与 CPU 结构一致。
- PBR 默认关闭，旧 Phong 场景保持原行为。首版只使用 Point Light 直接光，保留现有阴影、反射和折射。
- `AGENTS.md` 增加五条渲染路径截图验收要求。

**验证**

- VS18 Release x64 全解决方案构建通过，0 警告、0 错误。
- CPU PBR 场景与 Phong 对照输出不同。PBR 输出 `E:/Temp/User/pbr2.ppm`，对照输出 `E:/Temp/User/phong2.ppm`，SHA-256 不同。
- CPU PBR 预览图 `E:/Temp/User/pbr-cpu.png`。
- GLSL 顶点、片元和 Compute 源码通过 `glslangValidator` 语法检查。
- DX12 Raster VS/PS 和 DXR Library 源码通过 Windows SDK `dxc.exe` 编译。
- SceneEditor OpenGL、DX12 Raster、DXR 分别截图并确认渲染视口有效，截图保存于 `E:/Temp/User/pbr-opengl.png`、`pbr-dx12-raster.png`、`pbr-dxr.png`。三张全窗口截图哈希相同，默认场景 PBR 开关为关闭，所以保持原 Phong 输出。独立编译检查确认三种后端的 PBR Shader 可编译。
- `git diff --check` 通过。

**遗留备忘**　后续加入 AO、Emission 参数项和 IBL/HDRI。实现前提醒用户确认 AO 的遮蔽来源、Emission 的颜色和强度、IBL/HDRI 资源格式及采样策略。

### 58 · 2026-12-30 · 立方体与 Cornell Box 任务方案

> 用户要求三个任务从 `main` 派生。任务 1 先加入解析立方体和 `+ Cube` 按钮，三角形留给 OBJ/glTF 任务。BLAS 和面光源纳入后续备忘。

**库选择依据**

- OBJ 在 `fast_obj` 与 `tinyobjloader` 中选择 `fast_obj`。它是 C 实现，解析路径短，内存开销低，直接提供索引数据和材质槽，适合当前无纹理需求。`tinyobjloader` 接口更方便、容错更好，但转换和分配开销较高。
- glTF 在 `cgltf` 与 `tinygltf` 中选择 `cgltf`。它是轻量 C 单头文件，支持 glTF/GLB、节点层级和 PBR 因子，适合当前只读取常量材质的范围。`tinygltf` 更易用，但依赖和内存开销更高。

**任务 1 实施方案**

- CPU 增加 `Cube` Shape，使用 [-1, 1] slab 解析求交和面法线。
- SceneEditor 增加 Cube 类型、`+ Cube` 按钮、立方体网格光栅绘制、CPU 拾取、YAML 读写。
- GLSL Compute 和 DXR 增加 Cube slab 求交。DX12 Raster 与 OpenGL Raster 使用同一单位立方体网格。
- Cornell Box 使用立方体墙体、两个立方体和球体，光源先复用顶置 Point Light。
- 每条路径使用同一场景验证背景、墙体、立方体、球体、阴影、反射和材质参数。

**后续备忘**

- 引入 DXR 硬件 BLAS/TLAS，替换当前全局 AABB 和线性对象遍历，需同步设计对象索引、资源生命周期和更新策略。
- 引入矩形面光源，需定义光源实体、采样数量、阴影策略和 CPU/GLSL/DXR/DX12 一致性。

**范围说明**　本任务不加入三角形求交、OBJ、glTF、纹理和面光源。OBJ/glTF 任务共用后续三角形网格路径。

### 59 · 2026-12-30 · 立方体首版实现

**实际改动**　`Cube` 使用局部空间 [-1, 1] 的 slab 求交和最大轴面法线。SceneEditor 增加 Cube 类型、`+ Cube` 按钮、单位立方体网格、拾取逻辑和 YAML `type: cube` 读写。OpenGL Raster、GLSL Compute、DX12 Raster 与 DXR 均加入立方体路径。Chapter7 与 Chapter9 场景加载器支持 cube。新增 `SceneEditor/cornell_box.yaml`，包含五面墙、两个立方体和一个球体。

**验证**　VS18 Release 构建通过，SceneEditor、Chapter5、Chapter7、Chapter9 和 Chapter11 均成功生成。Chapter5 RunTest 通过 112 条断言，Chapter9 RunTest 通过 20 条断言。Chapter7、Chapter9、Chapter11 使用 Cornell Box 完成 CPU 渲染并正常退出。GLSL 与 HLSL Shader 分别通过 `glslangValidator` 和 `dxc` 编译。窗口截图已保存到 `E:/Temp/User/SceneEditor-cornell-window2.png`，当前捕获工具位于 Display 1，SceneEditor 窗口在另一显示器，截图未覆盖编辑器内容。

### 60 · 2026-12-30 · PBR 材质预设

> PBR已初步验证，进一步优化，预定义几个常见介质的PBR材质供选择，比如钢铁，铜，玻璃，木头，塑料，石头等等。

**分析与确认**　用户确认在当前 PBR 分支加入六种预设。Inspector 应用时启用 PBR，关闭 Pattern 并保留其设置。一次撤销恢复原材质。玻璃沿用现有折射，YAML 沿用材质字段。

**实施**　新增 PBR preset 下拉框和 pbr_presets.yaml 对照场景。预设直接写入线性 RGB、金属度、粗糙度与光学参数。实机对照发现 CPU 和 GLSL 将全量表面光照加到玻璃透射上。两条路径的 PBR 表面改用反射和透射后的剩余权重，Phong 行为不变。

**验证**　SceneEditor 与 Chapter11 Release 构建通过。Chapter8 RunTest 通过 15 条断言。验证了六种预设参数、Pattern 设置、YAML 往返，以及 Inspector 选择铜后一次撤销和重做。RTX 2060 上分别捕获 OpenGL Raster、GLSL Compute、DX12 Raster 和 DXR，再与 Chapter11 CPU 输出对照。三条光追路径均显示棋盘格折射。验收图保存在 E:/Temp/User/RTC-pbr-presets/pbr-presets.png，菜单图为同目录的 editor-menu.png。

**限制**　关闭的 Pattern 设置保留在编辑会话和历史中，沿用现有 YAML 行为，关闭时不写盘。DXR 仍使用现有线性输出，截图偏暗。两条光栅路径沿用现有玻璃预览。AO、Emission、IBL/HDRI 保留待办。

### 61 · 2026-12-30 · 修复反射纹理重复增亮

> 先修掉 Cubemap 的重复增亮

**分析与实施**　OpenGL Raster 的反射纹理已包含场景光照。将灯光强度乘法移到平面和 Cubemap 反射混合前，仅作用于局部着色。折射和输出伽马保持原样。

**验证**　Release x64 构建通过。RTX 2060 使用六材质场景的固定副本复验，球体与平面反射的背景采样均从 RGB (228, 255, 255) 恢复到 (167, 200, 247)。无反射区域、GLSL Compute、DX12 Raster 和 DXR 对照图不变。对比图位于 E:/Temp/User/RTC-cubemap-light/cubemap-before-after.png。

**范围**　未添加光栅折射。保留正在运行的编辑器，验证版输出到 E:/Temp/User/RTC-cubemap-light/bin。

### 62 · 2026-12-30 · 同步 PBR 预设选中状态

> 目前选择预设之后只会应用预设，但是菜单项没有同步选中

**分析与实施**　下拉框原先固定显示占位文字。现在按当前材质匹配预设，显示名称并高亮对应项。PBR 参数不匹配时显示 Custom。手动编辑、撤销和 YAML 加载后按同一规则更新，无需保存预设名称。

**验证**　Release x64 构建通过。UI 探针验证选择铜、撤销、重做和重新展开后的高亮，并通过 YAML 加载核对六种预设。测试图位于 E:/Temp/User/RTC-preset-selection/preset-selected.png。
### 63 · 2026-12-30 · 修复 Cornell Box 光追白线与亮度

> 1.GLSL渲染有道白线
> 2.DXR渲染偏暗

**分析**　奇数高度的中心行可产生方向分量为零的射线，原立方体求交直接取倒数。DXR 将线性颜色直接写入显示纹理，缺少 GLSL 写入时使用的伽马编码。

**实施**　GLSL 与 DXR 逐轴求立方体交集，平行射线仅判断起点是否在该轴范围内。DXR 在线性空间累加完成后应用 2.2 伽马。

**验证**　Release x64 构建通过。RTX 2060 离屏测试覆盖 1045×1277、1045×1278 和 1280×720。1045×1277 的 GLSL 中心行异常亮点由 315 个降至 0。纵向视口的五处 DXR 采样与 GLSL 一致。两条光栅路径的输出逐像素无变化。对比图位于 `E:/Temp/User/RTC-cornell-ray/cornell-before-after.png`。

**范围**　CPU 路径未修改或重测。DXR 横屏视角差异未处理。修复版单独输出，未覆盖原程序，未提交。

### 64 · 2026-12-30 · 视口显示渲染路径

> 能否在切换渲染路径的时候在视口上用文本标注当前视口是什么路径
> 确认实施

**分析**　工具栏切换项表示两路后端组合，两个视口实际分别运行不同路径。标签需按各自实际路径生成。

**实施**　扩展现有左上角 FPS 浮层，在路径名旁显示帧率。光栅视口显示 OpenGL Raster 或 DX12 Raster。光追视口显示 GLSL Compute 或 DXR。文本随已应用的后端状态更新。

**验证**　Release x64 构建通过，0 个错误，1 个 MSB8029 临时输出目录警告。启动和关闭正常。OpenGL + GLSL 组合截图确认两个标签和 FPS 正常，截图位于 `E:/Temp/User/SceneEditor-PathOverlay/viewport-paths.png`。另两组标签由已应用的后端枚举映射。

**范围**　保留现有 FPS 计算与布局。

### 65 · 2026-12-30 · OBJ 模型与三角形求交

**实施**　从 `main` 创建 `obj-import` 分支并加入 `fast_obj` Git 子模块。SceneEditor 增加 OBJ 文件按钮、`Mesh` 对象、YAML `type: obj` 和模型材质读取。OpenGL Raster、GLSL Compute、DX12 Raster 与 DXR 增加 OBJ 三角形数据路径。CPU `Triangle` 使用 Möller–Trumbore 求交，Chapter7、Chapter9 和 Chapter11 加载器支持 OBJ/MTL 的基础颜色、环境、镜面、光泽、透明度和折射率。

**测试资源**　新增 `SceneEditor/models/cube.obj`、`cube.mtl` 和 `obj_scene.yaml`。OBJ 场景可由 Chapter7、Chapter9、Chapter11 加载并渲染。

**验证**　SceneEditor、Chapter5、Chapter7、Chapter9、Chapter11 Release 构建通过。Chapter5 RunTest 通过 109 条断言，Chapter9 RunTest 通过 24 条断言。Chapter7、Chapter9、Chapter11 OBJ 场景渲染正常退出。GLSL 与 HLSL Shader 编译通过。SceneEditor 启动保持运行。

**限制**　当前 SceneEditor 将 OBJ 作为单个 Mesh 对象，使用第一个 MTL 材质，CPU 加载器按面读取材质。纹理、平滑组和切线未加入。DXR 继续使用全局 AABB 和线性对象遍历。

### 66 · 2026-12-30 · 初始化 OBJ 依赖

> obj分支编译找不到fast_obj

**分析与处理**　obj-import 已登记 fast_obj 子模块，但本地未初始化，头文件缺失。执行 git submodule update --init --recursive -- ThirdParty/fast_obj，检出分支锁定版本 d620667f10a548dee94dbc8c144bb22f79162176。无需修改包含路径或源代码。

**验证**　VS18 Release x64 全解决方案构建通过，0 个警告、0 个错误。日志位于 E:/Temp/User/obj-import-release.log。本次未进行运行或渲染验收，未提交。

### 67 · 2026-12-30 · 修复新建场景后的 OBJ 网格缓存

> 加载cube.obj，New Scene，Discard，之后再加载cornell_box.obj，会出问题

**分析**　New Scene 将对象 ID 重置为 1，OpenGL Raster 与 DX12 Raster 仍按旧 ID 命中 GPU 网格。GLSL 与 DXR 每帧读取当前三角形，所以出现视口不一致。

**实施**　两条光栅路径清理已删除或非 Mesh 对象的缓存，并记录模型路径。相同 ID 的模型路径变化时释放旧资源并重建网格。未改动场景 ID、材质或光追算法。

**验证**　Release x64 全解决方案构建通过。RTX 2060 离屏探针先复现两条光栅路径失败，再验证修复后四条 GPU 路径的新建空场景后导入、直接替换模型、重复帧、快照恢复及删除恢复。两条光栅与独立首次加载参考图的差异由各 100906 像素降至 0，GLSL/DXR 输出无变化。比较图位于 E:/Temp/User/RTC-obj-cache/obj-cache-before-after.png，探针同目录。测试将 Cornell 模型缩放为 0.01 并调整测试相机以完整取景，未修改原模型和默认导入变换。

**边界**　未手动操作 New Scene/Discard 对话框，探针复现其场景重置与渲染过程。CPU 路径未修改或重测。未提交或推送，原有本地改动保留。

### 68 · 2026-12-30 · 排查缩放后的 Cornell Box 黑色区域

> 用户提供 codex-clipboard-088e7779-574a-4380-8a7b-4aedfdc0210f.png，Scale 三轴为 0.001，光追内部全黑。

**分析**　排除了缩放未应用和背面剔除差异。模型缩放后尺寸约 0.56，默认点光源 (-6, 9, 6) 位于盒外，被顶板与墙壁遮挡。材质 Ambient 为 0。光栅无阴影，光追有阴影，因而内部显示不同。

**验证**　RTX 2060 离屏测试在相同模型、0.001 缩放和固定相机下复现差异。仅将测试灯光移至 (0.278, 0.50, 0.278)，GLSL 内部恢复可见，变化 69203 像素。对比图位于 E:/Temp/User/RTC-obj-cache/cornell-light-comparison.png。四条 GPU 路径的加载顺序回归仍通过。

**发现与边界**　模型引用 cornell_box.mtl，但同目录缺少该文件。SceneEditor 当前仍将整个 OBJ 使用首个材质。未修改源代码、用户场景、模型或灯光设置，未提交。

### 69 · 2026-12-30 · 合并 OBJ 到主干

> 推送目前的成果，然后合并到main

**方案与实施**　先提交并推送 obj-import 的缓存修复，再以合并提交整合到 main。保留 PBR、材质预设、解析立方体、路径标签和 OBJ 三角形。GPU 类型编号区分 Cube 与 Mesh。合并 CPU 加载器的立方体分支、OBJ 分支和 PBR 字段。初始化 Mesh 拾取的未命中距离，避免读取未初始化值。保留双方开发记录，OBJ 记录续编为 65～68。cube.obj 原先被全局 *.obj 忽略，本次明确加入测试资源。

**验证**　VS18 Release x64 全解决方案构建通过。Chapter5～11 RunTest 全通过，共 156 用例、390 断言，其中新增 OBJ 三角形和解析立方体的 PBR 联合加载检查。RTX 2060 四条 GPU 路径通过网格缓存重置、模型替换、快照恢复及删除恢复检查。六预设、Pattern 保留、YAML 往返检查通过。混合场景验证 Plane、Cube、Mesh、Sphere、PBR、立方体和网格拾取及拾取未命中。立方体 Cornell 场景在三种分辨率、四条 GPU 路径的输出与合并前逐像素一致。Chapter11 完成 OBJ、立方体 Cornell、PBR 预设和混合场景的 320×240 CPU 渲染；Chapter7 完成不含平面的混合场景渲染。

**验收与边界**　五路径离屏对比图位于 E:/Temp/User/RTC-obj-merge/merged-five-paths.png，探针及其他输出在同目录。保留原有横屏视角差异、光栅无阴影及 CPU OBJ 优先采用 MTL 参数的行为，尚未实现五路径逐像素一致。未手动操作确认框。原有本地场景、IDE 状态与 cgltf 目录不提交，暂存副本保留。

### 70 · 2026-12-30 · glTF 分支原始实施记录

> 回到主干创建 gltf-import 分支，添加 glTF 文件支持和三角形求交。

**分析**　使用 cgltf 解析 glTF 2.0，复用四条 GPU 路径和 CPU Triangle。当前范围支持节点层级变换、POSITION、NORMAL、索引、多个 primitive 和 PBR 基础材质，不加入纹理、动画、skin、morph。

**实施**　新增 ThirdParty/cgltf 子模块和 ModelImport 共享加载模块。模型部件使用不可变几何数据，SceneEditor 的 YAML 保存 model 与 part，加载时恢复部件和材质。CPU Chapter7、Chapter9、Chapter11 将部件拆为 Triangle。OpenGL Raster、GLSL Compute、DX12 Raster、DXR 复用 Mesh 三角形路径。新增 SceneEditor/models/cube.gltf 和 gltf_scene.yaml。DXR 视场计算与显示输出保持路径一致。

**验证**

- Release 构建通过：SceneEditor、Chapter5、Chapter7、Chapter9、Chapter10、Chapter11。
- RunTest 通过：Chapter5 109 条断言，Chapter9 25 条断言。
- glTF CPU 场景运行并输出 PPM。
- SceneEditor YAML 保存后重新加载，部件数和颜色保持。
- GPU 探针在 NVIDIA RTX 2060 上完成 OpenGL、GLSL、DX12 Raster、DXR 渲染。
- 验收图：E:/Temp/User/RTC-validation-1230/gltf-after.png。

**限制**　未加入纹理和法线贴图。DXR 仍使用全局 AABB 与线性对象遍历。GLSL/DXR 探针的选取坐标验证仍需在编辑器交互中复核。


### 71 · 2026-12-30 · 合并 glTF 并补齐 DX12 辅助网格

> 把gltf分支合入main，并且DX12后端场景中没有网格
>
> 确认“网格”指缺少 OpenGL 视口中的地面辅助网格线。

**方案**　以合并提交整合 gltf-import，保留 OBJ、解析 Cube、PBR、预设、路径标签及缓存修复。仅 DX12 Raster 增加辅助网格，光追路径不显示。

**实施**　保留 OBJ 数组与 glTF 共享不可变部件，缓存同时核对路径和部件来源。YAML 区分 obj/gltf 并保存相对路径、part 和材质覆盖。glTF 金属度、粗糙度传入现有 PBR，CPU 保留显式 YAML 覆盖。修正带引号模型路径读取，保留分支中的 Chapter7 编辑器相机适配和 DXR 长边 FOV 修复。

DX12 网格复用平面几何与常量布局，eye.w 标记网格绘制。单独 PSO 禁止深度写入，先画网格再画对象。范围、世界空间单位刻度、轴色、导数线宽和距离淡出沿用 OpenGL。网格不进入场景、YAML、拾取或光追。

**验证**　VS18 Release x64 全解决方案通过。Chapter5～11 RunTest 共 158 用例、408 断言通过，新增 glTF PBR 读取、part 选择、带引号路径及 YAML 材质覆盖检查。RTX 2060 四条 GPU 路径通过混合 Sphere/Cube/OBJ/glTF 渲染、重复帧、同 ID 同路径切换部件、新建后导入、重新加载、删除恢复和尺寸恢复。两条光栅路径通过 glTF 拾取与未命中检查。OBJ 缓存、六预设、Pattern 保留、快照与 YAML 往返回归通过。Chapter7 和 Chapter11 均输出 480×360 混合场景 PPM。

**出图**　E:/Temp/User/RTC-gltf-merge/five-paths.png 为四 GPU 与 CPU 对比，grid-parity.png 验证网格及下方物体不被网格遮挡，均已目视检查。空场景网格 GL/DX12 最大通道差 1/255，平均差 0.00179/255。探针、日志与原始 PPM 同目录。

**边界**　Windows 界面自动化包 @oai/sky 缺失，未操作编辑器文件对话框或工具栏。glTF 沿用无纹理、无动画范围，DXR 仍使用全局 AABB 与线性遍历。CPU OBJ 沿用 MTL 优先。原有场景、Test.yaml、IDE 状态不提交，合并前备份保留。


#### 71.1 · 只读几何访问复核

复核发现 OBJ 可写访问器与 glTF 只读访问器重载返回不同数组。改为 SetObj 负责 OBJ 导入，所有 MeshPositions/MeshNormals/MeshIndices 统一只读，不改变字段可见性。探针补充非 const 对象读取 glTF 顶点检查。Release、四 GPU 与 OBJ 缓存回归通过，自制 GLB 与 glTF 的几何和材质一致。已有 CPU 与章节测试不受影响。


### 72 · 2026-12-30 · 添加模型导入菜单

> +OBJ和+GLTF按钮能加个File->Import菜单项吗
>
> 确认保留工具栏按钮，并新增 `File > Import > OBJ...` 与 `glTF...`。

在编辑器主窗口增加菜单栏，菜单项复用原有 Windows 文件选择器和 OBJ/glTF 加载逻辑。工具栏保持不变。

**验证**　Release x64 全解决方案构建通过。未操作文件选择器，Computer Use 组件不可用。


### 73 · 2026-12-30 · 补齐 File 场景操作

> 菜单项也新增上面的按钮

在 File 菜单加入 New Scene、Open Scene、Save、Save As，快捷键标注与现有 Ctrl+S / Ctrl+Shift+S 一致。调用现有处理函数，因此未保存提示、打开和保存行为保持不变。工具栏及 Import 子菜单保留。

**验证**　VS18 Release x64 全解决方案构建通过。未进行界面点击验收。

### 74 · 2026-12-30 · 外置 Shader 与 Debug 热重载

> 现在 shader 文件是内嵌在源码中的，更符合现代游戏引擎渲染器的做法是什么，给出建议
>
> 先实现1,2步，将第3步列入备忘。

**范围**　四种 GPU 路径从 exe 旁 `Shaders` 加载源码。Debug 文件变化后编译候选管线，成功替换，失败保留旧管线。DX12 Raster 使用 DXC / SM6。MSBuild 复制 Shader 文件。

**实施**　GL Raster、GLSL Compute、DX12 Raster 和 DXR 源码移至 `SceneEditor/Shaders`。新增 exe 相对路径加载器。GL 与 DXC 均使用候选程序或状态对象，成功后再交换。移除未再使用的 `d3dcompiler.lib`。

**验证**　VS18 Debug x64 和 Release x64 SceneEditor 构建、Release 全解决方案构建通过。Chapter1～11 的 11 套 RunTest 全通过。RTX 2060 离屏探针验证四种 GPU 路径读取外置源码并渲染。目视检查发现 Compute 重建时漏设 `uResolution`，现已补回。Debug 探针对四条路径分别注入编译错误、确认旧管线继续输出，再恢复源码并确认重载成功。解决方案 RunTest 构建因 SceneEditor 未配置 RunTest 映射而失败，章节测试已单独运行通过。

**备忘**　发布阶段预编译 Shader，并加入编译缓存。

#### 74.1 · 修正 Compute 工作组尺寸

复核发现外置 Shader 后未再读取 GLSL 实际工作组尺寸，默认值为 1×1，导致每像素多派发 64 倍 invocation。恢复 `GL_COMPUTE_WORK_GROUP_SIZE` 查询。相同 360×560 基准由约 250 ms 降至 7.37 ms/帧；PBR 分支为 6.53 ms/帧。Debug/Release 构建通过。

#### 74.2 · 提交验收

> 推送完成的部分

Release 全解决方案复建通过。四 GPU 与 CPU 出图已目视复核，图像保存在 `E:/Temp/User/RTC-gltf-merge/external-shaders-five-paths.png`。提交包含外置 Shader、Debug 热重载、DXC/SM6 和 Compute 工作组修复。原有场景与 IDE 文件不提交。

### 76 · 2026-12-31 · Vulkan、IBL 与 Runtime 分阶段方案

> 计划有变，先实现 Vulkan 后端，验证后在三个图形 API 一次性实现 IBL/HDRI，并添加只读 Runtime。
>
> 确认 Vulkan Raster、Compute 和硬件 Ray Tracing；Raster 覆盖现有 OpenGL/DX12 光栅功能并集；通过 readback 接入 OpenGL ImGui；IBL 覆盖 Raster 与光追视口。Runtime 无参数启动默认场景，列出全部路径，只提供相机导航。
>
> 三项任务分别创建新分支，按顺序继承。

**分支**　`feature/vulkan-renderer` 从 `main` 建立。全部 Vulkan 路径和场景比较通过后，`feature/raster-ibl` 从 Vulkan 分支建立并覆盖 OpenGL/Vulkan/DX12 的 Raster 与 Compute/DXR 光追视口。IBL 完成后，`feature/scene-runtime` 从 IBL 分支建立，提供只读场景展示程序。现有点光源阴影分支保持独立，双方验收后再讨论合并。

**Runtime 决策**　无命令行场景参数时加载默认场景。支持所有 Raster、Compute 和硬件光追路径，保留相机导航，不开放场景编辑。

**验收方向**　RTX 2060 与 VS18 / Vulkan SDK 1.4.363.0。对照当前 GL/DX12/DXR 的对象、PBR、Pattern/Perlin、光照、反射/折射和点光源阴影。逐路径构建、离屏出图和场景切换回归，后续再恢复已暂存的 IBL 工作到继承分支。

**进度**　Vulkan 源码接入已开始，当前仅完成离屏后端骨架。

#### 76.1 · Vulkan 后端骨架

**实际改动**　新增 Vulkan instance/device、队列、命令缓冲、离屏颜色与深度目标、GPU 到 CPU readback，再上传到现有 OpenGL ImGui 纹理。后端选择已加入界面。Vulkan Compute 与 Ray Tracing 仍未实现，Raster 目前只清屏，尚未绘制场景。

**验证**　VS18 Release x64 全量重建通过。尚无场景渲染或 Vulkan GPU 路径验收。

### 77 · 2026-12-31 · Vulkan Raster 与 Compute 首轮实现

**实际改动**　Vulkan Raster 加入球体、平面、立方体和 OBJ/glTF 三角网格绘制，含 Phong、GGX PBR、四种 Pattern、Perlin、选择高亮和地面辅助网格。Vulkan Compute 复用现有 GLSL 光追求交与材质实现，接入场景 SSBO、输出存储图像和 readback。两条路径均复用 SceneEditor 相机、灯光和显隐状态。加入 `--vulkan-raster-smoke`、`--vulkan-compute-smoke` 离屏测试入口。

**验证**　VS18 Debug 与 Release x64 构建通过。RTX 2060 上对 Cornell Box、PBR/Pattern、Perlin、OBJ 和 glTF 场景运行 Raster 与 Compute smoke test，测试覆盖尺寸缩放、重复派发和中心拾取。Khronos Validation Layer 未报告 VUID。与 OpenGL Raster 的 RGB 平均绝对差为 Cornell 0.17、PBR/Pattern 2.34、Perlin 2.35。Compute 对照为 Cornell 0.025、Perlin 0.000。对照图保存在 `E:/Temp/User/compare-gl-pbr.ppm`、`E:/Temp/User/compare-vk-pbr.ppm`、`E:/Temp/User/compare-gl-perlin-cs.ppm` 和 `E:/Temp/User/compare-vk-perlin-cs.ppm`。

**未完成**　Vulkan 硬件 Ray Tracing、点光源阴影、平面反射与动态 Cubemap 尚未实现，Ray Tracing 下拉项暂时禁用。Raster 仍需与 DX12 做场景对照，Compute 尚需 DXR 与 CPU 对照。

### 78 · 2026-12-31 · Vulkan 硬件光追与光栅补齐

> 继续完成 Vulkan 硬件 Ray Tracing、Raster 点光源阴影、平面反射和动态 Cubemap

**方案**　使用 KHR Ray Tracing Pipeline、程序化 AABB BLAS/TLAS 与 SBT。球体、平面、立方体保留解析求交，网格沿用三角形求交。Raster 增加六面点光源距离图、镜像相机反射和单球动态 Cubemap，辅助通道使用线性颜色。沿用 readback。完成后做验证层、尺寸变化与场景对比。

**实际改动**　新增 `VulkanRayTracing.cpp` 与 `VulkanRaster.cpp`。硬件路径使用 KHR RT Pipeline、SBT、程序化 AABB BLAS/TLAS 和 `vkCmdTraceRaysKHR`，缓存未变化的 AABB。球、有限平面和立方体解析求交，网格在对象 AABB 内遍历三角形。Compute 与硬件 RT 共享求交和着色文件。Raster 增加 1024² 六面点光源距离图、3×3 PCF、镜像相机平面反射和单球六面动态 Cubemap。反射捕获使用线性颜色，主视图合成后执行一次 gamma。独立描述符隔离读写附件，动态 UBO 随 draw 数扩容。启用硬件 RT 下拉项并显示对应视口标签，补齐 VS 文件筛选器。

**验证**　VS18 Release x64 全解决方案、SceneEditor Debug x64 构建通过。RTX 2060 上，Debug/Release 的 `--vulkan-regression` 均通过，Khronos 验证层和同步验证未报告错误。320×240 回归覆盖 Cornell、PBR、OBJ/glTF、非均匀及负缩放、显隐、删除、空场景重载、灯光移动、折射、四种带 Perlin 的 Pattern、捕获更新和 Cubemap 六面方向。硬件 RT 对 Compute 的 RGB MAE 为 Cornell 0.0297613，其余场景不超过 0.0000218，范围 0～255。关闭平面反射、球反射、点光源阴影分别改变 32114、3140、1508 像素。排除直接几何与阴影变化后，移动源物体仍使平面反射、球反射分别改变 4428、337 像素。OpenGL Raster/Compute、DX12 Raster/DXR、Vulkan Raster/Compute/RT 七条路径均完成离屏出图、缩放重建与重复派发，Raster 另测中心拾取。已目视复核对比图。

**复现**　在仓库根执行 `x64/Release/SceneEditor.exe --vulkan-regression E:/Temp/User/vulkan78-regression`。单路径使用 `--vulkan-raster-smoke`、`--vulkan-compute-smoke`、`--vulkan-rt-smoke`，其后依次传 PPM 输出路径、YAML 输入路径。另提供 `--opengl-raster-smoke`、`--opengl-compute-smoke`、`--dx12-raster-smoke`、`--dxr-smoke`。PPM 按顶行优先写入。解决方案 Release 输出为 `x64/Release/SceneEditor.exe`。

**验收文件**　`E:/Temp/User/vulkan78-regression/paths.png` 为跨 API 对比，`features.png` 为阴影与反射开关对比。日志位于 `E:/Temp/User/vulkan78-regression.log` 与 `E:/Temp/User/vulkan78-debug.log`。新增场景 `SceneEditor/Tests/VulkanFeatures.yaml`，不覆盖现有场景。

**限制**　光栅反射每帧只捕获首个可见反射平面与首个可见反射球，捕获结果不递归反射。透明表面不写入光栅硬阴影。捕获颜色为 RGBA8，不保留 HDR 范围。硬件 RT 使用对象级 AABB，网格内部尚无线性遍历之外的加速。未做性能基准。界面工具无法导入 `@oai/sky`，尚未完成真实 GUI 的后端切换与拖动分栏验收。现有 DXR 对 Phong 也扣减反射/透射的表面光照权重，GLSL 仅对 PBR 扣减，故本场景与 DXR 的 RGB MAE 为 14.5250。Vulkan 遵循现有 GLSL，未修改 DXR。CPU 本轮未重新出图。全部修改仍在 `feature/vulkan-renderer` 工作区，未提交、未推送。

### 79 · 2026-12-31 · 修正 DXR 的 Phong 反射混合

> 既有差异如果是Bug就进行修复

**分析与方案**　核对 `ShadowWorld::shadeHit`、GLSL 与 DXR。CPU/GLSL 的 Phong 表面光照与反射、折射相加，PBR 才扣除光学分支的表面权重。DXR 无条件扣减，导致反射 Phong 地板偏暗，属于后端实现错误。仅修正 DXR 的条件，保留 PBR 规则。新增 Phong/PBR × 反射系数 0/0.5/1 × 透明度 0/0.5/1 的 18 组回归，并用单平面背景混合公式独立核对中心像素。

**补充发现**　CPU 联测发现 `Chapter9.Planes/SceneLoader.cpp` 把有限平面尺寸同时写入局部边界和模型缩放，世界尺寸被重复放大。改用半单位局部边界，尺寸仅保留在模型矩阵中。未指定尺寸的无限平面保持原行为。`SceneLoaderTests.cpp` 增加尺寸、非均匀缩放和平移后的内外边界回归。

**实际改动**　DXR 的 `surfaceWeight` 仅在 PBR 开启时扣减。`VulkanRegression.cpp` 增加 18 组 DXR/GLSL 对照和独立混合公式核对，覆盖纯反射、纯透射及 Fresnel 混合。CPU 加载器修正有限平面重复缩放，未更改材质或场景文件。

**验证**　Release x64 全解决方案、SceneEditor Debug x64 构建通过。Debug/Release GPU 回归通过，Vulkan 验证层与同步检查未报错。18 组 DXR/GLSL RGB MAE 不超过 0.00000869，中心像素符合独立混合公式。临时恢复输出目录中的旧 DXR 规则后，回归按预期失败，随后已恢复修复版。CPU/DXR 的 18 组场景中心像素一致，全图 RGB MAE 不超过 0.03068。实际功能场景的 DXR/GLSL RGB MAE 从 14.5250 降至 0.07577，CPU/GLSL 为 0.02510，范围均为 0～255。剩余误差集中在边缘、求交偏移和递归路径差异，未宣称逐像素一致。Chapter9 RunTest 全部通过，11 用例、60 断言。

**验收文件**　修复前后、GLSL 与 CPU 对比为 `E:/Temp/User/ray79-regression/reflection-fix.png`。日志为 `E:/Temp/User/ray79-regression.log`、`ray79-debug.log`、`ray79-regression/cpu-compare.log` 与 `negative-control.log`。仍未进行真实 GUI 点击验收。修改保留在当前分支，未提交、未推送。

#### 79.1 · 残余差异与最终复验

**后续修正**　误差分布集中在球体与地板之间的多次反射处。DXR 原深度为 4，CPU/GLSL 为 5，且原队列把累计路径数限制为 16。统一为深度 5，并改用 64 项待处理栈，避免多分支反射/折射提前截断。再将 DXR 的阴影、反射、透射偏移统一为 GLSL 的世界空间 `0.0001`，消除接触边界错位。

**最终验证**　Debug/Release 回归通过，18 组混合测试保持通过。新增对向镜面和三层透射分支测试，DXR/GLSL RGB MAE 均为 0。分别临时恢复旧深度和旧队列后，对应测试均按预期失败，输出目录的 Shader 随后已恢复并核对与源码一致。实际功能场景的 DXR/GLSL RGB MAE 最终从 14.5250 降至 0.00001302，不存在通道差值超过 2 的像素。此数据仅代表当前场景，不代表全部场景逐像素一致。Chapter9 的 11 用例/60 断言、Chapter11 的 23 用例/62 断言全部通过。`git diff --check` 通过。

**记录更正**　第 79 条中的 0.07577 是仅修正 Phong 权重后的中间结果。最终对比图 `E:/Temp/User/ray79-regression/reflection-fix.png` 已更新。旧深度、旧队列的失败日志分别为 `negative-depth.log`、`negative-queue.log`。未提交、未推送。

### 80 · 2026-12-31 · 顺序任务持续执行规范

> 在AGENTS.MD加入一条，安排顺序执行的任务不要擅自中断，如果遇到阻碍及时询问，否则就自我迭代验证持续推进直到完成。

**实施**　在根 `AGENTS.md` 新增任务执行规则，按用户要求持续推进顺序任务，遇阻及时询问。

### 81 · 2026-12-31 · 提交 Vulkan 阶段成果

> 将目前的成果先提交推送

**范围**　提交 Vulkan Raster/Compute/KHR 硬件光追、光栅点光源阴影与反射、DXR 混合及路径修复、CPU 有限平面尺寸修复、回归测试、开发记录和顺序任务执行规则。保留原作者配置，使用实际提交时间。推送当前 `feature/vulkan-renderer` 分支。

**提交前验证**　Release x64 全解决方案、Chapter9 的 11 用例/60 断言、Chapter11 的 23 用例/62 断言通过。Vulkan 与 DXR/GLSL 回归通过，Khronos 验证层及同步检查未报错。七 GPU 路径与 CPU 均重新离屏出图并目视复核，对比图为 `E:/Temp/User/vulkan-submit81/render-paths.png`。Debug 验证沿用第 79.1 条。真实 GUI 切换和拖动未验收，单反射平面/单球及网格内部线性遍历限制保留。

**排除**　不提交 `.vs`、原有 `Chapter11.ReflectionAndRefraction/scene.yaml`、`SceneEditor/Test.yaml`、`ThirdParty/tinyexr/`、编译输出、日志或截图。不恢复或改动已有 stash。

### 82 · 2026-12-31 · 后端菜单去重与光栅阴影对齐

> 有冗余菜单项，另外需要在OpenGL/DX12 Raster也实现点光源阴影

**分析**　`Vulkan Raster` 与 `Vulkan Raster + Compute` 创建相同的两个视口，删除前者。DX12 Raster + GLSL 与 DX12 Raster + DXR 的右视口不同，保留。现有独立阴影分支尚未并入 Vulkan 分支。

**方案与改动**　移入独立分支的 OpenGL/DX12 六面径向深度图、3×3 PCF、斜率偏移和场景变化缓存。灯光面板提供 `Raster Shadows` 开关，默认开启，支持 YAML、未保存状态与历史快照，并同步 Vulkan。透明对象不投射光栅硬阴影，环境光保持不变。所有新增辅助函数保持 private。回归扩展到三个 API 的 Raster 与四条 GPU 光追路径。

**验证进度**　默认 Release 链接遇到运行中的编辑器，用户已保存并关闭。继续构建和离屏验收，结果后补。

#### 82.1 · 构建、GPU 与 CPU 验收

**结果**　Release x64 全解决方案构建通过，输出 `x64/Release/SceneEditor.exe`。独立 Debug/Release 阴影回归均通过，覆盖三个 API、六面及接缝、全部几何类型、PBR、透明及隐藏对象、显隐与变换缓存失效、删除恢复、尺寸变化、YAML 与快照。六面中心红通道均为阴影 62、无阴影 177。OpenGL/Vulkan 的平面反射及动态 Cubemap 均接收阴影。Debug 另测编译失败保留旧管线、恢复与缓存更新。四条 GPU 光追路径不受光栅开关影响。Vulkan 回归启用 Khronos 验证层和同步检查，未报告错误。CPU Chapter11 已用相同场景重新出图。

**出图**　七 GPU 路径与 CPU 对比已目视检查，保存于 `E:/Temp/User/raster82/render-paths.png`。三个 Raster 阴影开关对比为 `raster-shadows.png`。当前场景 OpenGL 对 DX12、Vulkan 的 RGB MAE 分别为 0.000309、0.025529，通道范围 0～255，不代表任意场景逐像素一致。日志为 `raster82-release.log`、`raster82-debug.log` 和 `raster82-vulkan.log`。

**GUI**　修复桌面工具后，实际从 Windows 文件对话框打开 `validation.yaml`。五种后端组合均切换并截图检查，菜单已无重复项。分别关闭三个 API 的 `Raster Shadows`，左视口阴影消失，右侧光追保持不变。Ctrl+Z 恢复阴影，并清除未保存星标。未保存测试操作，未覆盖用户场景。当前编辑器保留在 OpenGL 验收场景。分栏拖动未观察到尺寸变化，本轮不宣称完成拖动验收。

**限制**　透明物体不投射光栅硬阴影。Vulkan 阴影仍逐帧生成，OpenGL/DX12 已按场景变化缓存。源码与文档保留于当前分支工作区，未提交、未推送。原有场景、IDE 文件和 stash 未改动。

### 83 · 2026-12-31 · 修复桌面工具依赖

> 安装`@oai/sky`
>
> 继续尝试

**分析与实施**　npm 公共仓库返回 404。本机 Codex 已附带 `@oai/sky 0.8.6`，但解包后作用域目录成为 `%40oai`、`%40statsig`，Statsig 文件名也包含 `%24`。补充目录 junction 与文件硬链接，保留原文件。随后发现统一桌面工具内嵌的 Statsig 3.32.6 具有相同目录问题，补齐该包的映射并重置工具会话。修改仅在 Codex 安装目录，没有加入项目依赖。

**验证**　`@oai/sky` 导入成功。早期原生管道不可用，但恢复统一桌面工具依赖后，窗口枚举、启动编辑器、截图、菜单点击、文件输入与快捷键均成功，不再需要用户重启。安装目录更新后可能需重新检查这些映射。原判断“需要重启 Codex”未获验证，本次已通过依赖修复恢复操作。

### 84 · 2026-12-31 · 修正三个 Raster 的阴影瑕疵

> 3个API的Raster阴影都有瑕疵

**分析方向**　截图显示立方体受光面条纹与接触阴影偏差。三个 Shader 共用“PCF 各样本与中心接收点比较，再加斜率偏移”的规则。先新增凸体受光面无自阴影和掠射角接触测试，验证根因，再同步修正三个 API。

**计划**　按实际 Cubemap 采样方向计算接收平面距离，减少全局偏移造成的脱离。保留 3×3 PCF。使用几何法线匹配阴影通道的三角形，验证近景、六面及接缝、非均匀缩放、阴影开关与已有回归。不改用户场景。

#### 84.1 · 验收

**结果**　Debug、Release 阴影回归通过。Release x64 全解决方案构建通过，输出 `x64/Release/SceneEditor.exe`。近景检查 OpenGL、DX12、Vulkan Raster，立方体受光面未见条纹，接触阴影连续，三者画面一致。完整路径与阴影开关对比见 `E:/Temp/User/raster82/render-paths.png`、`raster-shadows.png`；近景截图分别为 `opengl-near.png`、`dx12-near.png`、`vulkan-near.png`。原场景未改动，未提交或推送。

**限制**　当前阴影图为每面 1024²，使用 3×3 PCF。透明物体不投射光栅硬阴影。

### 85 · 2026-12-31 · IBL/HDRI 与 Runtime 顺序任务

> 继续推进未完成的任务2和任务3

**前置约定**　任务 2 在 Vulkan 主干之后新建分支，覆盖 OpenGL、DX12、Vulkan 的 Raster 与光追路径，并覆盖 CPU Chapter11。任务 3 从任务 2 分支派生 Runtime 程序，不包含场景编辑功能。按顺序完成并分别验证。

**现状分析**　已创建 `feature/ibl-hdri`，从当前 `main` 派生。保留原有 IBL stash 不变，在新工作树应用其初版 OpenEXR 解码、共享预计算数据、OpenGL Raster 接入和 HDRI 资产；与 Vulkan 文件清单合并时只解决项目文件冲突。现有草稿尚未实现 DX12、Vulkan、Compute 和硬件 RT 的 IBL 着色。

**拟定方案**　保留 EXR 线性 HDR 数据，预计算环境背景、漫反射 irradiance、粗糙度分级 specular 与 BRDF LUT；场景保存资源路径、开关、曝光、强度和旋转。三 API 的 Raster、Compute 和硬件 RT 使用相同参数与积分结果。CPU Chapter11 读取相同 EXR/环境参数，并在 PBR/Phong、反射/折射与 miss 路径中采样环境。加入离屏跨路径回归及截图复核。任务 3 复用场景加载与只读渲染，提供独立启动程序及命令行验收入口。

**确认细节**　CPU Chapter11 纳入覆盖。新场景默认启用仓库内置 HDRI，并可在 Inspector 关闭。

#### 85.1 · 2026-12-31 · 当前实现进度

**修复**　DXR HLSL 的背景分支曾误递归调用自身。移除该辅助函数，将背景贴图采样内联到 miss 处理与表面 miss 返回中，避免 DXC 将其判作递归着色器调用。

**扩展**　为共用 IBL 预处理结果增加立方体贴图方向采样接口，保留分级粗糙度贴图访问能力，供后续 CPU 与 Vulkan 路径复用。

**验证**　SceneEditor Release x64 构建通过。OpenGL Raster/Compute、DX12 Raster/DXR、Vulkan Raster/Compute/硬件 RT smoke test 均返回成功并写出 PPM。Chapter11 现有测试为 23 用例/62 断言，通过。

**未完成**　CPU Chapter11 尚未接入环境采样。Vulkan 三条路径尚未接入 IBL 贴图、材质照明与 HDRI 背景。现有 smoke 结果只证明路径可运行，不代表 IBL 已生效。

#### 85.2 · 2026-12-31 · Meadow HDRI 背景复核

> 文件夹里新增了 meadow_2_2k.exr，继续进行

**更正**　先前把画面大面积灰色误判成天空或网格覆盖。切换至 meadow 后确认，灰色区域随测试场景中的地面和墙体一起渲染，HDRI 草地出现在环境背景区域。撤回基于误判增加的逐像素天空重建改动。

**验证**　Release x64 构建通过。使用 meadow 生成 OpenGL Raster、GLSL Compute、DX12 Raster 和 DXR PPM。四条路径均成功，图像中草地环境可见。对照测试场景含有地面与墙体，故灰色面属于场景物体。离屏图像见 E:/Temp/User/ibl-meadow/compare.png。

**未完成**　尚未用无物体 Meadow 场景完成 GUI 验收。Vulkan 与 Chapter11 CPU 的 IBL/HDRI 接入仍待完成。

**空场景回归**　Smoke test 现在允许 Raster 空场景跳过无意义的中心拾取断言。Release x64 重建通过。OpenGL Raster 与 GLSL Compute 在同一 Meadow 空场景输出完整草地 HDRI，网格仅覆盖网格线区域。对比图见 E:/Temp/User/ibl-meadow/empty-compare.png。

#### 85.3 · 2026-12-31 · Vulkan 与 CPU IBL 验收

> 继续完成未完成的任务

**Vulkan**　接入环境贴图上传、Raster 背景与环境光照、Compute 和 KHR RT miss 背景及表面 IBL。修正 Raster 网格只覆盖线条的混合方式，并扩展背景回归。

**CPU**　Chapter11 通过 `loadScene(path, true)` 读取 YAML 环境字段，采样 HDRI 背景、漫反射、粗糙镜面和 BRDF LUT。HDR 结果先进行色调映射，再由 PPM 输出伽马校正。Chapter9 默认不加载 IBL。

**验证**　全解决方案 Release x64 构建通过。Chapter9 测试 11 例、60 断言通过。Chapter11 测试 24 例、64 断言通过，其中新增 Meadow CPU 背景测试。Vulkan Raster、Compute、KHR RT 回归通过。七条 GPU 路径与 CPU 的离屏 PPM 对比图见 `E:/Temp/User/ibl-meadow/all-paths-cpu.png`。图像由渲染输出合成，不是编辑器窗口截图。

**遗留**　任务 2 代码尚未提交推送。任务 3 Runtime 分支尚未创建，需在任务 2 提交后按既定顺序派生。

#### 85.4 · 2026-12-31 · 独立 Runtime

> 3.为编辑器提供一个可独立验证场景效果，不需要编辑功能的Runtime程序。

**方案**　从任务 2 的 `feature/ibl-hdri` 提交派生 `feature/runtime`。复用 RHI、场景 YAML 和渲染器，实现独立窗口预览及命令行离屏 PPM 验收。

**实现**　新增 `SceneRuntime` 解决方案项目。支持 OpenGL、DX12 Raster、DXR、Vulkan Raster、Compute 和 KHR RT，可传入场景 YAML、渲染路径与 PPM 输出位置。预览窗口只显示场景，按 Esc 退出。

**验证**　Release x64 构建通过。使用同一 Meadow 验收场景分别运行七条 GPU 路径，均成功输出 640×480 PPM。修复窗口启动时未初始化渲染目标的问题，并在 Runtime 窗口确认 Meadow 画面可见，Esc 可退出。

**验收归档**　从 `E:/Temp/User` 按原目录结构复制 YAML、PNG、PPM 至 `TestArtifacts/User`。当前副本 2364 个文件，约 1.48 GiB，源文件未改动。

**遗留**　Runtime 项目和功能尚未提交推送。

#### 85.5 · 2026-12-31 · Vulkan Raster 背景复核

**现象**　截图中的 Vulkan Raster 在墙体两侧和地板外显示深色，Compute 同区域显示 meadow HDRI。

**根因**　Raster 网格混合把目标 alpha 替换为网格片元 alpha。背景 RGB 正常，alpha 被压低后，ImGui 合成透出深色底。

**修复**　网格只混合颜色，alpha 使用 `ZERO` / `ONE` 因子保留目标值。Vulkan 背景回归新增逐像素不透明度检查。

**验证**　SceneEditor Release x64 构建通过。Vulkan Raster、Compute、KHR RT 背景回归通过，Raster 纹理全部像素 alpha 为 255。编辑器中打开 FeatureTest 后，Raster 视口草地背景可见。

#### 85.6 · 2026-12-31 · DX12 Raster 反射验收与推送

> DX12 Raster 没有反射，OpenGL/Vulkan Raster 没有阴影
> 确认反射改动是否应该推送，并确定 5e95de7 是否需要合入 main
> 按建议推送

**范围**　补齐 DX12 Raster 的平面反射和单球体动态 Cubemap，并扩展 Raster 回归。

**实现**　使用镜像相机渲染平面反射，使用球心六面捕获生成动态 Cubemap。反射贴图接在阴影和 IBL SRV 后，捕获通道跳过反射采样以避免反馈。

**验证**　Release 阴影回归通过。OpenGL、DX12、Vulkan Raster 的阴影、平面反射与 Cubemap 检查均通过。DX12 平面和球体反射分别改变 6287 与 586 个镜面像素。三端反射图 RGB MAE 均低于 1.4。阴影中心亮度差为 25 至 41，回归阈值设为 20。`git diff --check` 通过。

**分支结论**　`5e95de7` 已在 `feature/raster-point-shadows` 远端。主干 `84b56d1` 已包含相同的 PointShadows、Renderer 和 DX12 阴影实现，并增加 Vulkan 支持，不需要合并旧分支。

**限制**　每帧只捕获首个可反射平面和首个球体。反射改动单独提交，场景文件、Chapter12 项目配置及测试产物保留在工作区。

### 86 · 2027-01-01 · 默认 HDRI 部署

> 码中修改了 inline constexpr char kDefaultHdri[] = "Assets/Environments/studio_wizja_02_4k.exr";
> 指定其他exr，启动编辑器没有HDRI背景输出
> 将实施过程中的临时目录定位到E:/Temp

**根因**　默认 HDRI 从 exe 目录读取，两个项目只部署原来的 4K studio EXR。

**修复**　SceneEditor 和 SceneRuntime 共用构建目标，将资源目录中的 EXR 按相对路径复制到输出目录。仓库默认值保持不变。

**验证**　隔离副本改用 meadow。两个项目 Release x64 构建通过，四份 EXR 的源文件与部署副本哈希一致。Editor 七条 GPU 路径均输出 Meadow 背景，Runtime OpenGL 的开关对照通过。移走测试输出里的 EXR 后复现背景消失。DX12 验证使用 Windows SDK 自带的配套 DXC 和 DXIL。

**限制**　综合测试中 Vulkan Raster 与 GLSL 的构图比对低于阈值。相同 Meadow 场景的 Vulkan Raster 输出与修复前逐字节一致。产物位于 E:/Temp/SceneEditor-Hdri-20270101-021543。

### 87 · 2027-01-01 · 光照与 Console

> 修复上面的问题并推送之后，继续进行下列任务：
>
> 新建features/lighting分支实现以下功能：
>
> 1.体积大的exr每次加载很慢，有没有优化方案
> 2.添加平行光的实现，包括阴影
> 3.添加聚光灯的实现，包括阴影
> 4.光追加入二次弹射，弹射次数可选
> 5.底部添加一个Console窗口，暂时先输出编辑器操作历史，API初始化，报错信息
>
> 如果有提问，先一致按照建议进行实施，不用等待回复确认，但是记录选项以备回溯

**分析**　EXR 解码和 IBL 预计算在重启后会重复。原场景只有一个点光源，光追的镜面反射和折射深度固定为 5。

**实施选项**

- HDRI 首次同步预计算，缓存天空、漫反射、镜面各级和 BRDF LUT 到 `%LOCALAPPDATA%/TheRayTracerChallenge/IblCache`。按规范路径、源大小、修改时间及版本失效。截断或读取失败时重建，缓存写入失败时继续渲染。本轮暂不采用异步加载或降低分辨率。
- 复用现有灯光实体，支持点光、平行光和聚光。平行光使用覆盖场景的正交阴影图，聚光复用径向深度 Cubemap，在内外锥间平滑过渡。光追按灯型限制阴影射线距离。灯光设置支持 YAML 和撤销。
- `ray_bounces` 限制主射线后的镜面反射和折射，范围 0～8，默认 5。通过 Scene 面板修改并保存到 YAML。漫反射间接光照留待后续。
- 底部 Console 保留 512 条会话日志，支持清空和自动滚动。记录编辑、文件操作、后端初始化和渲染错误。同一渲染错误去重。

**实施与验证**　默认 HDRI 部署修复已推送到 `main`，远端 HEAD 为 `04e1d73`。光照从该提交派生 `features/lighting`。SceneEditor、SceneRuntime 和 Chapter11 Release x64 构建通过。七条 GPU 路径和 CPU 对照验证平行光、聚光、阴影及聚光方向。四条 GPU 光追与 CPU 的双镜测试中，中心射线在第二次弹射后才看到橙墙。Vulkan、点光源阴影及 YAML 往返回归通过。

**性能与截图**　4K studio EXR 离屏测试冷加载 11.15 秒、缓存命中 0.73 秒。截断缓存后重建成功，三份 PPM 哈希相同。结果包括进程启动和渲染耗时。离屏验收图为 `lighting-paths-1.png`、`lighting-paths-2.png`、`lighting-bounces.png`，GUI 启动截图为 `lighting-console-final.png`，均在 `E:/Temp/SceneEditor-Hdri-20270101-021543`。

**边界**　已确认高 DPI 下可见 Console 初始日志和弹射滑块。因桌面操作服务不可用，未复测控件拖动和操作日志的完整交互。当前保留单光源、同步首次加载及 Raster 透明投影限制。

**Runtime 复核**　同一聚光场景已通过独立程序的七条路径离屏输出，产物位于本轮临时目录的 `lighting-runtime`。

### 88 · 2027-01-01 · DXC 运行库部署

> 检查DX12为什么初始化失败，是否使用了当前显卡1060Ti不支持的接口版本或特性
> 按建议修复

**分析**　GTX 1060 6GB 支持 FL 12_1、SM 6.5 和 DXR Tier 1.0。exe 缺少配套 DLL 时会从 PATH 加载 Vulkan SDK 的 DXC，导致 DX12 管线创建失败。

**实现**　SceneEditor 和 SceneRuntime 共用 `DxcRuntime.targets`。构建从所选 Windows SDK 的目标架构目录复制 `dxcompiler.dll` 和 `dxil.dll` 到 exe 旁。缺少任一文件会报告路径及安装建议。渲染要求保持不变。

**验证**　两个项目的 Release x64 构建通过，DLL 哈希与 SDK 一致。保留 Vulkan SDK 在 PATH 中，两个程序均通过 DX12 Raster 和 DXR 离屏测试，同路径的 PPM 逐字节一致。Win32 复制目标选用 x86，缺文件时正确报错。原有 `x64/Release` 已补齐 DLL，exe 未替换，两条路径复测通过。

**产物**　离屏对比见 `E:/Temp/SceneEditor-DxcDeploy-20270101-105925/dx12-verification.png`。未做 Win32 全量构建或 GUI 交互测试。

### 89 · 2027-01-01 · 网格法线与折射

> 处理一下上面说到obj/gltf的法线问题

**分析**　示例 OBJ 的三角形绕序朝内。导入时，反向顶点法线会影响光栅着色；CPU 光追还把同一闭合网格的不同三角形当成独立介质。

**实现**　修正示例 OBJ 绕序。OBJ 和 glTF 导入时将顶点法线归一化并对齐几何面的半球，缺失或无效时用面法线。保留 glTF 镜像绕序修正。CPU 同一导入物体共享介质标识，并以几何面方向判断进入和离开；显式 OBJ YAML 材质值优先于 MTL。

**验证**　Release x64 构建 SceneEditor、SceneRuntime、Chapter7 和 Chapter11。Chapter5 RunTest 通过 58 例、133 断言。七条 GPU 路径和 Chapter11 的立方体离屏对照均通过。OpenGL Raster 部分法线反向时，OBJ 和 glTF 的差异像素分别从 5,340 和 5,479 降为 0。光追覆盖 `Reflective = 0`，并验证折射率变化影响输出。Runtime 的 DXR 三图逐字节一致。对照图位于 `E:/Temp/SceneEditor-MeshNormals-20270101-113043/mesh-normals-acceptance.png`。

**范围**　导入器不自动修复任意网格的错误绕序。折射对照采用闭合网格，独立保存的 glTF 部件分别计算介质。现有全反射和弹射策略未改动。旧版 `x64/Release/SceneEditor.exe` 正在运行，保留原文件。
