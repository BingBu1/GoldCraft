# 准星与首领伤害榜回归

在仓库根目录执行，使用 C++20 和精确浮点。

```bash
cmake -S tests/csol-aim-boss -B build/test-aim-boss -DCMAKE_BUILD_TYPE=Release
cmake --build build/test-aim-boss --config Release
ctest --test-dir build/test-aim-boss -C Release --output-on-failure
```

- 逐笔检查 8 个屏宽、4 种大小、5 色、5 种类型及两种透明设置。菜单预览与实战的半径修正不同。实战使用独立传入的散布与透明度。
- 检查 MPToCL 76 的长度、符号、槽位、无效行、私人行可见性、转关与重开。对榜首占比 1 到 100 和行占比 0 到 100 的组合检查单精度条宽。
- 复用真实昼夜框布局检查避让，仅在相交时让本项目计时框移动。菜单提交尺寸只允许四个原值及对应数字，额外指令文本不能成为队列命令。
- [服务端测试](../csol-scenario-boss-damage/README.md) 从真实服务端调用取排名字段，在受控引擎写入端转换为 9 字节消息并送入客户端。另在武器测试的 HudChecks 覆盖普通和越界选项、隐藏、开镜与两种 Fill 路径。

[隔离实机夹具](../../amxx/tests/csol/boss_meter_field.sma) 只供本机专服。它要求回环地址、独立文件标记、场景模式、LAN 与唯一的本机真人槽位，同时核验受控队友身份。测试使用保血、受控队员、受控伤害及正常开枪。对客户端排名消息仅监听。禁止放入正式服或更新包。

离线绘制回调无法证明 GameUI 点击、资源挂载、字体或真实进服。相关结果和边界见[准星及首领伤害榜](../../docs/scenario-aim-boss.md)。
