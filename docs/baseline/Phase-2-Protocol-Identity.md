# 阶段 2：Protocol v2 编码与身份基础

## 范围

本阶段新增两个不依赖 legacy `GameEngine`、`Consensus`、GMP/SRA 或旧 JSON
wire path 的 C++20 静态库：

- `mpv2_protocol`：strong types、稳定错误码、规范 encoder/decoder、command、
  private envelope、epoch config 与域分离 SHA-256；
- `mpv2_identity`：libsodium 普通 Ed25519、严格 application seed 文件、绑定
  验证和连续 sequence replay protection。

本阶段不包含扑克 FSM、ABCI、SQLite、HPKE 执行、threshold crypto 或 C++/Rust
FFI。HPKE suite 仅冻结为 RFC 9180 的
`DHKEM(X25519, HKDF-SHA256) / HKDF-SHA256 / ChaCha20Poly1305` 并严格编码。

## 规范边界

- `uint16/32/64` 为 big-endian；固定字段直接编码，变量字段和数组分别带
  `uint32` length/count；完整 frame 上限为 256 KiB；
- command、private envelope 和 epoch decoder 在复制或 reserve 之前验证 frame、
  length 和 count，并拒绝未知 enum/version、截断、尾随字节和非规范绑定；
- epoch validator 按零起始 seat 稠密排序，人数 4–10、power 恒为 1，并重新计算
  `f=floor((N-1)/3)`、`Q=floor(2N/3)+1` 和 validator-set hash；
- command、envelope、receipt 与 epoch hash 的 domain ASCII 字节直接前置，不含
  NUL 或长度字段；JSON 只用于 golden-vector transport；
- `VerifyCommand` 同时绑定 version、chain、epoch、hand、expiry 和 epoch 内的
  application public key。当前高度等于 expiry 有效；只有大于 expiry 才过期；
- `ReplayProtector::Check` 是只读的，只有 `RecordCommitted` 能推进每个
  `(epoch_id, signer_id)` 的独立连续序列。

## Application key 文件

文件固定为 76 bytes：`MPV2KEY\0`、big-endian format version `1`、purpose
`1`、32-byte seed 和 32-byte derived public key。加载和创建要求父目录由当前
UID 所有且 mode 恰为 `0700`，文件为非 symlink regular file、当前 UID 所有且
mode 恰为 `0600`。

创建使用同目录 `O_EXCL|O_NOFOLLOW|O_CLOEXEC` 临时文件、完整 write、file
`fsync`、no-replace `linkat`、unlink 临时名和 directory `fsync`，现有 target
绝不覆盖。secret key 位于 `sodium_malloc` guarded memory，并显式要求
`sodium_mlock` 成功；失败时 fail closed，析构由 `sodium_free` 擦除并释放。

该文件是 `0600` 明文 seed，不提供磁盘加密。部署依赖加密磁盘和受控宿主机；
SecretStore/HSM 仍属于后续阶段。

## 跨语言和门禁

Rust workspace 使用锁定的 Rust 1.98.0，并精确依赖
`ed25519-dalek 3.0.0`、`sha2 0.11.0`、`serde 1.0.229`、
`serde_json 1.0.151` 和 `hex 0.4.3`。Rust 独立实现 command、envelope 和 epoch
codec/hash；不调用 C++，也不提供 FFI。

`tests/vectors/protocol_v2.json` 的 u64 全部是十进制字符串、bytes 全部是小写
hex。Python 3.12 standard-library runner 独立重建 canonical command bytes 和
hash，并把 C++、Rust 和 checked-in expected 的 unsigned/sign/signature/signed/
hash 逐字节比较。

本阶段 CI 门禁包括 Catch2/CTest、Rust fmt/Clippy/tests、release、ASan/UBSan、
三种 decoder 的 Clang libFuzzer smoke corpus，以及独立 legacy baseline workflow。
jsoncpp 只链接 C++ vector executable，不进入两个 production library。
