原生 Vulkan 世界几何

WorldPass 接收 BSP v30 世界几何和相机矩阵，在调用方提供的颜色、深度附件中绘制。
几何、WAD3 纹理和静态 BSP 光照贴图在加载阶段进入设备本地内存，绘制使用一个索引批次。
测试程序独立拥有 Vulkan 实例、命令缓冲区和隐藏窗口，可直接绘制到 Win32
Vulkan 交换链。WindowPresenter 为两帧保留命令和深度资源，以交换链图像为单位复用
呈现信号量。测试程序动态加载 Vulkan，无需 Vulkan 导入库。

在配置好编译器和 Vulkan SDK 的 Git Bash 中运行。Windows x86 可在配置步骤使用
clang-cl 及 CMAKE_CXX_COMPILER_TARGET=i686-pc-windows-msvc。已有 SDK 通过
VULKAN_SDK 环境变量指定，也可以设置 VULKAN_INCLUDE_DIR 和 VULKAN_GLSLC。

  cmake -S native/vulkan -B build/vulkan-world -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build build/vulkan-world
  build/vulkan-world/vulkan_world_tests.exe +    sandbox/cs-server/Half-Life/cstrike/maps/zs_deadend.bsp +    build/vulkan-world/world.vert.spv build/vulkan-world/world.frag.spv +    build/vulkan-world/zs_deadend.ppm --present

省略 --present 时只测试离屏绘制。指定该选项会呈现 24 帧、缩小窗口并再呈现 24 帧。
程序通过图像覆盖率与 GPU 时间戳检查实际提交，
通过独立的 PPM 回读保留像素证据。启用 VK_LAYER_KHRONOS_validation 时需使用与
可执行文件同位数的验证层。Win32 测试窗口保持隐藏，正常退出后释放交换链。

用 `--camera X Y Z YAW` 设置固定机位。加上 `--pvs` 会根据该机位的 BSP 叶节点，
在上传前排除潜在可见集之外的几何。两次运行可以逐像素比较 PPM，并比较提交的三角形
及 GPU 时间戳。切换叶节点所需的索引缓冲更新仍待接入。PVS 默认关闭。

可重复指定 `--wad FILE` 加载地图依赖。顺序由调用者提供，优先使用 BSP 内嵌材质，再按
WAD 列表查找。该路径采样原始四级 mip、保留遮罩边缘并采样每面的第一个静态光照样式。
不传 WAD 参数时测试程序用材质编号着色。进入可玩客户端需要实时可见性、多光照样式、
子模型、角色和特效、HUD 和菜单，以及原生窗口、输入和资源生命周期。现有 MetaHook
依赖 GoldSrc 的 OpenGL 视频和绘制入口，原生后端需要接管这些入口才能承载完整一帧。
两张现有地图的静态通道时间只衡量该通道，客户端帧时间需要在实际接管后单独测量。
