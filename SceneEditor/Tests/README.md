# 点光源阴影回归

需要 VS C++ v145、Vulkan SDK、OpenGL 4.5，以及支持 DXR 和 Vulkan 硬件光追的显卡。脚本构建独立 SceneEditor，链接同配置对象文件，在隐藏窗口中读取实际 GPU 输出。

```powershell
.\SceneEditor\Tests\RunShadows.ps1 -Configuration Release
.\SceneEditor\Tests\RunShadows.ps1 -Configuration Debug
```

输出在 `%TEMP%\RTC-RasterShadows\<Configuration>`，可用 `-Output` 指定根目录。Debug 只修改输出目录中的 Shader 副本。

- OpenGL、DX12、Vulkan Raster 的六面与接缝、Sphere/Plane/Cube/OBJ/glTF 投影。
- 透明及隐藏对象、PBR、透明接收面。
- 灯光移动、对象移动、删除恢复、相机移动和尺寸恢复。
- 阴影开关、快照、YAML 往返、旧文件默认值。
- OpenGL/Vulkan 平面反射和动态 Cubemap 中的阴影。
- Debug 编译失败保留旧管线，恢复后重新生成阴影。
- 同步缓存帧与更新帧计时。
- GLSL、DXR、Vulkan Compute/RT 出图及开关隔离。

CPU 验收可将生成的 `validation.yaml` 交给 Chapter11 可执行文件。输出为当前目录的 `pool.ppm`。

# 平行光、聚光与弹射回归

使用 Release x64 构建的 SceneEditor 与 Chapter11。输出路径可替换。

```powershell
python SceneEditor/Tests/RunLighting.py x64/Release/SceneEditor.exe E:/Temp/RTC-Lighting --cpu x64/Release/Chapter11.ReflectionAndRefraction.exe
```

比较七条 GPU 路径与 CPU 的阴影、聚光锥和 0／1／2 次弹射。第二次弹射测试用中心像素确认两面镜子后的橙墙可见。省略 `--cpu` 只运行 GPU 路径。

# 网格法线回归

```powershell
python SceneEditor/Tests/RunMeshNormals.py x64/Release/SceneEditor.exe E:/Temp/RTC-MeshNormals
```

比较内置、OBJ 和 glTF 立方体的光照与折射。检查部分顶点法线反向、glTF 镜像绕序和关闭反射的折射。`--cpu <exe>` 加入 CPU 光追，`--paths dxr opengl-compute` 指定 GPU 路径。
