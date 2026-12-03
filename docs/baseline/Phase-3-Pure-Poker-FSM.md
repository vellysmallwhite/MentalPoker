# 阶段 3：纯扑克 FSM

## 范围与依赖边界

本阶段新增 `mpv2_poker` C++20 静态库。它只依赖 `mpv2_protocol`，不链接
legacy `GameEngine`、Consensus、Boost、jsoncpp、GMP/SRA、SQLite、ABCI 或
真实密码学实现。`Validate` 与 `Apply` 只消费不可变 `TableState`、强类型输入和
block height，不访问 filesystem、network、wall clock、环境变量或随机源。

legacy v1 仍是独立 smoke target，本阶段未引入 `LegacyGameEngineShell`，也未把
v2 类型包装进旧 JSON wire path。shuffle proof、threshold decrypt、HPKE、store 和
ABCI 属于后续阶段。

## 固定扑克语义

- 游戏固定为无 ante、无 rake、无 rebuy 的 no-limit Hold'em；每 table 使用固定
  small/big blind 和 height-based timeout。
- seat 为 4–10 个稠密零起始 validator seat；每手使用所有非 sitting-out 且
  stack 非零的 seat，少于两人拒绝开始。
- heads-up button 同时支付 small blind；多人桌 blinds 和 actor 均从 button 后
  顺时针计算。short blind 立即 all-in。
- `PlayerAction` 使用 action kind 和最终 street contribution。fold/check/call 的
  target 必须是唯一规范值；raise 表示 raise-to。full raise 重开行动，short
  all-in 不向已经行动的 seat 重开 raise 权。
- action 在 `height == deadline` 仍有效；只有 `height > deadline` 时
  `TimeoutAction` 才能确定性推导 check/fold，showdown choice 则推导 muck。
- 每个 betting street 结束时先退回唯一最高 contribution 的 uncalled 部分，再按
  contribution levels 构造 main/side pots。folded chips 计入 amount 但不进入
  eligibility。
- settlement 从 committed/recovered cards 重算每个 pot；tie 的余数按 button 后
  顺时针、每个 pot 独立分配。payload 不一致即拒绝，不存在 winner vote。
- crypto deadline abort 把 contribution 原路退回；verified fatal duplicate card
  先进入 `ABORTING`，再由 `AbortHand` 完成相同退款。两条路径均保持筹码守恒并只
  移动一次 button。

## 卡牌、输入与状态编码

`DeckPosition` 表示 finalized shuffled deck 的位置，decoded `CardIndex` 表示牌面
身份。52 张牌沿用 v1 编号：Hearts、Diamonds、Clubs、Spades，每种花色按
`A,2,...,K`，即 `index = suit * 13 + legacy_rank - 1`。evaluator 内部把 Ace
比较值设为 14，同时支持 A-2-3-4-5 wheel。

生产 FSM 接收 strict decoded 的 StartHand、PlayerAction、TimeoutAction、
ShowdownReveal、Muck、Settlement 和 AbortHand payload。DeckFinalized、DealCommitted、
PrivateDealReady、PublicCardsRecovered、ShowdownCardsRecovered 和 fatal crypto
结果通过强类型 verified event 边界输入；本阶段不冻结 proof/DLEQ wire schema。
任何 active validator 可代提交能完全重算的系统命令，提交者没有结果裁量权。

`TableState` 使用 64 KiB 上限、big-endian fixed integers、显式 presence byte 和
规范 count/order。decoder 在 allocation 前限制 seat/card/pot count，并拒绝未知
enum、非 0/1 bool、card/layout 重复、截断和 trailing bytes。状态 hash 为：

```text
SHA256("MPV2/STATE" || canonical_table_state)
```

阶段 4 将负责原子持久化该 bytes/hash；本阶段不创建数据库。

## 测试与交付门禁

- Catch2 覆盖 heads-up、4/7/10 seats、四个 betting streets、short blind、
  full/short raise、all-in、timeout、muck、side pots、odd chips、settlement 和 abort。
- evaluator 对每个 seven-card hand 恰好枚举 21 个 five-card combinations，并覆盖
  九类牌型、wheel、board plays、完整 kicker 和 duplicate rejection。
- RapidCheck 使用固定可复现 seed 生成合法 preflop traces，逐步断言筹码守恒、唯一
  actor、贡献关系、canonical encoding 和 deterministic replay/hash。
- test-only `mpv2_fake_card_source` 提供确定 refs/cards，不存在于
  `BUILD_TESTING=OFF` 的 production link graph。
- C++/Rust/Python 共用 vector 固定全部 52 个 card index/rank/suit 映射；Rust 不
  实现扑克 FSM，也不存在 C++/Rust FFI。
- Clang libFuzzer smoke targets 覆盖 command、envelope、epoch、poker payload 和
  TableState decoder；release 与 ASan/UBSan 继续运行全部 unit/property/vector tests。
