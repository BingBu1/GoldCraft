# 大灾变附魔玩家侧测试

在工程根目录的 Git Bash 中，将环境变量指向本地 x86 Clang、已有服务器构建的环境 JSON 和 link-inputs.json，再指定 build 目录下的全新输出路径。

```bash
py -3 -B tests/csol-enchant-players/run.py \
  --compiler "$CLANG_CL" --environment "$SERVER_ENV" \
  --server-inputs "$SERVER_LINK_INPUTS" --output "$PLAYER_TEST_OUTPUT"
```

- 独立测试使用实际体力状态、F 动作缩时与吞食作用域，覆盖重入、旧生命、正午、黄昏、击杀回体范围、冷却和结束清理。
- SDK 测试复用霜冻与陷阱测试的角色、引擎和状态提取器。链接生产的玩家附魔适配器及怪物减速实现，运行原有用例和同生命净化、二次命中、重生、陷阱回调、友伤与整数伤害用例。
- 角色连接、地图访问、射击归属、血契收益和客户端消息是受控测试边界。完整服务器中的附魔发放、射击、结算、联机与客户端体验另行验收。
- 日志、抽取摘要、输入哈希和结果保留在输出目录。测试不启动游戏，不写入运行目录。
